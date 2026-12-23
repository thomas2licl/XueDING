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
 *                                   同时在途最多 4 个,其中 HTTPS 的上限见 NET_FETCH_HTTPS_MAX（现配置下也是 4）。
 *
 * 取网页在一个临时任务里做,不占 js 任务的时间。这个任务的栈 12KB 放在 PSRAM（2026-12-23 起;xTaskCreateWithCaps,
 * PSRAM 不够时退回内部 RAM 栈）。它不碰 flash 驱动（证书包是编进固件的常量,经缓存读;HTTP / TLS / lwIP 不写 flash）,
 * 所以符合"栈在 PSRAM 的任务不得调 flash 驱动"的纪律（bsp_task.h）;万一有谁调了,IDF 关 cache 前的断言会当场 abort 留日志。
 * 任务不能自己删自己（静态分配的栈 idle 任务不回收;IDF 的 vTaskDeleteWithCaps(NULL) 要另起临时任务收尸、失败还 abort）——
 * 它取完把自己挂起,由 js 任务处理结果时用 vTaskDeleteWithCaps() 删掉并当场回收栈和 TCB。
 * mbedTLS 的缓冲按本工程配置走 PSRAM（CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC,2026-12-23 起）,不占内部 RAM;
 * 这样一次取网页占的内部 RAM 只剩 HTTP 客户端的零碎,实测约 5KB（原先是约 47KB）。 */

#include <string.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"

#include "quickjs.h"
#include "app_net.h"

#include "app_js_internal.h"

static const char *TAG = "app_js_net";

#define NET_FETCH_SLOTS        4
/* 同时在途的 HTTPS 上限,随 mbedTLS 的内存放哪走（sdkconfig.defaults 的 CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC）。
 * 连上网、对完时的内部空闲约 155KB。2026-12-23 同一份脚本、几版固件实测（正文读完、TLS 还连着那一刻的内部空闲）:
 *  - mbedTLS 在内部 RAM、取网页任务栈也在内部 RAM（IDF 默认,2026-12-22 及之前的配置）:一个 HTTPS 之后剩约 108.7KB
 *    ——占约 47KB（任务栈与 HTTP 客户端约 15KB + mbedTLS 约 32KB）;两个同时剩约 64.3KB,再开第三个只剩十几KB → 上限 2。
 *  - mbedTLS 在 PSRAM、任务栈还在内部 RAM（2026-12-23 上午）:一个之后剩约 138.9KB——占约 17KB,其中 12KB 是任务栈。
 *  - mbedTLS 与任务栈都在 PSRAM（2026-12-23 定稿）:一个剩约 149.9KB、两个 145.1KB、三个 140.3KB、四个 135.8KB
 *    ——每个只占约 5KB,全是 HTTP 客户端的零碎 → 上限取 4,等于只受总槽位约束。PSRAM 那边每个在途的取网页
 *    另占 12KB 栈 + 8KB 正文缓冲,取完即回收（连取 21 次后 PSRAM 空闲回到原位,没漏）。
 *    取着 HTTPS 写了 300 次 NVS,全部成功、数据正确（2026-12-23 实测）。
 * 纯 HTTP 不建 TLS,每个约 3KB。
 * TLS 的内存是任务起来之后才申请的,调 fetch 的那一刻看空闲量拦不住,所以按个数限。 */
#ifdef CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC
#define NET_FETCH_HTTPS_MAX    4
#else
#define NET_FETCH_HTTPS_MAX    2
#endif
#define NET_FETCH_MAX_BODY     (8 * 1024)
#define NET_FETCH_TIMEOUT_MS   10000
/* 优先级与 js 任务相同（同 PROJECT_MEMORY #101 的道理:脚本发起的重活不挡别人）。
 * 它绝大部分时间阻塞在网络上,低优先级不影响取回速度。最初给了 4（比界面任务还高）;
 * 降到 1 后握手那几帧的 flush 最大值只从 45~48ms 变成 44~45ms——这点抖动主要不是它造成的
 * （原因没查实）,降优先级是按原则做,别指望它治卡顿（#108） */
/* 任务栈 12KB,2026-12-23 起放在 PSRAM（文件头有说明为什么不自己删自己）。实测 HTTPS 取完时最少还剩约 8.9KB
 * （最多用约 3.4KB）,明文 HTTP 最多用约 1.9KB;在 PSRAM 里,不必为了省内存再往下砍 */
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
    uint32_t stack_free;      /* 取网页任务栈的最少剩余（字节）,任务自己在收尾前采 */
    TaskHandle_t task;        /* 取网页任务。栈在 PSRAM 时它收尾后自己挂起,由 js 任务删并回收栈 */
    bool psram_stack;         /* 这个任务的栈是不是 xTaskCreateWithCaps 建的（决定谁来删） */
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
    f->stack_free = (uint32_t)uxTaskGetStackHighWaterMark(NULL);   /* 趁任务还在,量一下栈用到多深（返回字节数） */
    for (tries = 0; tries < 50 && !posted; tries++) {
        posted = app_js_post(APP_JS_JOB_FETCH, APP_JS_NO_SLOT, &f->idx, 1);
        if (!posted)
            vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (!posted)
        ESP_LOGE(TAG, "fetch #%d result dropped (job queue full for 1 s), slot leaked", f->idx);
    if (f->psram_stack && posted) {
        /* 栈在 PSRAM 的任务不能自删（静态分配的栈没人回收,会漏 12KB 栈和 TCB）。挂起自己,
         * js 任务处理结果时用 vTaskDeleteWithCaps() 来删。下面这行正常情况下不会返回 */
        vTaskSuspend(NULL);
    }
    /* 内部栈的原路自删;或结果被丢、不会有人来删——也只能自删,PSRAM 栈那 12KB 收不回来（上面已报错） */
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
    /* 栈在 PSRAM 的取网页任务在这里删:vTaskDeleteWithCaps() 先挂起它、确认它不在运行,再删任务并当场回收栈和 TCB。
     * 它这时要么已经自己挂起,要么正走到挂起那一步——两种情况这个函数都处理得了 */
    if (f->task != NULL) {
        vTaskDeleteWithCaps(f->task);
        f->task = NULL;
    }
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
    /* internal free 是取网页任务在正文读完、TLS 还连着那一刻采的;psram free 与 stack min free 是收尾后的数:
     * 栈已回收,连着几次取网页后 psram free 不往下走就说明没漏 */
    ESP_LOGI(TAG, "fetch #%d %s: status %d, %u B%s, internal free %u B, psram free %u B, stack min free %u B", idx,
             (f->err == ESP_OK) ? "ok" : esp_err_to_name(f->err), f->status, (unsigned)f->len,
             f->truncated ? " (truncated)" : "", (unsigned)f->internal_free,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)f->stack_free);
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
    f->task = NULL;
    f->psram_stack = false;
    f->stack_free = 0;
    f->used = true;
    /* 栈优先放 PSRAM;PSRAM 分不到就退回内部 RAM 栈（行为与搬栈之前一样） */
    if (xTaskCreateWithCaps(fetch_worker, "js_fetch", NET_FETCH_TASK_STACK, f, NET_FETCH_TASK_PRIO,
                            &f->task, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
        f->psram_stack = true;
    } else if (xTaskCreate(fetch_worker, "js_fetch", NET_FETCH_TASK_STACK, f, NET_FETCH_TASK_PRIO, NULL) != pdPASS) {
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
