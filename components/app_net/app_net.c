/* app_net — WiFi STA 管理（U8 配网,2026-12-04 重写）+ SNTP 对时
 *
 * 结构:一个常驻 net 工作任务（内部栈 4KB, prio 3——esp_wifi_init 要大块连续内部 RAM,
 * 必须"WiFi 先启、任务后建",见 PROJECT_MEMORY #27）独占所有 WiFi 驱动调用;
 * 事件回调（sys_evt）与 UI 只往命令队列投递。状态机与纪律见 app_net.h。
 * 内存:原 net_task 初始化完自删,现常驻多占 4KB 内部栈——换来重试退避/DHCP 超时/
 * SNTP 判无网/10 分钟重探/RSSI 轮询全在一个循环里按截止时间调度,不散落 timer。
 * SNTP 同步回调（lwIP 上下文,不碰 I2C）只发事件 + 投命令,RTC 由 app_clock 写。 */

#include <string.h>
#include <time.h>
#include <sys/time.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_netif_ip_addr.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_sntp.h"
#include "esp_system.h"
#include "nvs.h"               /* 仅用错误码 ESP_ERR_NVS_NOT_FOUND;NVS 读写一律经 app_storage */

#include "app_net.h"
#include "app_event.h"
#include "app_storage.h"
#include "bsp_rtc.h"
#include "user_config.h"

static const char *TAG = "app_net";

/* ---- 凭证（NVS ll/wifi_cred）---- */
#define CRED_NS   "ll"
#define CRED_KEY  "wifi_cred"
typedef struct {
    char ssid[NET_SSID_MAX + 1];
    char password[NET_PASS_MAX + 1];
} wifi_cred_t;
static wifi_cred_t s_cred;             /* 只在 net 任务写;读（快照）在自旋锁内 */
static bool s_have_cred = false;

/* ---- 对外快照（自旋锁保护:事件/LVGL/net 任务都会碰）---- */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static app_net_state_t s_state = NET_UNCONFIGURED;
static int8_t s_rssi = 0;
static char s_ip[16] = "";

static const char *state_name(app_net_state_t st)
{
    switch (st) {
    case NET_UNCONFIGURED: return "UNCONFIGURED";
    case NET_CONNECTING:   return "CONNECTING";
    case NET_CONNECTED:    return "CONNECTED";
    case NET_NO_INTERNET:  return "NO_INTERNET";
    case NET_AP_NOT_FOUND: return "AP_NOT_FOUND";
    case NET_AUTH_FAILED:  return "AUTH_FAILED";
    default:               return "?";
    }
}
const char *app_net_state_name(app_net_state_t st) { return state_name(st); }

static void set_ip(const char *ip)
{
    taskENTER_CRITICAL(&s_mux);
    strlcpy(s_ip, ip, sizeof(s_ip));
    taskEXIT_CRITICAL(&s_mux);
}
static void set_rssi(int8_t r)
{
    taskENTER_CRITICAL(&s_mux);
    s_rssi = r;
    taskEXIT_CRITICAL(&s_mux);
}

/* 状态变化才广播（载荷 uint8_t）;日志留痕 */
static void set_state(app_net_state_t st)
{
    bool changed;
    taskENTER_CRITICAL(&s_mux);
    changed = (s_state != st);
    s_state = st;
    taskEXIT_CRITICAL(&s_mux);
    if (!changed) return;
    ESP_LOGI(TAG, "net state -> %s", state_name(st));
    const uint8_t ev = (uint8_t)st;
    app_event_post(LL_EV_NET_STATE, &ev, sizeof(ev), 0);
}

bool app_net_is_connected(void)
{
    app_net_state_t st;
    taskENTER_CRITICAL(&s_mux);
    st = s_state;
    taskEXIT_CRITICAL(&s_mux);
    return st == NET_CONNECTED;
}

void app_net_get_info(app_net_info_t *out)
{
    if (out == NULL) return;
    taskENTER_CRITICAL(&s_mux);
    out->state = s_state;
    out->rssi  = s_rssi;
    memcpy(out->ip, s_ip, sizeof(out->ip));
    memcpy(out->ssid, s_have_cred ? s_cred.ssid : "", sizeof(out->ssid));
    taskEXIT_CRITICAL(&s_mux);
}

