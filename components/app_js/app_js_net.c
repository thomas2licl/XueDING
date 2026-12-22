/* app_js_net — 原生接口 net.*（2026-12-22）
 *
 *   net.state() → 0..5              网络状态（app_net_state_t:0 未配置 1 连接中 2 已连接 3 无网络
 *                                   4 找不到热点 5 密码错误）
 *   net.info() → {state, ssid, rssi, ip}
 *   net.fetch(url, cb) → bool       异步 HTTP(S) GET。URL 须以 http:// 或 https:// 开头、不超过 239 字节。
 *                                   没网直接返回 false、不发请求;
 *                                   发出去了返回 true,取完在 js 任务里调 cb(err, body):
 *                                   成功 err = null、body 是字符串;失败 err 是错误描述、body = null。
 *                                   正文最多 8KB（超出截断）;连接和每次读写各 10 秒超时（不是整次的截止时间）;
 *                                   同时在途最多 4 个,其中 HTTPS 最多 2 个（内部 RAM 所限）。
 *
 * 取网页在一个临时任务里做（内部 RAM 栈 12KB,TLS 握手要用;取完任务自删）,
 * 不占 js 任务的时间;mbedTLS 的缓冲按本工程配置走内部 RAM,只在取的这几十毫秒到几秒里占。 */

#include <string.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"

#include "quickjs.h"
#include "app_net.h"

#include "app_js_internal.h"

static const char *TAG = "app_js_net";

#define NET_FETCH_SLOTS        4
/* 同时在途的 HTTPS 上限。实测一个 HTTPS 取网页在正文读完那一刻占约 47KB 内部 RAM
 * （任务栈与 HTTP 客户端约 15KB + mbedTLS 约 32KB）,连上网后内部空闲共约 155KB:
 * 两个同时剩 60~65KB,再开第三个只剩十几KB（2026-12-22 上板实测）。
 * 纯 HTTP 不建 TLS,每个约 15KB。
 * TLS 的内存是任务起来之后才申请的,调 fetch 的那一刻看空闲量拦不住,所以按个数限。 */
#define NET_FETCH_HTTPS_MAX    2
#define NET_FETCH_MAX_BODY     (8 * 1024)
#define NET_FETCH_TIMEOUT_MS   10000
/* 优先级与 js 任务相同（同 PROJECT_MEMORY #101 的道理:脚本发起的重活不挡别人）。
 * 它绝大部分时间阻塞在网络上,低优先级不影响取回速度。最初给了 4（比界面任务还高）;
 * 降到 1 后握手那几帧的 flush 最大值只从 45~48ms 变成 44~45ms——这点抖动主要不是它造成的
 * （原因没查实）,降优先级是按原则做,别指望它治卡顿（#108） */
#define NET_FETCH_TASK_STACK   (12 * 1024)
#define NET_FETCH_TASK_PRIO    1
#define NET_URL_MAX            240

typedef struct {
    char url[NET_URL_MAX];
    char *body;          /* PSRAM,NET_FETCH_MAX_BODY + 1 */
    size_t len;
    int status;          /* HTTP 状态码;没拿到 = 0 */
    esp_err_t err;       /* 传输层结果 */
    uint32_t internal_free;   /* 连着服务器、正文读完那一刻的内部 RAM 空闲（TLS 缓冲还占着） */
    bool truncated;
    bool used;
    bool is_tls;
    uint8_t idx;
    app_js_cb_t *cb;
} net_fetch_t;

static net_fetch_t *s_fetch;

