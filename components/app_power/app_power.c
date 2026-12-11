/* app_power — 电源管理服务（S1.6 实体化,S1.6.6 改版：电压沿检测）
 * 5s 周期：VBAT 采集 → 百分比查表 → 串口日志 + LL_EV_BATTERY_STATE 上总线。
 * USB 在线检测（纯软件,零硬件,2026-11-14 用户方案,替代已弃用的 STAT 飞线）：
 *   插 USB 瞬间充电电流抬升端电压 +0.1V 级;拔出瞬间回落（满电最弱 ~0.03V）;
 *   正常放电缓变 ≤2mV/5s——按相邻采样差值的阶跃沿判定插拔。
 *   去抖采用"候选+一拍验证"：超阈值拍记为候选,下一拍出现 ≥15mV 反向回落
 *   则判负载瞬变假沿丢弃,否则确认（跳变只持续一拍,"连续两拍超阈"不成立）。
 * 低电保护：≤3.30V 串口告警、3s 后强制关机（USB 在线豁免;屏幕上的低电提示界面未做）;开机 1s 首检。
 * KEY1 长按 2s 软件关机（USB 供电时无效——USB 强制上电,硬件行为）。
 * KEY1 短按（<800ms）立即进入夜间模式（2026-12-08 用户定,替代原规划"短按=息屏"）：不看夜间开关与时段;
 *   手动进入的只有触摸能退（短按不退、时段/开关都不踢）;触摸退出后本次夜间时段内不再自动进入,出时段恢复;
 *   800ms~2s 之间松手不动作;开机 3s 后才监听按键（规避开机那一下被当短按）。
 * 小夜灯（U6,2026-12-03 用户定:取消夜灯页,改为按键触发）：BOOT 键长按 2s 开/关,任意页面生效;
 * 灯亮=背光 PWM 极限（duty 0,非 100% 档）+ UI 整屏白层（吃掉触摸）;灯亮期间夜间模式冻结（计时不进不出、
 * 触摸也不退）,关灯按原状态恢复;低电强制关机前先关灯;重启不恢复。 */

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "app_power.h"
#include "app_event.h"
#include "app_clock.h"
#include "app_storage.h"
#include "bsp_power.h"
#include "bsp_task.h"
#include "bsp_lcd.h"

static const char *TAG = "app_power";

/* 2026-12-02 栈搬 PSRAM（省内部 RAM 2KB,进度 §6.9）:key_task 不得直接调
 * flash 驱动 API（NVS/分区/文件系统,读也不行）,存储一律经 app_storage */
static bsp_task_psram_mem_t s_key_mem;

#define POWER_POLL_PERIOD_MS    5000    /* 采集周期 */
#define POWER_BOOT_DELAY_MS     1000    /* 开机后首测延时（低电保护尽早介入） */
#define KEY_SHUTDOWN_HOLD_MS    2000    /* KEY1 长按关机阈值 */
#define KEY_NIGHTLIGHT_HOLD_MS  2000    /* BOOT 长按切小夜灯阈值 */
#define KEY_POLL_MS             20      /* 按键轮询周期（2026-12-08:100→20,短按判定需要更细粒度） */
#define KEY_DEBOUNCE_N          2       /* KEY1 连续 N 次采样一致才认按下/松开（40ms 消抖） */
#define KEY_SHORT_PRESS_MS      800     /* KEY1 短按上限:确认按下到确认松开 < 800ms = 进入夜间模式 */
#define KEY_BOOT_GUARD_MS       3000    /* 开机后延迟监听按键（用户定:规避开机那一下;本任务在上电约 2s 处启动） */
#define VBAT_FORCE_OFF_MV       3300    /* ≤此值告警后延时 3s 强制关机 */

/* 电压沿检测参数（阈值经噪声 ±12mV/缓变 2mV/满电弱沿 30mV 三方权衡） */
#define USB_PLUGIN_TH_MV        50      /* 上沿阈值:插 USB 瞬间抬升 */
#define USB_PLUGOUT_TH_MV       25      /* 下沿阈值:拔出回落（覆盖满电弱沿） */
#define USB_EDGE_CANCEL_MV      15      /* 候选后一拍反向回落此幅度 → 假沿丢弃 */
#define USB_INIT_ONLINE_MV      4100    /* 开机首测初值:≥此值判 USB 在线 */

