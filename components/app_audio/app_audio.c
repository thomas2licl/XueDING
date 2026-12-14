/* app_audio — 音频中枢（S3 第一版,2026-12-10）
 *
 * 本版只做一件事:程序合成的"嘀嘀嘀 嘀嘀嘀"提示音,三个来处——
 *   闹钟触发（LL_EV_ALARM_FIRED）:闹钟音量档,循环响,直到停铃（LL_EV_ALARM_STOPPED）
 *   倒计时结束（LL_EV_TIMER_FIRED）:系统音量档,响一轮自动停
 *   设置→声音面板拖滑条（ui_panel_sound 调 app_audio_preview）:对应档试听,一声"嘀"
 * 白噪音库/播放列表/录音（LL_EV_PLAY_REQUEST 等）是后续阶段,这里不占位。
 *
 * 硬件链路与驱动在 bsp_codec;本组件只认 esp_codec_dev 的 open/write/set_out_vol/close。
 *
 * 播放模型:单一播放任务 + 请求队列。所有入口只入队立即返回——事件回调跑在 sys_evt 任务
 * （栈余量很小）、界面回调跑在 LVGL 任务,都不在那里做 I2S/I2C。
 * 任务栈在 PSRAM（省内部 RAM）,所以任务内不碰 flash:音量落盘由调用方经 app_storage
 * 的异步接口入队,真正写 flash 的是 storage_task。
 * 一次会话 = 功放开 → codec 上电 → 响 → codec 掉电 → 功放关;会话之间 1s 内又有请求
 * （连点/拖动试听）就不开合,免得反复上下电。空闲时功放和 codec 全关,不耗电。
 *
 * 防爆音（2026-12-10 真机定）:
 *  ① 顺序必须"先功放、后 codec",结束时反过来。反过来（codec 先上电、再开功放）开头必有一声
 *     "啪":功放（NS4150B）一开,内部偏置要从 0 跳到电源的一半,而 codec 输出已经偏在 1.65V,
 *     这个落差被功放原样放大——它是直流瞬态,不经过音量档,滑条调到多小都一样响。
 *  ② 两步之间各等一截让输出建立（PA_SETTLE/CODEC_SETTLE）;真机验过 2000/1000ms 与
 *     500/3000ms 两种间隔都干净,这里取偏紧的值换首声延迟,若首声前出现"啪"就加大。
 *  ③ 每声"嘀"首尾 5ms 淡入淡出;停铃/让位都等当前这一声播完再收尾。
 *  ④ 收尾先送静音、等 DMA 里的残留放完再掉电——最后一截"嘀"不被截断。
 * 防断音:20ms 一块写 DMA,DMA 缓冲 120ms（bsp_codec）——别的任务写 flash 把 CPU 暂停
 * 几十 ms 也供得上。 */

#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#include "app_storage.h"
#include "bsp_codec.h"
#include "bsp_task.h"

#include "app_audio.h"
#include "app_event.h"

static const char *TAG = "app_audio";

#define NVS_NS              "ll"
#define NVS_KEY_VOL         "audio"      /* blob: {sys_vol, alarm_vol} */

/* ---- 音频参数 ---- */
#define AUDIO_RATE          16000
#define AUDIO_TONE_HZ       2500        /* "嘀"的频率（小喇叭在 2~3k 最响;听感要调改这里） */
#define CHUNK_MS            20          /* 一次写 DMA 的时长;静音段每块处理一次请求（"嘀"进行中不响应,停铃最长等一声） */
#define CHUNK_SAMPLES       (AUDIO_RATE / 1000 * CHUNK_MS)
#define BEEP_MS             100         /* 一声"嘀" */
#define BEEP_SAMPLES        (AUDIO_RATE / 1000 * BEEP_MS)
#define BEEP_FADE_MS        5           /* "嘀"首尾淡入淡出 */
#define BEEP_AMP            12000       /* 峰值幅度 0~32767（约 -8.7dBFS）;整体响度再由音量档压 */