/* 临时任务:取完投一条作业回 js 任务,然后自删 */
static void fetch_worker(void *arg)
{
    net_fetch_t *f = arg;
    esp_http_client_config_t cfg = {
        .url = f->url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = NET_FETCH_TIMEOUT_MS,
        .user_agent = "LocalLife/0.1 (ESP32-S3)",
        .keep_alive_enable = false,
    };
    esp_http_client_handle_t client;
    int64_t total = -1;
    int r = 0;
    bool posted = false;
    int tries;

    client = esp_http_client_init(&cfg);
    if (client != NULL) {
        f->err = esp_http_client_open(client, 0);
        if (f->err == ESP_OK) {
            total = esp_http_client_fetch_headers(client);
            f->status = esp_http_client_get_status_code(client);
            f->len = 0;
            while (f->len < NET_FETCH_MAX_BODY &&
                   (r = esp_http_client_read(client, f->body + f->len,
                                            NET_FETCH_MAX_BODY - f->len)) > 0) {
                f->len += (size_t)r;
            }
            if (r < 0)
                f->err = ESP_FAIL;
            f->truncated = (total > NET_FETCH_MAX_BODY);
            if (f->err == ESP_OK && !f->truncated && f->len >= NET_FETCH_MAX_BODY) {
                char extra;   /* 装满了也没超 Content-Length,或者根本没有 Content-Length:再读一个字节看后面还有没有 */
                f->truncated = (esp_http_client_read(client, &extra, 1) > 0);
            }
        }
        /* 内部 RAM 空闲:成功时 TLS 还连着（正文读完、还没 close）,是最吃内存的一刻;
         * 失败时是出错那一刻的值,只作参考 */
        f->internal_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        if (f->err == ESP_OK)
            esp_http_client_close(client);
        esp_http_client_cleanup(client);
    } else {
        f->err = ESP_FAIL;
    }
    /* 结果必须投回 js 任务,槽位、回调、正文缓冲是在那边收回去的。队列满了不能丢——
     * 丢了这一槽就永远占着,漏两次 HTTPS 就再也发不出去。等 js 任务消化一下再投,最多等 1 秒 */
    for (tries = 0; tries < 50 && !posted; tries++) {
        posted = app_js_post(APP_JS_JOB_FETCH, APP_JS_NO_SLOT, &f->idx, 1);
        if (!posted)
            vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (!posted)
        ESP_LOGE(TAG, "fetch #%d result dropped (job queue full for 1 s), slot leaked", f->idx);
    vTaskDelete(NULL);
}

/* js 任务里调:把结果交给脚本的回调 */
void app_js_net_fetch_done(int idx)
{
    JSContext *ctx = app_js_ctx();
    net_fetch_t *f;
    JSValue argv[2];
    char msg[48];

    if (ctx == NULL || s_fetch == NULL || idx < 0 || idx >= NET_FETCH_SLOTS || !s_fetch[idx].used)
        return;
    f = &s_fetch[idx];
    if (f->err == ESP_OK && f->status >= 200 && f->status < 300) {
        argv[0] = JS_NULL;
        argv[1] = JS_NewStringLen(ctx, f->body, f->len);
    } else {
        if (f->err != ESP_OK)
            snprintf(msg, sizeof(msg), "request failed (%s)", esp_err_to_name(f->err));
        else
            snprintf(msg, sizeof(msg), "http %d", f->status);
        argv[0] = JS_NewString(ctx, msg);
        argv[1] = JS_NULL;
    }
    ESP_LOGI(TAG, "fetch #%d %s: status %d, %u B%s, internal free %u B", idx,
             (f->err == ESP_OK) ? "ok" : esp_err_to_name(f->err), f->status, (unsigned)f->len,
             f->truncated ? " (truncated)" : "", (unsigned)f->internal_free);
    app_js_cb_call(f->cb, 2, argv);
    JS_FreeValue(ctx, argv[0]);
    JS_FreeValue(ctx, argv[1]);
    app_js_cb_release(f->cb);
    f->cb = NULL;
    heap_caps_free(f->body);
    f->body = NULL;
    f->used = false;
}

static JSValue net_fetch(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *url;
    size_t ulen;
    net_fetch_t *f;
    bool is_tls;
    int free_slot = -1;
    int tls_busy = 0;
    int i;

    (void)this_val;
    if (argc < 2 || !JS_IsFunction(ctx, argv[1]))
        return JS_ThrowTypeError(ctx, "fetch(url, cb): cb must be a function");
    url = JS_ToCStringLen2(ctx, &ulen, argv[0], 0);
    if (url == NULL)
        return JS_EXCEPTION;
    if (ulen == 0 || ulen >= NET_URL_MAX) {
        JS_FreeCString(ctx, url);
        return JS_ThrowTypeError(ctx, "fetch(): url too long (max %d bytes)", NET_URL_MAX - 1);
    }
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) {
        JS_FreeCString(ctx, url);
        return JS_ThrowTypeError(ctx, "fetch(): url must start with http:// or https://");
    }
    if (!app_net_is_connected()) {
        JS_FreeCString(ctx, url);
        return JS_FALSE;
    }
    is_tls = (strncmp(url, "https://", 8) == 0);
    for (i = 0; i < NET_FETCH_SLOTS; i++) {
        if (s_fetch[i].used) {
            if (s_fetch[i].is_tls)
                tls_busy++;
        } else if (free_slot < 0) {
            free_slot = i;
        }
    }
    if (is_tls && tls_busy >= NET_FETCH_HTTPS_MAX) {
        JS_FreeCString(ctx, url);
        return JS_ThrowInternalError(ctx, "too many https fetches in flight (%d)", tls_busy);
    }
    if (free_slot < 0) {
        JS_FreeCString(ctx, url);
        return JS_ThrowInternalError(ctx, "too many fetches in flight (%d)", NET_FETCH_SLOTS);
    }
    f = &s_fetch[free_slot];
    strlcpy(f->url, url, sizeof(f->url));
    JS_FreeCString(ctx, url);

    f->cb = app_js_cb_hold(argv[1]);
    f->body = heap_caps_malloc(NET_FETCH_MAX_BODY + 1, MALLOC_CAP_SPIRAM);
    if (f->cb == NULL || f->body == NULL) {
        app_js_cb_release(f->cb);
        f->cb = NULL;
        heap_caps_free(f->body);
        f->body = NULL;
        return JS_ThrowInternalError(ctx, "fetch: no memory / callback slots full");
    }
    f->len = 0;
    f->status = 0;
    f->err = ESP_ERR_INVALID_STATE;
    f->truncated = false;
    f->is_tls = is_tls;
    f->idx = (uint8_t)free_slot;
    f->used = true;
    if (xTaskCreate(fetch_worker, "js_fetch", NET_FETCH_TASK_STACK, f, NET_FETCH_TASK_PRIO, NULL) != pdPASS) {
        app_js_cb_release(f->cb);
        f->cb = NULL;
        heap_caps_free(f->body);
        f->body = NULL;
        f->used = false;
        return JS_ThrowInternalError(ctx, "fetch: task create failed");
    }
    return JS_TRUE;
}