/* ---- 显示/夜间模式（U12a.2,2026-12-03）---- */
#define DISP_NS                 "ll"
#define DISP_KEY                "display"
#define NIGHT_IDLE_ENTER_MS     30000   /* 时段内无操作 30s 进入 */
#define PREVIEW_HOLD_MS         2000    /* 预览（拖动中/松手后）2s 内 tick 不覆盖背光,到期按当前模式恢复 */
#define BRIGHT_MIN              10
#define BRIGHT_MAX              100

static ll_display_cfg_t s_cfg = { .normal_pct = 100, .night_pct = 30, .night_en = false,
                                  .night_start_h = 22, .night_end_h = 7 };
static bool s_night = false;
static bool s_night_manual = false;      /* 当前夜间是电源键短按手动进的:只有触摸能退（2026-12-08） */
static bool s_night_auto_mute = false;   /* 手动进→触摸退之后,本次夜间时段内不再自动进入（出时段/改设置清除） */
static uint32_t s_last_activity_ms = 0;
static bool s_preview = false;
static uint32_t s_preview_ms = 0;
static bool s_nightlight = false;       /* 小夜灯（U6）:默认关,重启不恢复 */
static bool s_boot_key_disabled = false; /* BOOT 键开机读低 → 禁用夜灯键（接线异常保险） */

static ll_display_cfg_t s_saved;         /* 最近一次交给 storage_task 落盘的配置:与之相同就不写（见 display_save） */

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static uint8_t clamp_pct(int v)
{
    if (v < BRIGHT_MIN) return BRIGHT_MIN;
    if (v > BRIGHT_MAX) return BRIGHT_MAX;
    return (uint8_t)v;
}

static void display_load(void)
{
    ll_display_cfg_t t;
    size_t len = sizeof(t);
    if (app_storage_nvs_get_blob(DISP_NS, DISP_KEY, &t, &len) == ESP_OK && len == sizeof(t)) {
        t.normal_pct = clamp_pct(t.normal_pct);
        t.night_pct = clamp_pct(t.night_pct);
        if (t.night_start_h > 23) t.night_start_h = 22;
        if (t.night_end_h > 23) t.night_end_h = 7;
        s_cfg = t;
    }
    s_saved = s_cfg;                      /* 开机读到的（或默认的）即视为已在盘上 */
    ESP_LOGI(TAG, "display cfg: normal %u night %u, night %s %02u:00-%02u:00",
             s_cfg.normal_pct, s_cfg.night_pct, s_cfg.night_en ? "on" : "off",
             s_cfg.night_start_h, s_cfg.night_end_h);
}

/* 落盘:与上次已落盘的值相同就不写——只点一下滑条没拖、开关拨回原位、滚轮停回原位,都不产生 flash 写。
 * 异步写:界面任务只入队不等待,真正写的是 storage_task（2026-12-11 用户同意,对齐声音音量的做法;
 * 此前是同步等,写的几毫秒界面任务停在松手事件里） */
static void display_save(void)
{
    if (memcmp(&s_cfg, &s_saved, sizeof(s_cfg)) == 0) return;
    esp_err_t err = app_storage_nvs_set_blob_async(DISP_NS, DISP_KEY, &s_cfg, sizeof(s_cfg));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save display cfg failed: %s", esp_err_to_name(err));
        return;                           /* 没入队成功:s_saved 不动,下次改动会再写 */
    }
    s_saved = s_cfg;                      /* 落盘结果由 storage_task 记日志 */
}

/* 时段判定:起<止 区间内;起>止 跨午夜;起==止 全天 */
static bool in_night_window(uint8_t h)
{
    const uint8_t a = s_cfg.night_start_h, b = s_cfg.night_end_h;
    if (a == b) return true;
    return (a < b) ? (h >= a && h < b) : (h >= a || h < b);
}