/* ---- 扫描结果（net 任务写;读取拷贝,索引越界返回 false）---- */
static wifi_ap_record_t s_ap[NET_SCAN_MAX];
static uint16_t s_ap_cnt = 0;

/* 内存水位探针（2026-11-23 加;口径与 esp_get_free_internal_heap_size() 一致,
 * 与 11-21 旧数字可比。internal=此刻余量;min=历史最低水位=真实峰值） */
#define HEAP_PROBE_CAPS (MALLOC_CAP_8BIT | MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)
static void log_heap(const char *where)
{
    ESP_LOGI(TAG, "heap[%s]: internal=%u min=%u all=%u", where,
             (unsigned)heap_caps_get_free_size(HEAP_PROBE_CAPS),
             (unsigned)heap_caps_get_minimum_free_size(HEAP_PROBE_CAPS),
             (unsigned)esp_get_free_heap_size());
}

/* ------------------------------------------------------------------ */
/* 命令队列:事件回调/UI → net 任务                                      */
/* ------------------------------------------------------------------ */
typedef struct {
    uint8_t cmd;
    uint8_t reason;      /* CMD_DISC:断开原因码 */
    int8_t  rssi;        /* 预留 */
} net_msg_t;
enum { CMD_START, CMD_CONNECT, CMD_DISCONNECT, CMD_SCAN, CMD_DISC, CMD_ASSOC, CMD_GOT_IP, CMD_SYNCED };

static QueueHandle_t s_q = NULL;

static void push_msg(uint8_t cmd, uint8_t reason, int8_t rssi)
{
    net_msg_t m = { .cmd = cmd, .reason = reason, .rssi = rssi };
    if (s_q == NULL || xQueueSend(s_q, &m, 0) != pdTRUE) {
        ESP_LOGW(TAG, "cmd %d dropped (queue full)", cmd);
    }
}

/* ------------------------------------------------------------------ */
/* 截止时间:net 任务循环按最近的一个到期动作调度                         */
/* ------------------------------------------------------------------ */
enum { DL_NONE = 0, DL_RETRY, DL_DHCP, DL_SNTP, DL_PROBE, DL_RSSI };
static uint8_t  s_dl = DL_NONE;
static uint32_t s_dl_ms = 0;

static uint32_t now_ms(void) { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }
static void dl_set(uint8_t kind, uint32_t in_ms) { s_dl = kind; s_dl_ms = now_ms() + in_ms; }
static void dl_clear(void) { s_dl = DL_NONE; }
static uint32_t dl_wait_ms(void)
{
    const int32_t d = (int32_t)(s_dl_ms - now_ms());
    return d <= 0 ? 1 : (uint32_t)d;
}

static const uint32_t k_backoff_ms[] = { 10000, 60000, 300000, 600000 };   /* 10s/1min/5min/10min 封顶 */
#define BACKOFF_STEPS (sizeof(k_backoff_ms) / sizeof(k_backoff_ms[0]))
#define AUTH_FAIL_STOP   3
#define DHCP_TIMEOUT_MS  30000
#define SNTP_WAIT_MS     60000
#define PROBE_MS         (10u * 60000u)
#define RSSI_POLL_MS     30000

static int s_retry_idx = 0;
static int s_auth_cnt = 0;
static bool s_auth_prev = false;      /* 上一次失败是认证类:紧随其后的 205 仍按密码错计（见 on_disconnected） */
static bool s_active = false;        /* 驱动 STA 非空闲（连接中或已关联/已连接） */
static bool s_self_disc = false;     /* 我们主动 disconnect 后驱动必报一次断开（原因 8 或 36）——
                                        * 这一次忽略。不能按原因码判:热点关闭/踢人时驱动也报 8
                                        * （2026-12-04 真机:按码忽略导致关热点后不再重试） */

static void self_disconnect(void)
{
    if (!s_active) return;           /* 驱动已空闲:不再调 disconnect,避免 s_self_disc 悬空吞掉下次真断开 */
    s_self_disc = true;
    s_active = false;
    esp_wifi_disconnect();
}