/* ---- 会话时序 ---- */
#define PA_SETTLE_MS        200         /* 功放开 → codec 上电 */
#define CODEC_SETTLE_MS     300         /* codec 上电 → 发声 */
#define DRAIN_MS            160         /* 尾音送完 → 掉电（要盖过 DMA 缓冲 120ms） */
#define HOLD_MS             1000        /* 会话结束前等后续请求的时长（重开一次要半秒,拖滑条中途停顿一下也别让它关） */

#define TASK_STACK          (6 * 1024)
#define TASK_PRIO           3
#define TASK_CORE           1           /* LVGL 在 core 0（架构 §5 双核分工） */
#define REQ_QUEUE_LEN       8

#define DEFAULT_SYS_VOL     100         /* 出厂默认两档都开到最大（2026-12-10 用户定） */
#define DEFAULT_ALARM_VOL   100

/* 节奏（用户:"嘀嘀嘀 嘀嘀嘀"）:正=嘀,负=间隔,单位 ms,一轮 2.5s。
 * 末项长间隔是循环时的轮间停顿;响一轮的提示到最后一声"嘀"为止 */
static const int16_t k_pattern[] = {
    BEEP_MS, -100, BEEP_MS, -100, BEEP_MS, -250,
    BEEP_MS, -100, BEEP_MS, -100, BEEP_MS, -1250,
};
#define PAT_TAIL_GAP    ((int)(sizeof(k_pattern) / sizeof(k_pattern[0])) - 1)

typedef enum {
    MODE_ONCE = 0,      /* 响一轮 */
    MODE_LOOP,          /* 循环到停铃 */
    MODE_SINGLE,        /* 试听:只响一声 */
} audio_mode_t;

typedef struct {
    uint8_t sys_vol;       /* 0~100 */
    uint8_t alarm_vol;     /* 0~100 */
} audio_cfg_t;

typedef struct {
    uint8_t slot;          /* ll_audio_slot_t */
    uint8_t mode;          /* audio_mode_t */
    uint8_t stop;
} audio_req_t;

static audio_cfg_t s_cfg = { DEFAULT_SYS_VOL, DEFAULT_ALARM_VOL };
static QueueHandle_t s_req = NULL;
static esp_codec_dev_handle_t s_dev = NULL;
static bool s_ready = false;
static int16_t *s_tone = NULL;      /* 一声"嘀"（BEEP_SAMPLES）,PSRAM */
static int16_t *s_zero = NULL;      /* 一块静音（CHUNK_SAMPLES）,PSRAM */
static bsp_task_psram_mem_t s_task_mem;

/* ------------------------------------------------------------------ */
/* 音量                                                                */
/* ------------------------------------------------------------------ */
static uint8_t slot_vol(uint8_t slot)
{
    return slot == LL_AUDIO_ALARM ? s_cfg.alarm_vol : s_cfg.sys_vol;
}

static void cfg_load(void)
{
    audio_cfg_t t;
    size_t len = sizeof(t);
    if (app_storage_nvs_get_blob(NVS_NS, NVS_KEY_VOL, &t, &len) == ESP_OK && len == sizeof(t)) {
        if (t.sys_vol <= APP_AUDIO_VOL_MAX && t.alarm_vol <= APP_AUDIO_VOL_MAX) s_cfg = t;
    }
}

uint8_t app_audio_get_vol(ll_audio_slot_t slot)
{
    return slot_vol((uint8_t)slot);
}

static void cfg_set(ll_audio_slot_t slot, uint8_t vol)
{
    if (slot != LL_AUDIO_SYS && slot != LL_AUDIO_ALARM) return;
    if (vol > APP_AUDIO_VOL_MAX) vol = APP_AUDIO_VOL_MAX;
    if (slot == LL_AUDIO_ALARM) s_cfg.alarm_vol = vol;
    else                         s_cfg.sys_vol = vol;
}