static void apply_brightness(void)
{
    if (s_nightlight) {                   /* 灯亮期间 PWM 拉到硬件极限（用户定:不是 100% 档,是极限;
                                             含预览超时/夜间退出等所有恢复路径） */
        bsp_lcd_set_brightness_max();
        return;
    }
    bsp_lcd_set_brightness(s_night ? s_cfg.night_pct : s_cfg.normal_pct);
}

/* manual=true 仅用于电源键短按进入:标记"只有触摸能退" */
static void night_set(bool on, bool manual)
{
    if (s_night == on) return;
    s_night = on;
    s_night_manual = on && manual;
    apply_brightness();
    const bool ev = on;
    app_event_post(LL_EV_NIGHT_MODE, &ev, sizeof(ev), 0);
    ESP_LOGI(TAG, "night mode %s%s", on ? "on" : "off", (on && manual) ? " (manual)" : "");
}

/* 电源键短按:立即进入夜间模式（2026-12-08 用户定）。不看夜间开关与时段;
 * 已在夜间（不论手动/自动）无动作——短按不退出;小夜灯亮着无效（灯优先,与夜间冻结一致） */
static void night_enter_manual(void)
{
    if (s_night || s_nightlight) return;
    night_set(true, true);
}

/* 1s:时段 + 空闲判定（在 app_power_tick 的 1s 段调用,电压采集仍 5s 分频）。
 * 手动进入的夜间模式:开关关/时段外都不踢,只有触摸（app_power_notify_activity）能退 */
static void night_tick(void)
{
    const uint32_t now = now_ms();
    if (s_preview && (now - s_preview_ms) >= PREVIEW_HOLD_MS) {
        s_preview = false;                   /* 预览超时:按当前模式恢复 */
        apply_brightness();
    }
    if (s_nightlight) return;                /* 灯亮期间夜间模式冻结,不进不出 */
    if (s_night) {
        if (s_night_manual) return;
        if (!s_cfg.night_en) { night_set(false, false); return; }   /* 自动进入的:开关关掉即退出 */
    }
    else if (!s_cfg.night_en) return;

    const bsp_rtc_datetime_t *t = app_clock_get_time();
    if (t == NULL) return;
    const bool in_win = in_night_window(t->hour);
    if (!in_win) s_night_auto_mute = false;  /* 离开夜间时段:恢复自动进入 */

    if (s_night) {
        if (!in_win) night_set(false, false);       /* 自动进入的:时段外强制退出 */
    } else if (in_win && !s_night_auto_mute && !s_preview && (now - s_last_activity_ms) >= NIGHT_IDLE_ENTER_MS) {
        night_set(true, false);                     /* 时段内空闲 30s:自动进入 */
    }
}

const ll_display_cfg_t *app_power_display_cfg(void) { return &s_cfg; }
bool app_power_is_night(void) { return s_night; }

void app_power_notify_activity(void)
{
    s_last_activity_ms = now_ms();
    if (s_nightlight) return;      /* 灯亮期间夜间模式冻结:触摸只刷新活动时间,不退夜间
                                     * （与 night_tick 的冻结一致;白层吃掉触摸,但导航层仍会报到这里。
                                     * 2026-12-11 补:此前灯亮时摸一下会退出夜间,关灯回到正常亮度而不是夜间档） */
    if (!s_night) return;
    if (s_night_manual) {
        /* 手动进入的,触摸退了就是退了:本次夜间时段内不再自动进入（用户 2026-12-08 定）。
         * 时段外手动进的无需置——本就不会自动进;标志在 night_tick 出时段时清除 */
        const bsp_rtc_datetime_t *t = app_clock_get_time();
        if (t != NULL && in_night_window(t->hour)) {
            s_night_auto_mute = true;
            ESP_LOGI(TAG, "manual night dismissed by touch: auto-enter muted until window ends");
        }
    }
    night_set(false, false);           /* 夜间模式:触摸立即退出,重新计 30s */
}