/* ------------------------------------------------------------------ */
/* WiFi 事件回调（sys_evt 任务）:只投命令,不碰驱动配置                   */
/* ------------------------------------------------------------------ */
static void sntp_sync_cb(struct timeval *tv)
{
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    if (tm_now.tm_year < 100) return;            /* 时间仍无效 */

    bsp_rtc_datetime_t dt = {
        .year   = (uint16_t)(tm_now.tm_year + 1900),
        .month  = (uint8_t)(tm_now.tm_mon + 1),
        .day    = (uint8_t)tm_now.tm_mday,
        .hour   = (uint8_t)tm_now.tm_hour,
        .minute = (uint8_t)tm_now.tm_min,
        .second = (uint8_t)tm_now.tm_sec,
        .weekday = (uint8_t)tm_now.tm_wday,
    };
    app_event_post(LL_EV_TIME_SYNCED, &dt, sizeof(dt), 0);
    ESP_LOGI(TAG, "SNTP synced: %04u-%02u-%02u %02u:%02u:%02u",
             dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second);
    push_msg(CMD_SYNCED, 0, 0);                 /* lwIP 定时器上下文:队列 0 等待,不阻塞 */
}

static void start_sntp(void)
{
    setenv("TZ", "CST-8", 1);                    /* 东八区 */
    tzset();
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, WIFI_NTP_SRV);
    esp_sntp_set_time_sync_notification_cb(sntp_sync_cb);
    esp_sntp_init();
    ESP_LOGI(TAG, "SNTP started (%s)", WIFI_NTP_SRV);
}
static bool s_sntp_started = false;

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        push_msg(CMD_START, 0, 0);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        push_msg(CMD_ASSOC, 0, 0);          /* 信号强度由 net 任务 esp_wifi_sta_get_ap_info 取 */
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *e = data;
        push_msg(CMD_DISC, e->reason, 0);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        char buf[16];
        esp_ip4addr_ntoa(&e->ip_info.ip, buf, sizeof(buf));
        set_ip(buf);
        ESP_LOGI(TAG, "got ip %s", buf);
        log_heap("got-ip");                     /* 连接（扫描/握手/DHCP）开销已发生 */
        if (!s_sntp_started) { s_sntp_started = true; start_sntp(); }
        push_msg(CMD_GOT_IP, 0, 0);
    }
}

/* ------------------------------------------------------------------ */
/* net 工作任务:全部 WiFi 驱动调用在此                                  */
/* ------------------------------------------------------------------ */
static void cred_load(void)
{
    wifi_cred_t t;
    size_t len = sizeof(t);
    if (app_storage_nvs_get_blob(CRED_NS, CRED_KEY, &t, &len) == ESP_OK && len == sizeof(t)
        && t.ssid[0] != '\0') {
        s_cred = t;
        s_have_cred = true;
        ESP_LOGI(TAG, "cred loaded: ssid=%s", s_cred.ssid);
    } else {
        s_have_cred = false;
        ESP_LOGI(TAG, "no cred (unconfigured)");
    }
}

static void cred_clear(void)
{
    memset(&s_cred, 0, sizeof(s_cred));
    s_have_cred = false;
}

/* 把当前凭证写进驱动。驱动在"正在连接"时拒绝 set_config（ESP_ERR_WIFI_STATE,2026-12-04 真机
 * abort 过）:换凭证前先 disconnect,并带重试;失败只记日志不 abort */
static esp_err_t apply_cred_config(void)
{
    wifi_config_t cfg = { 0 };
    strlcpy((char *)cfg.sta.ssid, s_cred.ssid, sizeof(cfg.sta.ssid));
    strlcpy((char *)cfg.sta.password, s_cred.password, sizeof(cfg.sta.password));
    cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;   /* 开放网络也接受;加密网络由密码决定 */
    cfg.sta.scan_method = WIFI_FAST_SCAN;

    self_disconnect();
    esp_err_t err = ESP_OK;
    for (int i = 0; i < 10; i++) {
        err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
        if (err == ESP_OK) return ESP_OK;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    ESP_LOGE(TAG, "set_config failed: %s", esp_err_to_name(err));
    return err;
}

static void start_attempt(void)
{
    dl_clear();
    set_rssi(0);
    set_ip("");
    set_state(NET_CONNECTING);
    s_active = true;
    const esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_connect: %s", esp_err_to_name(err));
        s_active = false;
    }
}