static JSValue net_state(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    app_net_info_t info;

    (void)this_val;
    (void)argc;
    (void)argv;
    app_net_get_info(&info);
    return JS_NewInt32(ctx, (int)info.state);
}

static JSValue net_info(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    app_net_info_t info;
    JSValue obj;

    (void)this_val;
    (void)argc;
    (void)argv;
    app_net_get_info(&info);
    obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "state", JS_NewInt32(ctx, (int)info.state));
    JS_SetPropertyStr(ctx, obj, "ssid", JS_NewString(ctx, info.ssid));
    JS_SetPropertyStr(ctx, obj, "rssi", JS_NewInt32(ctx, info.rssi));
    JS_SetPropertyStr(ctx, obj, "ip", JS_NewString(ctx, info.ip));
    return obj;
}

bool app_js_net_register(JSContext *ctx)
{
    JSValue global, obj;

    if (s_fetch == NULL)
        s_fetch = heap_caps_calloc(NET_FETCH_SLOTS, sizeof(*s_fetch), MALLOC_CAP_SPIRAM);
    if (s_fetch == NULL)
        return false;

    global = JS_GetGlobalObject(ctx);
    obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "state", JS_NewCFunction(ctx, net_state, "state", 0));
    JS_SetPropertyStr(ctx, obj, "info", JS_NewCFunction(ctx, net_info, "info", 0));
    JS_SetPropertyStr(ctx, obj, "fetch", JS_NewCFunction(ctx, net_fetch, "fetch", 2));
    JS_SetPropertyStr(ctx, global, "net", obj);
    JS_FreeValue(ctx, global);
    return true;
}
