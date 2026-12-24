/* app_alarm — 闹钟引擎（S2.3）
 * 触发判定：1s 周期读 app_clock 缓存,时/分匹配且与上次触发分钟不同（去重）
 * → LL_EV_ALARM_FIRED（载荷 id）→ 响铃状态（30s 无操作自动停）;停铃（手动/超时）再发
 * LL_EV_ALARM_STOPPED——app_audio 据此停提示音（S3,2026-12-10）。
 * 列表变更（增删改/单次触发自删）→ LL_EV_ALARM_CHANGED（无载荷）,UI 据此重读——
 * 时钟卡的下一条闹钟只在分钟跳变时重算,没有这个通知增删后最长滞后 59s（2026-12-02）。
 * 存储：NVS namespace "ll" 键 "alarms",整个数组一个 blob,
 * 经 app_storage/storage_task 统一读写,app 层不直接触碰 nvs_*。
 * 并发（2026-12-24,板上网页服务"设备管理页"接入后有三个任务碰列表:LVGL 任务 / httpd 任务写,
 * slow_tick 每秒读）:s_lock 护内存里列表的读改写,也护"拷快照 + 交给 storage_task"这一下——
 * 快照和入队都在锁里,两个任务先后改列表时落盘顺序 = 修改顺序。（同日收工自查前落盘在锁外:
 * 拷完快照到入队之间被别的任务抢走、它那份先入了队的话,重启后会回退到旧列表。）
 * 锁最多等 500ms,等不到就照常做、但不放锁（没拿到就 give 等于替持有者解锁）。
 * 整份覆盖入口 app_alarm_replace_all() 给设备管理页用（一次落盘、一次通知,顺序 = 给定顺序）。 */

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "app_storage.h"

#include "app_alarm.h"
#include "app_event.h"
#include "app_clock.h"

static const char *TAG = "app_alarm";

#define NVS_NS          "ll"
#define NVS_KEY_ALARMS  "alarms"

/* 编译期测试闹钟：置 N 时 init 后自动添加一个 N 分钟后触发的单次闹钟
 * （S2.3 链路验证用,已于 S2.4 验收后归零;UI 编辑闹钟待 S2.5+/需求细化）
 * 2026-12-02 实测:app_alarm_init 早于 slow_tick_task 创建,init 内等不到 app_clock 首次缓存
 * (now 恒为 NULL),当时该机制不可用;2026-12-07 起 app_clock_init 末尾先读一次 RTC 填缓存
 * 且先于 app_alarm_init 调用,init 内即可取到时间(仅 RTC 初始化或首次读取失败等硬件异常时为 NULL),该机制可用。 */
#define ALARM_TEST_MIN_AFTER    0

typedef struct {
    ll_alarm_t list[APP_ALARM_MAX];
    /* 去重:每条闹钟上次已触发的"天+分钟"标签（weekday*1440+当天分钟,跨日自然重置） */
    uint16_t last_fired_tag[APP_ALARM_MAX];
    bool ringing;
    int ringing_id;
    uint8_t ring_countdown_s;
} alarm_state_t;

static alarm_state_t s_st;
static SemaphoreHandle_t s_lock = NULL;   /* 列表锁（见文件头"并发"）;init 里建,建不出来则不加锁 */

#define LOCK_WAIT_MS   500

/* 拿列表锁:最多等 LOCK_WAIT_MS（持有者可能在锁里等 storage_task 写完）。等不到告警后照常进出——
 * 宁可这一下不加锁,也不让界面 / 网页上的闹钟操作整个失效。返回是否真拿到了:没拿到就别去放
 * （FreeRTOS 的互斥量不校验持有者,没拿到就 give 等于替持有者解锁——2026-12-24 收工自查） */
static bool lock_take(void)
{
    if (s_lock == NULL) return false;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(LOCK_WAIT_MS)) != pdTRUE) {
        ESP_LOGW(TAG, "list lock timeout, proceed without lock");
        return false;
    }
    return true;
}

static void lock_give(bool taken)
{
    if (taken) xSemaphoreGive(s_lock);
}