void app_audio_set_vol_live(ll_audio_slot_t slot, uint8_t vol)
{
    cfg_set(slot, vol);         /* 只改内存值（单字节写,播放任务读到的非新即旧）,不落盘 */
}

esp_err_t app_audio_set_vol(ll_audio_slot_t slot, uint8_t vol)
{
    cfg_set(slot, vol);
    /* 异步落盘:数据入队前被拷走,调用方（界面任务,栈在 PSRAM）既不碰 flash 也不等待;
     * 落盘结果由 storage_task 记日志。返回值只表示"是否成功交给 storage_task",
     * 调用方据此决定要不要更新自己记的"已保存值" */
    esp_err_t err = app_storage_nvs_set_blob_async(NVS_NS, NVS_KEY_VOL, &s_cfg, sizeof(s_cfg));
    if (err != ESP_OK) ESP_LOGW(TAG, "save vol failed: %s", esp_err_to_name(err));
    return err;
}

/* ------------------------------------------------------------------ */
/* 播放（以下函数都在 audio 任务里跑）                                  */
/* ------------------------------------------------------------------ */
/* 每声"嘀"起头取该档最新音量——闹钟响着时拖滑条,下一声就变了（拖动中界面每一步都调 set_vol_live）;0 = ES8311 硬件静音档 */
static void sync_vol(uint8_t slot, int *applied)
{
    const int v = slot_vol(slot);
    if (v != *applied) {
        esp_codec_dev_set_out_vol(s_dev, v);
        *applied = v;
    }
}

/* 处理排队的新请求。优先级:闹钟循环 > 倒计时一轮 > 试听一声。返回 true = 当前这轮让位:
 *  - 停铃:只针对循环中的闹钟;
 *  - 循环中来的其它提示:丢弃（试听/倒计时给闹钟让路）;
 *  - 一轮响着时来试听:丢弃（提示音不被试听打断）;
 *  - 其余:当前这轮中止,新请求放回队头,任务紧接着播它（后到的覆盖先到的）。 */
static bool pump(uint8_t cur_mode)
{
    audio_req_t r;
    bool quit = false;
    while (!quit && xQueueReceive(s_req, &r, 0) == pdTRUE) {
        if (r.stop) {
            quit = cur_mode == MODE_LOOP;
        } else if (cur_mode == MODE_ONCE && r.mode == MODE_SINGLE) {
            /* 丢弃 */
        } else if (cur_mode != MODE_LOOP) {
            quit = true;
            xQueueSendToFront(s_req, &r, 0);
        }
    }
    return quit;
}

/* 播一段节奏（ms>0 一声"嘀",<0 静音）,按 CHUNK_MS 分块写。返回 false = 让位或出错。
 * "嘀"进行中不处理请求:截在半截没有淡出会爆音,等这一声播完;静音段随时可让位。 */
static bool play_seg(int ms, uint8_t cur_mode)
{
    const bool tone = ms > 0;
    uint32_t left = (uint32_t)(tone ? ms : -ms) * (AUDIO_RATE / 1000);
    uint32_t off = 0;
    while (left > 0) {
        const uint32_t n = left < CHUNK_SAMPLES ? left : CHUNK_SAMPLES;
        void *src = tone ? (void *)&s_tone[off] : (void *)s_zero;
        if (esp_codec_dev_write(s_dev, src, (int)(n * sizeof(int16_t))) != ESP_CODEC_DEV_OK) {
            ESP_LOGW(TAG, "codec write failed");
            return false;
        }
        off += n;
        left -= n;
        if (!tone && left > 0 && pump(cur_mode)) return false;
    }
    return !pump(cur_mode);
}