void app_power_set_brightness(uint8_t pct, bool night_slot)
{
    pct = clamp_pct(pct);
    if (night_slot) s_cfg.night_pct = pct; else s_cfg.normal_pct = pct;
    display_save();
    /* 松手不立即恢复:预览值再保持 PREVIEW_HOLD_MS,然后 night_tick 按当前模式恢复到正确亮度
     * （2026-12-03 用户定:两根滑条拖动都实时预览,松手 2s 后回到当前模式的值）。
     * 此前松手即清预览标志、档位不匹配时又不重新应用,亮度会一直停在预览值不恢复 */
    s_preview = true;
    s_preview_ms = now_ms();
}

void app_power_preview_brightness(uint8_t pct)
{
    pct = clamp_pct(pct);
    s_preview = true;
    s_preview_ms = now_ms();
    bsp_lcd_set_brightness(pct);
}

void app_power_set_night_enabled(bool en)
{
    s_cfg.night_en = en;
    display_save();
    s_night_auto_mute = false;               /* 改设置=重新开始自动进入（防时段设成全天时静音永不解除） */
    night_tick();                            /* 关掉立刻退出;开启按空闲计时 */
}

void app_power_set_night_window(uint8_t start_h, uint8_t end_h)
{
    s_cfg.night_start_h = start_h % 24;
    s_cfg.night_end_h = end_h % 24;
    display_save();
    s_night_auto_mute = false;               /* 同上 */
    night_tick();
}

/* ---- 小夜灯（U6,2026-12-03 用户定）----
 * BOOT 键长按 2s 切换（key_task）,任意页面生效;开=背光 PWM 极限 duty 0（apply_brightness 统一出口）,
 * UI 订阅 NIGHTLIGHT_STATE 挂/收整屏白层并吃掉触摸;夜间状态 s_night 原样保留（冻结）,关灯恢复原档;
 * 按键也算"活动"——关灯后重新计 30s,避免刚关灯就进夜间。 */
static void nightlight_set(bool on)
{
    if (s_nightlight == on) return;
    s_nightlight = on;
    s_preview = false;
    s_last_activity_ms = now_ms();
    apply_brightness();
    const bool ev = on;
    app_event_post(LL_EV_NIGHTLIGHT_STATE, &ev, sizeof(ev), 0);
    ESP_LOGI(TAG, "nightlight %s", on ? "on" : "off");
}

bool app_power_is_nightlight(void) { return s_nightlight; }

void app_power_nightlight_toggle(void) { nightlight_set(!s_nightlight); }

/* 锂电电压→百分比（S1.6.2 标定后的典型曲线,单调递减）
 * 满电/90% 两档按供电状态区分（2026-11-13 定）：
 *   充电中（CV 被充电器顶在 4.2V）：≥4180 才算真满 100%,4100~4179 为 90%
 *   电池供电（充满拔线电压回落 ~4.1x）：≥4100 保持 100%,4000~4099 为 90%
 * 其余八档两态共用 */
static uint8_t vbat_to_percent(uint16_t mv, bool charging)
{
    if (charging) {
        if (mv >= 4180) return 100;
        if (mv >= 4100) return 90;
    }
    else {
        if (mv >= 4100) return 100;
        if (mv >= 4000) return 90;
    }
    static const struct { uint16_t mv; uint8_t pct; } table[] = {
        {4000, 80}, {3930, 70}, {3870, 60}, {3820, 50},
        {3780, 40}, {3700, 30}, {3600, 20}, {3450, 10},
    };
    for (int i = 0; i < (int)(sizeof(table) / sizeof(table[0])); i++) {
        if (mv >= table[i].mv) return table[i].pct;
    }
    return 5;   /* <3.45V:濒临关机（3.30V 由 power_task 强制关机保护） */
}