/* 同步写(UI 增删改 / 网页整表替换):返回即已落盘;异步写(fire 单次自删):1s tick 里不等落盘
 * （只有 storage 队列满了才会等）,结果由 storage_task 记日志。两者都提交整份数组快照,由 storage_task 串行落盘。
 * 调用方须已拿列表锁:快照和入队都在锁里,落盘顺序才 = 修改顺序（见文件头"并发"） */
static void save_nvs_locked(bool async)
{
    esp_err_t err = async ?
        app_storage_nvs_set_blob_async(NVS_NS, NVS_KEY_ALARMS, s_st.list, sizeof(s_st.list)) :
        app_storage_nvs_set_blob(NVS_NS, NVS_KEY_ALARMS, s_st.list, sizeof(s_st.list));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save alarms failed(%s): %s", async ? "async" : "sync", esp_err_to_name(err));
    }
}

/* 没拿锁的调用方（add / remove / update / replace_all）走这里:同步写会在锁里等 storage_task 写完
 * （几毫秒到几十毫秒）,别的任务要列表就在这儿等一下;storage_task 自己不碰这把锁,不会死锁 */
static void save_nvs(bool async)
{
    const bool locked = lock_take();
    save_nvs_locked(async);
    lock_give(locked);
}

/* 列表变了就广播（无载荷,订阅者各自重读）;同步/异步落盘结果不影响通知 */
static void notify_changed(void)
{
    app_event_post(LL_EV_ALARM_CHANGED, NULL, 0, 0);
}

static void load_nvs(void)
{
    size_t len = sizeof(s_st.list);
    if (app_storage_nvs_get_blob(NVS_NS, NVS_KEY_ALARMS, s_st.list, &len) != ESP_OK ||
        len != sizeof(s_st.list)) {
        memset(s_st.list, 0, sizeof(s_st.list));
    }
}

static void fire(int id)
{
    s_st.ringing = true;
    s_st.ringing_id = id;
    s_st.ring_countdown_s = APP_ALARM_RING_S;

    int32_t payload = id;
    app_event_post(LL_EV_ALARM_FIRED, &payload, sizeof(payload), 0);
    ESP_LOGW(TAG, "ALARM %d fired: %02u:%02u (%s), ringing %us",
             id, s_st.list[id].hour, s_st.list[id].minute,
             s_st.list[id].repeat_mode == LL_ALARM_DAILY ? "daily" : "once",
             (unsigned)APP_ALARM_RING_S);

    if (s_st.list[id].repeat_mode == LL_ALARM_ONCE) {
        /* 单次闹钟响完即删（手机习惯语义,同时避免残留占满槽位） */
        const uint8_t h = s_st.list[id].hour, m = s_st.list[id].minute;
        memset(&s_st.list[id], 0, sizeof(ll_alarm_t));
        s_st.last_fired_tag[id] = 0;
        save_nvs_locked(true);   /* fire() 只在 app_alarm_tick 的锁里被调 */
        ESP_LOGI(TAG, "once alarm %02u:%02u removed after fire", h, m);
        notify_changed();
    }
}

/* 1s tick（slow_tick 调度） */
void app_alarm_tick(void)
{
    /* 响铃倒计时（无操作自动停） */
    if (s_st.ringing && --s_st.ring_countdown_s == 0) {
        app_alarm_stop();
    }

    const bsp_rtc_datetime_t *now = app_clock_get_time();
    if (now == NULL) return;   /* 时间未就绪（原任务循环 continue → tick 直接返回） */

    const uint16_t tag = (uint16_t)(now->weekday * 1440u + now->hour * 60u + now->minute);

    /* 整段比对拿着列表锁做:fire() 里的单次闹钟自删是异步入队 + 发事件,平时都不等;
     * 只有 storage 队列 / 事件队列满了才会在这把锁里等一下 */
    const bool locked = lock_take();
    for (int i = 0; i < APP_ALARM_MAX; i++) {
        if (!s_st.list[i].enabled) continue;
        if (s_st.list[i].hour != now->hour || s_st.list[i].minute != now->minute) continue;
        /* 重复档位过滤（weekday:0=周日,1~6=周一~六） */
        if (s_st.list[i].repeat_mode == LL_ALARM_WORKWEEK &&
            (now->weekday == 0 || now->weekday == 6)) continue;
        if (s_st.list[i].repeat_mode == LL_ALARM_MON_SAT && now->weekday == 0) continue;
        if (s_st.last_fired_tag[i] == tag) continue;   /* 同一天同一分钟只触发一次 */

        s_st.last_fired_tag[i] = tag;
        fire(i);
    }
    lock_give(locked);
}