/* 播一条请求。返回 false = 让位或出错 */
static bool play_request(const audio_req_t *req)
{
    const bool loop = req->mode == MODE_LOOP;
    int vol = -1;
    if (req->mode == MODE_SINGLE) {              /* 试听:一声"嘀" + 留个间隔,连发时听得出是一声声 */
        sync_vol(req->slot, &vol);
        return play_seg(BEEP_MS, MODE_SINGLE) && play_seg(-BEEP_MS, MODE_SINGLE);
    }
    do {
        for (int i = 0; i <= PAT_TAIL_GAP; i++) {
            if (!loop && i == PAT_TAIL_GAP) break;     /* 响一轮的不要轮间停顿 */
            if (k_pattern[i] > 0) sync_vol(req->slot, &vol);
            if (!play_seg(k_pattern[i], req->mode)) return false;
        }
    } while (loop);
    return true;
}

/* 只送静音、不看请求（会话收尾用） */
static void feed_silence(int ms)
{
    for (int left = ms; left > 0; left -= CHUNK_MS) {
        const int n = left < CHUNK_MS ? left : CHUNK_MS;
        esp_codec_dev_write(s_dev, s_zero, (int)(n * AUDIO_RATE / 1000 * sizeof(int16_t)));
    }
}

/* codec 上电:I2S 按采样率重配并使能、ES8311 起 DAC。失败回滚到关着的状态 */
static bool codec_on(void)
{
    esp_codec_dev_sample_info_t fs = {
        .sample_rate = AUDIO_RATE,
        .channel = 1,                 /* 单声道:库把数据放进 I2S 左声道槽给 ES8311 */
        .bits_per_sample = 16,
    };
    bsp_codec_i2s_wake();                          /* 库的 open 固定先 disable,通道得先是开着的（见 bsp_codec.h） */
    int ret = esp_codec_dev_open(s_dev, &fs);     /* 内部:按 fs 重配 I2S → 使能 I2S → 使能 codec */
    if (ret != ESP_CODEC_DEV_OK) {
        ESP_LOGW(TAG, "codec open failed: %d", ret);
        esp_codec_dev_close(s_dev);                /* 回滚半开状态,下次请求重来 */
        return false;
    }
    return true;
}

static void codec_off(void)
{
    esp_codec_dev_close(s_dev);                    /* 内部:codec 掉电 → I2S 停 */
}

/* 开会话:功放开 → 等稳定 → codec 上电 → 等输出建立。顺序不能反（见头注释防爆音①） */
static bool session_open(void)
{
    bsp_codec_pa_set(true);
    vTaskDelay(pdMS_TO_TICKS(PA_SETTLE_MS));
    if (!codec_on()) {
        bsp_codec_pa_set(false);
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(CODEC_SETTLE_MS));
    return true;
}

/* 收会话:送 100ms 静音并等 DMA 里的残留放完再掉电——最后一截"嘀"不被截断 */
static void session_close(void)
{
    feed_silence(100);
    vTaskDelay(pdMS_TO_TICKS(DRAIN_MS));
    codec_off();
    vTaskDelay(pdMS_TO_TICKS(PA_SETTLE_MS));
    bsp_codec_pa_set(false);
}

static void audio_task(void *arg)
{
    audio_req_t r;
    for (;;) {
        /* 等第一条请求。停铃请求走到这里 = 没有在响的循环,丢弃 */
        do {
            if (xQueueReceive(s_req, &r, portMAX_DELAY) != pdTRUE) return;
        } while (r.stop);

        /* 该档音量为 0 = 静音,不开会话;codec 打不开 = 这次放弃,下次请求再试 */
        if (slot_vol(r.slot) == 0 || !session_open()) continue;

        for (;;) {
            ESP_LOGI(TAG, "beep mode=%u slot=%u vol=%u", r.mode, r.slot, slot_vol(r.slot));
            play_request(&r);
            /* 会话保持:短时间内又来请求就不上下电 */
            if (xQueueReceive(s_req, &r, pdMS_TO_TICKS(HOLD_MS)) != pdTRUE || r.stop) break;
        }
        session_close();
    }
}