/* 1s tick（slow_tick 调度;原 5s 轮询在内部 5 分频,首测标志保留） */
void app_power_tick(void)
{
    night_tick();   /* 夜间模式判定走 1s 粒度（30s 空闲计时 + 预览超时）,不受下方 5s 分频影响 */

    /* 状态跨 tick 保持（原任务局部变量）;5s 分频+首测即测 */
    static int div = 0;
    static bool first = true;
    static bool usb_online = false;
    static uint16_t last_mv = 0;
    static int cand = 0;          /* 沿候选:+1 上沿 / -1 下沿 / 0 无 */
    static uint16_t cand_mv = 0;

    if (!first && (++div % 5) != 0) return;   /* 5s 分频 */
    div = 0;

    {
        uint16_t mv = 0;
        ll_battery_state_t st = {0};
        if (bsp_power_read_vbat_mv(&mv) != ESP_OK) return;

        if (last_mv == 0) {
            /* 首测：定 USB 在线初值（≥4100 大概率外电,含满电插着充电器） */
            last_mv = mv;
            usb_online = (mv >= USB_INIT_ONLINE_MV);
            ESP_LOGI(TAG, "first sample %umV, usb_online=%d", (unsigned)mv, usb_online);
        }
        else {
            const int delta = (int)mv - (int)last_mv;
            last_mv = mv;

            if (cand == 0) {
                /* 无候选:检测新沿 */
                if (delta >= USB_PLUGIN_TH_MV)        { cand = +1; cand_mv = mv; }
                else if (delta <= -USB_PLUGOUT_TH_MV) { cand = -1; cand_mv = mv; }
            }
            else {
                /* 有候选:一拍验证——反向回落 ≥15mV 判假沿（负载瞬变）,否则确认 */
                const int back = (int)mv - (int)cand_mv;
                if (cand == +1) {
                    if (back <= -USB_EDGE_CANCEL_MV) {
                        cand = 0;   /* 假沿丢弃 */
                    }
                    else if (!usb_online) {
                        usb_online = true;
                        ESP_LOGI(TAG, "USB plugged in (edge +%dmV)", delta);
                    }
                    /* 已在线的上沿无需处理 */
                }
                else {
                    if (back >= USB_EDGE_CANCEL_MV) {
                        cand = 0;
                    }
                    else if (usb_online) {
                        usb_online = false;
                        ESP_LOGI(TAG, "USB unplugged (edge %dmV)", delta);
                    }
                }
                if (cand != 0 && ((cand == +1) == usb_online)) cand = 0;   /* 候选已消化 */
            }
        }

        st.vbat_mv = mv;
        st.charging = usb_online;
        st.percent = vbat_to_percent(mv, usb_online);

        /* 串口日志（每周期一行,S1 验收口径） */
        ESP_LOGI(TAG, "vbat=%umV (~%u%%) %s",
                 (unsigned)st.vbat_mv, (unsigned)st.percent,
                 usb_online ? "USB" : "BATTERY");

        /* 每周期发事件（屏显 + S2 UI 订阅同源） */
        app_event_post(LL_EV_BATTERY_STATE, &st, sizeof(st), 0);

        /* 低电强制关机：≤3.30V 告警 3s 后断电（屏幕提示界面未做）。USB 在线豁免——充电可救回 */
        if (mv <= VBAT_FORCE_OFF_MV && !usb_online) {
            nightlight_set(false);            /* 先关夜灯（关的是极限亮度那一路） */
            ESP_LOGW(TAG, "LOW BATTERY %umV! shutdown in 3s", (unsigned)mv);
            vTaskDelay(pdMS_TO_TICKS(3000));
            bsp_power_shutdown();
            /* 电池模式此时断电;若期间插入 USB 则不会断——休眠等待人工处理 */
            for (;;) vTaskDelay(pdMS_TO_TICKS(60000));
        }
    }
}

/* KEY1:长按 2s 关机 + 短按进入夜间模式;BOOT 键:长按 2s 切小夜灯。
 * 开机先睡 KEY_BOOT_GUARD_MS 再监听（用户定:规避开机那一下被当短按;期间长按关机/夜灯键同样不响应）。
 * KEY1 短按判定（2026-12-08）:20ms 轮询 + 连续 2 次采样一致消抖;确认按下→确认松开 < KEY_SHORT_PRESS_MS
 * 才算短按,在松开时触发;按住满 KEY_SHUTDOWN_HOLD_MS 即关机（不等松手）;两者之间松手不动作
 * （防"想关机但手早松了"变成进夜间）;长按已触发过关机（USB 下关不掉）后本次按压不再当短按。
 * 电源键优先级最高:关机判定在前,与夜灯互不影响;BOOT 一次按下只触发一次（松开复位） */