esp_err_t app_alarm_init(void)
{
    memset(&s_st, 0, sizeof(s_st));
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) ESP_LOGW(TAG, "list lock not created, list accesses unlocked");
    load_nvs();

#if ALARM_TEST_MIN_AFTER > 0
    {
        /* app_clock_init 末尾已先读 RTC 填缓存(2026-12-07)且先于本 init,now 可直接取到;
         * 下方 1.5s 延时是旧等待逻辑的遗留(当时要等 slow_tick 首拍),已无必要 */
        vTaskDelay(pdMS_TO_TICKS(1500));
        const bsp_rtc_datetime_t *now = app_clock_get_time();
        if (now) {
            const uint16_t m = (uint16_t)(now->hour * 60u + now->minute + ALARM_TEST_MIN_AFTER);
            ll_alarm_t t = {
                .enabled = true,
                .hour = (uint8_t)(m / 60 % 24),
                .minute = (uint8_t)(m % 60),
                .repeat_mode = LL_ALARM_ONCE,
            };
            int id = app_alarm_add(&t);
            ESP_LOGW(TAG, "TEST alarm id=%d at %02u:%02u (%d min later)",
                     id, t.hour, t.minute, ALARM_TEST_MIN_AFTER);
        }
    }
#endif

    int n = 0;
    for (int i = 0; i < APP_ALARM_MAX; i++) {
        if (s_st.list[i].enabled) n++;
    }

    ESP_LOGI(TAG, "alarm engine ready (%d enabled, slow_tick)", n);
    return ESP_OK;
}

int app_alarm_add(const ll_alarm_t *alarm)
{
    if (alarm == NULL) return -1;
    int id = -1;
    const bool locked = lock_take();
    for (int i = 0; i < APP_ALARM_MAX; i++) {
        /* 空槽判定:未使能且时间全 0 */
        if (!s_st.list[i].enabled && s_st.list[i].hour == 0 && s_st.list[i].minute == 0) {
            s_st.list[i] = *alarm;
            s_st.last_fired_tag[i] = 0;
            id = i;
            break;
        }
    }
    lock_give(locked);
    if (id >= 0) {
        save_nvs(false);
        notify_changed();
    }
    return id;
}

esp_err_t app_alarm_remove(int id)
{
    if (id < 0 || id >= APP_ALARM_MAX) return ESP_ERR_INVALID_ARG;
    const bool locked = lock_take();
    memset(&s_st.list[id], 0, sizeof(ll_alarm_t));
    s_st.last_fired_tag[id] = 0;
    lock_give(locked);
    save_nvs(false);
    notify_changed();
    return ESP_OK;
}

esp_err_t app_alarm_update(int id, const ll_alarm_t *alarm)
{
    if (id < 0 || id >= APP_ALARM_MAX || alarm == NULL) return ESP_ERR_INVALID_ARG;
    const bool locked = lock_take();
    s_st.list[id] = *alarm;
    s_st.last_fired_tag[id] = 0;
    lock_give(locked);
    save_nvs(false);
    notify_changed();
    return ESP_OK;
}