/* ------------------------------------------------------------------ */
/* 事件与入口                                                          */
/* ------------------------------------------------------------------ */
static esp_err_t enqueue(const audio_req_t *r)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    if (xQueueSend(s_req, r, 0) != pdTRUE) {
        ESP_LOGW(TAG, "request queue full, dropped");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t app_audio_beep(ll_audio_slot_t slot, bool loop)
{
    const audio_req_t r = { .slot = (uint8_t)slot, .mode = loop ? MODE_LOOP : MODE_ONCE, .stop = 0 };
    return enqueue(&r);
}

esp_err_t app_audio_preview(ll_audio_slot_t slot)
{
    const audio_req_t r = { .slot = (uint8_t)slot, .mode = MODE_SINGLE, .stop = 0 };
    return enqueue(&r);
}

esp_err_t app_audio_stop(void)
{
    const audio_req_t r = { .slot = 0, .mode = 0, .stop = 1 };
    return enqueue(&r);
}

static void on_alarm_fired(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base; (void)id; (void)data;
    app_audio_beep(LL_AUDIO_ALARM, true);
}

static void on_alarm_stopped(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base; (void)id; (void)data;
    app_audio_stop();
}

static void on_timer_fired(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base; (void)id; (void)data;
    app_audio_beep(LL_AUDIO_SYS, false);
}

/* 一声"嘀":正弦 + 首尾线性淡入淡出 */
static void tone_generate(void)
{
    const int fade = BEEP_FADE_MS * AUDIO_RATE / 1000;
    for (int i = 0; i < BEEP_SAMPLES; i++) {
        float env = 1.0f;
        if (i < fade)                      env = (float)i / fade;
        else if (i >= BEEP_SAMPLES - fade) env = (float)(BEEP_SAMPLES - 1 - i) / fade;
        s_tone[i] = (int16_t)(sinf(6.2831853f * AUDIO_TONE_HZ * i / AUDIO_RATE) * BEEP_AMP * env);
    }
}

esp_err_t app_audio_init(void)
{
    cfg_load();

    s_req = xQueueCreate(REQ_QUEUE_LEN, sizeof(audio_req_t));
    s_tone = heap_caps_calloc(BEEP_SAMPLES, sizeof(int16_t), MALLOC_CAP_SPIRAM);
    s_zero = heap_caps_calloc(CHUNK_SAMPLES, sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (s_req == NULL || s_tone == NULL || s_zero == NULL) {
        ESP_LOGE(TAG, "alloc failed, audio disabled");
        return ESP_OK;
    }
    tone_generate();

    /* 驱动起不来不挡整机:只是没声音（原因 bsp_codec 已记日志） */
    if (bsp_codec_init() != ESP_OK) {
        ESP_LOGW(TAG, "codec unavailable, audio disabled (vol sys %u alarm %u)",
                 s_cfg.sys_vol, s_cfg.alarm_vol);
        return ESP_OK;
    }
    s_dev = bsp_codec_playback();

    if (bsp_task_create_psram_stack_pinned(audio_task, "audio", TASK_STACK, NULL,
                                            TASK_PRIO, TASK_CORE, &s_task_mem) != pdPASS) {
        ESP_LOGE(TAG, "audio task create failed, audio disabled");
        return ESP_OK;
    }

    app_event_subscribe(LL_EV_ALARM_FIRED, on_alarm_fired, NULL);
    app_event_subscribe(LL_EV_ALARM_STOPPED, on_alarm_stopped, NULL);
    app_event_subscribe(LL_EV_TIMER_FIRED, on_timer_fired, NULL);

    s_ready = true;
    ESP_LOGI(TAG, "audio ready: %dHz tone %dHz, vol sys %u alarm %u",
             AUDIO_RATE, AUDIO_TONE_HZ, s_cfg.sys_vol, s_cfg.alarm_vol);
    return ESP_OK;
}