static void apply_cred_and_connect(void)
{
    if (!s_have_cred) { set_state(NET_UNCONFIGURED); return; }
    if (apply_cred_config() != ESP_OK) { s_active = false; return; }
    start_attempt();
}

static void retry_backoff(void)
{
    if (!s_have_cred) return;
    const uint32_t d = k_backoff_ms[s_retry_idx < BACKOFF_STEPS ? s_retry_idx : BACKOFF_STEPS - 1];
    s_retry_idx++;
    dl_set(DL_RETRY, d);
    ESP_LOGI(TAG, "retry in %us", (unsigned)(d / 1000));
}

static void refresh_rssi(void)
{
    wifi_ap_record_t rec;
    if (esp_wifi_sta_get_ap_info(&rec) == ESP_OK) set_rssi(rec.rssi);
}

static void do_scan(void)
{
    /* 全频段扫 2.4G,阻塞 3~5s;扫完按信号排序（驱动 sort_method 默认按信号）。
     * 驱动在"正在连接"期间拒绝扫描（ESP_ERR_WIFI_STATE,esp_wifi.h 文档）:一次尝试几秒内
     * 必出结果,等 1s 再试最多 8 次;仍失败就按 0 个报完成,UI 提示重试。
     * 期间到达的 WiFi 事件在队列里排队,扫完再处理,不丢 */
    wifi_scan_config_t sc = { .show_hidden = false };
    s_ap_cnt = 0;
    esp_err_t err;
    for (int i = 0; i < 8; i++) {
        err = esp_wifi_scan_start(&sc, true);
        if (err != ESP_ERR_WIFI_STATE) break;
        ESP_LOGI(TAG, "scan: sta connecting, retry in 1s");
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "scan start: %s", esp_err_to_name(err));
    } else {
        uint16_t n = NET_SCAN_MAX;
        if (esp_wifi_scan_get_ap_records(&n, s_ap) == ESP_OK) s_ap_cnt = n;
        /* 驱动里的 AP 列表是动态内存,读完即释放（超出上限没拷出来的条目也靠这一步释放） */
        esp_wifi_clear_ap_list();
        ESP_LOGI(TAG, "scan done: %u APs", (unsigned)s_ap_cnt);
    }
    const uint16_t cnt = s_ap_cnt;
    app_event_post(LL_EV_WIFI_SCAN_DONE, &cnt, sizeof(cnt), 0);
}

/* 断开原因分类（net 任务内,单线程逻辑） */
static void on_disconnected(uint8_t reason)
{
    /* 我们自己 disconnect 的那一次:什么都不动（截止时间/尝试标志原样）,直接消费掉 */
    if (s_self_disc) {
        s_self_disc = false;
        ESP_LOGI(TAG, "disconnected by self (reason %u), ignored", reason);
        return;
    }

    set_ip("");
    set_rssi(0);
    dl_clear();
    s_active = false;
    if (!s_have_cred) { set_state(NET_UNCONFIGURED); return; }

    /* 认证类失败（密码错）:连续 3 次停;驱动对错密码的报法不固定——2026-12-04 真机:先报 15
     * （4 次握手超时）,1s 后重试报 205（CONNECTION_FAIL）,205 若按"瞬时故障"走退避,
     * 状态会在"连接中/未连接"间摇摆、永远到不了"密码错误"。故紧随认证失败之后的 205
     * 仍算密码错（s_auth_prev）;拿不到热点/连上/换凭证都会清掉它 */
    const bool auth_kind = (reason == WIFI_REASON_AUTH_EXPIRE        /* 2 */
                          || reason == WIFI_REASON_AUTH_FAIL          /* 202 */
                          || reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT /* 15 */
                          || reason == WIFI_REASON_HANDSHAKE_TIMEOUT  /* 204 */
                          || (s_auth_prev && reason == WIFI_REASON_CONNECTION_FAIL)); /* 205 */
    if (auth_kind) {
        s_auth_prev = true;
        s_auth_cnt++;
        ESP_LOGW(TAG, "auth failure #%d (reason %u)", s_auth_cnt, reason);
        if (s_auth_cnt >= AUTH_FAIL_STOP) {
            set_state(NET_AUTH_FAILED);          /* 停:等用户重设凭证或重启 */
        } else {
            set_state(NET_CONNECTING);
            dl_set(DL_RETRY, 1000);
        }
        return;
    }
    s_auth_prev = false;
    s_auth_cnt = 0;

    switch (reason) {
    case WIFI_REASON_NO_AP_FOUND:                /* 201 路由器没开/不在家 */
    case WIFI_REASON_BEACON_TIMEOUT:             /* 200 出范围 */
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
        ESP_LOGW(TAG, "disconnected reason %u (no AP)", reason);
        set_state(NET_AP_NOT_FOUND);
        retry_backoff();
        break;
    default:                                     /* 8 关热点被踢（真机实测）,205 等瞬时故障:按找不到处理 */
        ESP_LOGW(TAG, "disconnected reason %u (transient)", reason);
        set_state(NET_AP_NOT_FOUND);
        retry_backoff();
        break;
    }
}