int app_alarm_replace_all(const ll_alarm_t *list, int n)
{
    if (list == NULL || n < 0 || n > APP_ALARM_MAX) return -1;
    for (int i = 0; i < n; i++) {
        if (list[i].hour > 23 || list[i].minute > 59 ||
            list[i].repeat_mode > (uint8_t)LL_ALARM_MON_SAT) return -1;
    }

    const bool locked = lock_take();
    memset(s_st.list, 0, sizeof(s_st.list));
    /* last_fired_tag 不清:闹钟还落在原来的下标上时,同一分钟内刚响过的原样重存,不会再响第二遍;
     * 换了时间的闹钟旧标签对不上,照常会响（列表重排后下标变了的,同一分钟里可能再响一遍——极边界,不管） */
    for (int i = 0; i < n; i++) {
        s_st.list[i] = list[i];
    }
    lock_give(locked);
    save_nvs(false);
    notify_changed();
    return n;
}

int app_alarm_get_all(ll_alarm_t *out, int max)
{
    int n = 0;
    const bool locked = lock_take();
    for (int i = 0; i < APP_ALARM_MAX && n < max; i++) {
        if (s_st.list[i].enabled || s_st.list[i].hour || s_st.list[i].minute) {
            out[n++] = s_st.list[i];
        }
    }
    lock_give(locked);
    return n;
}

int app_alarm_get_with_ids(ll_alarm_t *out, int *ids, int max)
{
    int n = 0;
    const bool locked = lock_take();
    for (int i = 0; i < APP_ALARM_MAX && n < max; i++) {
        if (s_st.list[i].enabled || s_st.list[i].hour || s_st.list[i].minute) {
            out[n] = s_st.list[i];
            ids[n] = i;
            n++;
        }
    }
    lock_give(locked);
    return n;
}

/* repeat_mode → 周几会响（weekday:0=周日,1~6=周一~六）;与 tick 的过滤规则同源 */
static bool repeats_on_day(const ll_alarm_t *a, uint8_t weekday)
{
    if (a->repeat_mode == LL_ALARM_WORKWEEK) return weekday != 0 && weekday != 6;
    if (a->repeat_mode == LL_ALARM_MON_SAT)  return weekday != 0;
    return true;   /* DAILY;ONCE 过点后引擎次日仍会响（响完才自删）,按每天候选 */
}

int app_alarm_next(const bsp_rtc_datetime_t *now, uint8_t *out_hour, uint8_t *out_minute)
{
    if (now == NULL) return -1;
    const int nowm = now->hour * 60 + now->minute;
    int best = -1;
    int32_t best_d = 0x7FFFFFFF;
    uint8_t best_h = 0, best_m = 0;
    const bool locked = lock_take();
    for (int i = 0; i < APP_ALARM_MAX; i++) {
        const ll_alarm_t *a = &s_st.list[i];
        if (!a->enabled) continue;
        /* 从今天起找最近的一个"会响的日子":今天已过点看明天;7 天内必有一天（全天类第 1 天就中） */
        for (int d = 0; d < 7; d++) {
            if (!repeats_on_day(a, (uint8_t)((now->weekday + d) % 7))) continue;
            const int32_t delta = d * 1440 + (a->hour * 60 + a->minute) - nowm;
            if (delta <= 0) continue;       /* 今天这一刻已过（含正在响的那一分钟） */
            if (delta < best_d) { best_d = delta; best = i; best_h = a->hour; best_m = a->minute; }
            break;                          /* 该闹钟最近一天找到即可,再往后只会更远 */
        }
    }
    lock_give(locked);
    if (best < 0) return -1;
    if (out_hour)   *out_hour = best_h;
    if (out_minute) *out_minute = best_m;
    return best;
}

bool app_alarm_is_ringing(void)
{
    return s_st.ringing;
}

esp_err_t app_alarm_stop(void)
{
    if (s_st.ringing) {
        ESP_LOGI(TAG, "alarm %d stopped", s_st.ringing_id);
        s_st.ringing = false;
        /* 停铃事件（2026-12-10 S3）:与 ALARM_FIRED 成对。手动停（横幅/语音）与 30s 超时自停
         * 都经本函数,订阅者（app_audio 停提示音）不必区分是谁停的 */
        app_event_post(LL_EV_ALARM_STOPPED, NULL, 0, 0);
    }
    return ESP_OK;
}