static void key_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(KEY_BOOT_GUARD_MS));

    int hold_ms = 0, boot_hold_ms = 0;
    bool boot_fired = false;
    bool key_stable = false;       /* 消抖后的 KEY1 状态 */
    int key_diff_cnt = 0;          /* 原始采样与 key_stable 不同的连续次数 */
    bool long_fired = false;       /* 本次按压已触发过关机 */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(KEY_POLL_MS));

        /* KEY1 消抖:连续 KEY_DEBOUNCE_N 次采样与当前稳定态不同才翻转 */
        const bool p = bsp_power_is_key_pressed();
        if (p != key_stable) {
            if (++key_diff_cnt >= KEY_DEBOUNCE_N) {
                key_stable = p;
                key_diff_cnt = 0;
                if (p) {
                    hold_ms = 0;                       /* 确认按下 */
                    long_fired = false;
                } else if (!long_fired && hold_ms < KEY_SHORT_PRESS_MS) {
                    ESP_LOGI(TAG, "KEY1 short-press (%dms)", hold_ms);   /* 确认松开:短按 */
                    night_enter_manual();
                }
            }
        } else {
            key_diff_cnt = 0;
        }

        /* KEY1 按住计时,满 2s 关机 */
        if (key_stable) {
            hold_ms += KEY_POLL_MS;
            if (hold_ms >= KEY_SHUTDOWN_HOLD_MS && !long_fired) {
                long_fired = true;
                ESP_LOGW(TAG, "KEY1 long-press: shutdown");
                bsp_power_shutdown();   /* 电池模式随即断电;USB 模式关不掉,long_fired 防重复触发 */
            }
        }

        if (!s_boot_key_disabled && bsp_power_is_boot_pressed()) {
            if (!boot_fired) {
                boot_hold_ms += KEY_POLL_MS;
                if (boot_hold_ms >= KEY_NIGHTLIGHT_HOLD_MS) {
                    boot_fired = true;
                    app_power_nightlight_toggle();
                }
            }
        }
        else {
            boot_hold_ms = 0;
            boot_fired = false;
        }
    }
}

esp_err_t app_power_init(void)
{
    /* 显示/夜间配置:读 NVS、应用开机亮度、空闲计时从开机起算（U12a.2;bsp_lcd 已初始化）。
     * 不依赖电源硬件,放在电源 init 之前——电源失败降级不影响亮度/夜间 */
    display_load();
    apply_brightness();
    /* 空闲计时从开机起算:开机先正常显示页面,夜间模式开着也要 30s 无操作才进
     * （2026-12-07 U12 用户定;当天曾试过"开机就在时段内 → 直接夜间页",用户看真机后改回） */
    s_last_activity_ms = now_ms();

    /* 电源硬件失败不阻塞整机（电源功能降级） */
    esp_err_t err = bsp_power_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "power hw init failed, service degraded: %s", esp_err_to_name(err));
        return ESP_OK;
    }

    if (bsp_task_create_psram_stack(key_task, "pwr_key", 2 * 1024, NULL, 2, &s_key_mem) != pdPASS) {
        ESP_LOGE(TAG, "create key task failed, shutdown-key degraded");
        /* 不阻塞:电压监测走 slow_tick,仅长按关机降级 */
    }
    /* BOOT 键首试保险（2026-12-03）:空闲应读高（外部上拉）;开机即低说明引脚未接/被拉死,
     * 放任会在 key_task 里每 2s 误切一次夜灯——禁用并告警,等排查 */
    if (bsp_power_is_boot_pressed()) {
        s_boot_key_disabled = true;
        ESP_LOGW(TAG, "BOOT key (GPIO0) reads LOW at init - nightlight key disabled, check wiring");
    }
    ESP_LOGI(TAG, "power service ready (slow_tick %dms + key task, boot key %s)", POWER_POLL_PERIOD_MS,
             s_boot_key_disabled ? "disabled" : "ok");
    return ESP_OK;
}