static void net_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(50));   /* 让 main 先建好 app_event/storage 依赖即动手 */

    ESP_ERROR_CHECK(esp_netif_init());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    /* 驱动配置只放 RAM（nvs_enable=false,原 STORAGE_FLASH）:凭证唯一真相是我们的 NVS
     * ll/wifi_cred——否则"忘记网络"后驱动残留的旧配置会在下次开机自动重连,且每次 set_config
     * 都多写一次 flash（2026-12-04 定） */
    cfg.nvs_enable = false;
    log_heap("before-init");
    const esp_err_t err = esp_wifi_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_init err=0x%x internal=%u — network degraded",
                 (int)err, (unsigned)esp_get_free_internal_heap_size());
        set_state(NET_UNCONFIGURED);
        vTaskDelete(NULL);
    }
    log_heap("after-init");

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL));

    cred_load();                     /* NVS 读经 storage_task;本任务内部栈 */
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    if (s_have_cred) apply_cred_config();   /* 开机:配置在 start 之前写好,驱动空闲必成功 */
    ESP_ERROR_CHECK(esp_wifi_start());   /* → STA_START 事件 → CMD_START:有凭证才连 */

    /* 内存全景:WiFi 驱动占的内部 RAM 此刻已锁定 */
    log_heap("after-start");

    net_msg_t m;
    for (;;) {
        /* 无截止时间 → 永远等命令（pdMS_TO_TICKS(portMAX_DELAY) 会溢出,须分支） */
        const TickType_t wait = (s_dl == DL_NONE) ? portMAX_DELAY : pdMS_TO_TICKS(dl_wait_ms());
        if (xQueueReceive(s_q, &m, wait) == pdTRUE) {
            switch (m.cmd) {
            case CMD_START:
                if (s_have_cred && !s_active) { s_retry_idx = 0; s_auth_cnt = 0; s_auth_prev = false; start_attempt(); }
                else if (!s_have_cred) set_state(NET_UNCONFIGURED);
                break;
            case CMD_CONNECT:              /* 新凭证:重写配置 + 连,计数清零 */
                s_retry_idx = 0;
                s_auth_cnt = 0;
                s_auth_prev = false;
                apply_cred_and_connect();
                break;
            case CMD_DISCONNECT:           /* 忘记网络 */
                dl_clear();
                s_auth_cnt = 0;
                s_auth_prev = false;
                cred_clear();
                self_disconnect();         /* 驱动非空闲时发 disconnect,随后的断开被 s_self_disc 消费 */
                set_ip("");
                set_rssi(0);
                set_state(NET_UNCONFIGURED);
                break;
            case CMD_SCAN:
                do_scan();
                break;
            case CMD_DISC:
                on_disconnected(m.reason);
                break;
            case CMD_ASSOC:                /* 关联成功:等 DHCP */
                refresh_rssi();
                dl_set(DL_DHCP, DHCP_TIMEOUT_MS);
                break;
            case CMD_GOT_IP:               /* 等 SNTP 60s 判"无网络" */
                s_retry_idx = 0;
                s_auth_cnt = 0;
                s_auth_prev = false;
                /* 重连后 SNTP 不会自己立刻再请求（lwIP 按 1h 周期）,不主动触发就要等到下个
                 * 周期才变 CONNECTED——2026-12-04 真机:重连拿到 IP 后 15s 无对时,时钟卡一直叹号 */
                if (s_sntp_started) esp_sntp_restart();
                dl_set(DL_SNTP, SNTP_WAIT_MS);
                break;
            case CMD_SYNCED:               /* 对时成功 = 互联网可用 */
                set_state(NET_CONNECTED);
                dl_set(DL_RSSI, RSSI_POLL_MS);
                break;
            default:
                break;
            }
            continue;
        }
        /* 截止时间到期 */
        switch (s_dl) {
        case DL_RETRY:
            dl_clear();
            start_attempt();
            if (!s_active) retry_backoff();
            break;
        case DL_DHCP:                      /* 关联了 30s 没 IP:路由器 DHCP 坏,按一次失败 */
            ESP_LOGW(TAG, "dhcp timeout, reconnect later");
            dl_clear();
            self_disconnect();             /* 随后的断开事件被消费;退避由此处排 */
            set_rssi(0);
            set_state(NET_AP_NOT_FOUND);
            retry_backoff();
            break;
        case DL_SNTP:
            set_state(NET_NO_INTERNET);
            dl_set(DL_PROBE, PROBE_MS);
            break;
        case DL_PROBE:                     /* 无网络:10 分钟重探一次 */
            refresh_rssi();
            esp_sntp_restart();
            dl_set(DL_PROBE, PROBE_MS);    /* 对上了 CMD_SYNCED 会改排 RSSI 轮询 */
            break;
        case DL_RSSI:
            refresh_rssi();
            dl_set(DL_RSSI, RSSI_POLL_MS);
            break;
        default:
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* 公共接口（任意任务）                                                 */
/* ------------------------------------------------------------------ */
esp_err_t app_net_init(void)
{
    /* WiFi 事件挂 default loop——由 app_event_init 创建（main 先于本 init）,不可重复创建 */
    if (s_q == NULL) s_q = xQueueCreate(8, sizeof(net_msg_t));
    if (s_q == NULL) return ESP_ERR_NO_MEM;
    /* 栈 4KB:esp_wifi_init 调用深,2KB 实测溢出（2026-11-21 真机）;优先级 3>main:
     * 建完即抢占 main,趁堆完整先拿走 esp_wifi_init 的大块连续内存 */
    if (xTaskCreate(net_task, "net", 4 * 1024, NULL, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "create net task failed");
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t app_net_set_cred(const char *ssid, const char *password)
{
    if (ssid == NULL || ssid[0] == '\0' || strlen(ssid) > NET_SSID_MAX
        || (password && strlen(password) > NET_PASS_MAX)) {
        return ESP_ERR_INVALID_ARG;
    }
    wifi_cred_t t = { 0 };
    strlcpy(t.ssid, ssid, sizeof(t.ssid));
    strlcpy(t.password, password ? password : "", sizeof(t.password));
    esp_err_t err = app_storage_nvs_set_blob(CRED_NS, CRED_KEY, &t, sizeof(t));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save cred failed: %s", esp_err_to_name(err));
        return err;
    }
    taskENTER_CRITICAL(&s_mux);
    s_cred = t;
    s_have_cred = true;
    taskEXIT_CRITICAL(&s_mux);
    push_msg(CMD_CONNECT, 0, 0);
    return ESP_OK;
}

esp_err_t app_net_forget(void)
{
    esp_err_t err = app_storage_nvs_erase_key(CRED_NS, CRED_KEY);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGE(TAG, "erase cred failed: %s", esp_err_to_name(err));
        return err;
    }
    push_msg(CMD_DISCONNECT, 0, 0);
    return ESP_OK;
}

esp_err_t app_net_scan_start(void)
{
    push_msg(CMD_SCAN, 0, 0);
    return ESP_OK;
}

uint16_t app_net_scan_count(void)
{
    return s_ap_cnt;
}

bool app_net_scan_get(uint16_t idx, wifi_ap_record_t *out)
{
    if (out == NULL || idx >= s_ap_cnt) return false;
    memcpy(out, &s_ap[idx], sizeof(*out));
    return true;
}
