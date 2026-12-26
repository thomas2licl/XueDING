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
 *                                   同时在途最多 8 个（所有脚本实例共用;2026-12-25 起,原 4 个）,第 9 个抛异常;
 *                                   其中 HTTPS 的上限见 NET_FETCH_HTTPS_MAX（现配置下也是 8）。
 *
 * 取网页在一个临时任务里做,不占 js 任务的时间。这个任务的栈 12KB 放在 PSRAM（2026-12-23 起;xTaskCreateWithCaps,
 * PSRAM 不够时退回内部 RAM 栈）。它不碰 flash 驱动（证书包是编进固件的常量,经缓存读;HTTP / TLS / lwIP 不写 flash）,
 * 所以符合"栈在 PSRAM 的任务不得调 flash 驱动"的纪律（bsp_task.h）;万一有谁调了,IDF 关 cache 前的断言会当场 abort 留日志。
 * 任务不能自己删自己（静态分配的栈 idle 任务不回收;IDF 的 vTaskDeleteWithCaps(NULL) 要另起临时任务收尸、失败还 abort）——
 * 它取完把自己挂起,由 js 任务处理结果时用 vTaskDeleteWithCaps() 删掉并当场回收栈和 TCB。
 * mbedTLS 的缓冲按本工程配置走 PSRAM（CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC,2026-12-23 起）,不占内部 RAM;
 * 这样一次取网页占的内部 RAM 只剩 HTTP 客户端的零碎,实测约 5KB（原先是约 47KB）。
 *
 * 多实例（2026-12-25）:请求槽位是所有脚本实例共用的,哪个实例发的请求,结果就投回哪个实例的作业队列、
 * 在它的 js 任务里调回调（net_fetch_t 的 inst）。槽位的每一次易主——占下（net_fetch）、还回去（fetch_done /
 * 取网页任务的孤儿路径）、停实例时标孤儿（app_js_net_detach）、数在途（app_js_net_inflight）——都在
 * 同一把自旋锁 s_fetch_mux 里做（2026-12-26:几个实例同时发请求会撞进同一个槽,见 net_fetch 里的一段;
 * 扫描那边不加锁会读到"刚被别人占下、旧主人还没清"的中间态,见 app_js_net_detach）。
 *
 * 域名解析要排队（2026-12-25）:lwIP 同时只容纳 4 个 DNS 请求（DNS_MAX_REQUESTS = DNS_TABLE_SIZE = 4,IDF 没有
 * 对应的 Kconfig）,8 个取网页任务同一刻各查各的,第 5 个起当场失败（实测:8 个里挂 3 个,esp-tls 报 getaddrinfo 失败）。
 * 所以取网页任务在连服务器之前先把域名串行解析一遍——第一个真查 DNS,后面的等它查完直接命中 lwIP 的缓存
 * （命中缓存不占请求名额）,再交给 HTTP 客户端照常连。 */

#include <string.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "lwip/netdb.h"

#include "quickjs.h"
#include "app_net.h"

#include "app_js_internal.h"

static const char *TAG = "app_js_net";

/* 同时在途的请求槽位:所有脚本实例共用。2026-12-25 从 4 提到 8（用户定,设计/自定义界面与脚本槽位设计.md §4.8）:
 * 天气 4 屏同一刻各发 2 个就是 8 个。配套把 CONFIG_LWIP_MAX_SOCKETS 从 10 提到 16（sdkconfig.defaults:
 * 这里 8 个 + 网页服务最多 5 个 = 13,留 3 个余量）。满了（第 9 个）照旧抛异常,由脚本自己处理。 */
#define NET_FETCH_SLOTS        8
/* 同时在途的 HTTPS 上限,随 mbedTLS 的内存放哪走（sdkconfig.defaults 的 CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC）。
 * 连上网、对完时的内部空闲约 140KB。2026-12-23 同一份脚本、几版固件实测（正文读完、TLS 还连着那一刻的内部空闲）:
 *  - mbedTLS 在内部 RAM、取网页任务栈也在内部 RAM（IDF 默认,2026-12-22 及之前的配置）:一个 HTTPS 之后剩约 108.7KB
 *    ——占约 47KB（任务栈与 HTTP 客户端约 15KB + mbedTLS 约 32KB）;两个同时剩约 64.3KB,再开第三个只剩十几KB → 上限 2。
 *  - mbedTLS 在 PSRAM、任务栈还在内部 RAM（2026-12-23 上午）:一个之后剩约 138.9KB——占约 17KB,其中 12KB 是任务栈。
 *  - mbedTLS 与任务栈都在 PSRAM（2026-12-23 定稿）:一个剩约 149.9KB、两个 145.1KB、三个 140.3KB、四个 135.8KB
 *    ——每个只占约 5KB,全是 HTTP 客户端的零碎。2026-12-25 名额提到 8 个:8 个同时在途估约 40KB 内部 RAM,够。
 *    PSRAM 那边每个在途的取网页另占 12KB 栈 + 8KB 正文缓冲,取完即回收（连取 21 次后 PSRAM 空闲回到原位,没漏）。
 *    取着 HTTPS 写了 300 次 NVS,全部成功、数据正确（2026-12-23 实测）。
 * 纯 HTTP 不建 TLS,每个约 3KB。
 * TLS 的内存是任务起来之后才申请的,调 fetch 的那一刻看空闲量拦不住,所以按个数限。 */
#ifdef CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC
#define NET_FETCH_HTTPS_MAX    8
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
#define NET_DNS_HOST_MAX       128   /* 主机名最长 127 字节（NET_URL_MAX 里已经放得下） */
#define NET_DNS_BAD_MS         10000 /* 域名解析失败后这么久以内,同名主机不再排队等超时、直接判失败 */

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
    app_js_inst_t *inst;       /* 发这个请求的实例:结果投回它的作业队列 */
    bool orphan;               /* 发起的实例停掉了:结果没人要,取网页任务自己收尾（见 fetch_worker 末尾） */
    app_js_cb_t *cb;
} net_fetch_t;

static net_fetch_t *s_fetch;

/* 找空槽和占槽的自旋锁:槽位表是所有脚本实例共用的,几个实例的 js 任务可能同时在两个核上跑 net.fetch
 * （2026-12-26 收工复核抓到的崩溃,见 net_fetch 里的一段） */
static portMUX_TYPE s_fetch_mux = portMUX_INITIALIZER_UNLOCKED;

/* 域名解析排队:同一时刻只有一个取网页任务在查 DNS（文件头有说明）。
 * 失败记录只在持有这把锁时读写 */
static SemaphoreHandle_t s_dns_mux;
static char s_dns_bad_host[NET_DNS_HOST_MAX];
static int64_t s_dns_bad_us;

/* 从 URL 里取主机名:跳过 scheme,到端口（:）或路径（/）为止 */
static bool url_host(const char *url, char *out, size_t cap)
{
    const char *p = strstr(url, "://");
    const char *host;
    size_t n;

    p = (p != NULL) ? p + 3 : url;
    host = p;
    while (*p != '\0' && *p != ':' && *p != '/')
        p++;
    n = (size_t)(p - host);
    if (n == 0 || n >= cap)
        return false;
    memcpy(out, host, n);
    out[n] = '\0';
    return true;
}

/* 解析一次域名,只为了把结果放进 lwIP 的缓存。地址类型照 HTTP 客户端那边要的（AF_UNSPEC:先 IPv4）,
 * 这样它随后自己查的时候直接命中缓存、不占 DNS 请求名额 */
static esp_err_t dns_warm(const char *url)
{
    char host[NET_DNS_HOST_MAX];
    const struct addrinfo hints = { .ai_family = AF_UNSPEC };
    struct addrinfo *res = NULL;
    int rc;
    int64_t now = esp_timer_get_time();

    if (!url_host(url, host, sizeof(host)))
        return ESP_ERR_INVALID_ARG;
    if (s_dns_bad_host[0] != '\0' && strcmp(host, s_dns_bad_host) == 0 &&
        now - s_dns_bad_us < (int64_t)NET_DNS_BAD_MS * 1000)
        return ESP_FAIL;   /* 刚刚才失败过:不再一个个排队等一轮超时 */
    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0 || res == NULL) {
        strlcpy(s_dns_bad_host, host, sizeof(s_dns_bad_host));
        s_dns_bad_us = now;
        return ESP_FAIL;
    }
    freeaddrinfo(res);
    s_dns_bad_host[0] = '\0';
    return ESP_OK;
}

static esp_err_t dns_warm_serial(const char *url)
{
    esp_err_t err;

    if (s_dns_mux == NULL)
        return dns_warm(url);   /* 锁没建出来（不该发生）:退回各查各的 */
    xSemaphoreTake(s_dns_mux, portMAX_DELAY);
    err = dns_warm(url);
    xSemaphoreGive(s_dns_mux);
    return err;
}

/* 这个实例还有几个取网页在途（停实例时等它们用）。
 * 扫描在 s_fetch_mux 里:别的实例的 net_fetch 刚占下一个旧主人正好是本实例的槽时（used 已置、inst 还没清）,
 * 不加锁会把它也数进去,停实例白等一轮 */
int app_js_net_inflight(const app_js_inst_t *in)
{
    int n = 0;

    if (s_fetch == NULL)
        return 0;
    taskENTER_CRITICAL(&s_fetch_mux);
    for (int i = 0; i < NET_FETCH_SLOTS; i++) {
        if (s_fetch[i].used && !s_fetch[i].orphan && s_fetch[i].inst == in)
            n++;
    }
    taskEXIT_CRITICAL(&s_fetch_mux);
    return n;
}

/* 等不及了:这个实例在途的取网页不再回传（回调句柄放掉——引擎随后就释放）,取网页任务回来自己收尾。
 * 扫描同样在 s_fetch_mux 里（2026-12-26 第二遍复核补的——占槽加锁那次改动把 used 挪到了临界区第一句,
 * 这里不加锁会读到"槽已被别的实例占下、inst 还留着本实例"的中间态,把人家刚发的请求当成自己的:句柄被放掉、
 * 槽被标成孤儿,那一次取网页就永远等不到回调）。
 * 临界区里只改槽位、把要放的句柄记下来;app_js_cb_release 和日志不能进临界区,出来再调 */
void app_js_net_detach(app_js_inst_t *in)
{
    app_js_cb_t *cbs[NET_FETCH_SLOTS];
    uint8_t idxs[NET_FETCH_SLOTS];
    int n = 0;

    if (s_fetch == NULL)
        return;
    taskENTER_CRITICAL(&s_fetch_mux);
    for (int i = 0; i < NET_FETCH_SLOTS; i++) {
        net_fetch_t *f = &s_fetch[i];
        if (!f->used || f->orphan || f->inst != in)
            continue;
        cbs[n] = f->cb;
        idxs[n] = (uint8_t)i;
        n++;
        f->cb = NULL;
        f->inst = NULL;
        f->orphan = true;
    }
    taskEXIT_CRITICAL(&s_fetch_mux);
    for (int k = 0; k < n; k++) {
        app_js_cb_release(cbs[k]);
        ESP_LOGW(TAG, "fetch #%d detached (instance stopping)", idxs[k]);
    }
}

/* 孤儿取网页任务的收尸:取网页任务把栈在 PSRAM 的自己挂起后,这个一次性定时器（esp_timer 任务,内部 RAM 栈）
 * 来删它并当场回收栈和 TCB。句柄直接放在这里,不经槽位（槽位已经被收回、可能被新请求占用） */
typedef struct {
    TaskHandle_t task;
    esp_timer_handle_t timer;
} fetch_reap_t;

static void fetch_reap_cb(void *arg)
{
    fetch_reap_t *r = arg;

    vTaskDeleteWithCaps(r->task);
    esp_timer_delete(r->timer);   /* 一次性定时器已停,从回调里删是允许的 */
    heap_caps_free(r);
}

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
    bool psram_stack;
    uint8_t idx;
    int tries;

    /* 先串行把域名解析一遍（文件头有说明）,再交给 HTTP 客户端照常连 */
    client = NULL;
    if (dns_warm_serial(f->url) != ESP_OK) {
        f->err = ESP_ERR_HTTP_CONNECT;   /* 和客户端自己连不上时报的是同一个错 */
        f->internal_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    } else if ((client = esp_http_client_init(&cfg)) == NULL) {
        f->err = ESP_FAIL;
    }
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
    }
    /* 结果必须投回发请求的那个实例的 js 任务,槽位、回调、正文缓冲是在那边收回去的。队列满了不能丢——
     * 丢了就没人来收这个槽,漏两次 HTTPS 就再也发不出去。等 js 任务消化一下再投,最多等 1 秒。
     * 从这里起,槽还回去以后不再读槽里的字段（别的请求可能已经占上）:先用得着的拷下来 */
    f->stack_free = (uint32_t)uxTaskGetStackHighWaterMark(NULL);   /* 趁任务还在,量一下栈用到多深（返回字节数） */
    psram_stack = f->psram_stack;
    idx = f->idx;
    if (!f->orphan) {
        for (tries = 0; tries < 50 && !posted; tries++) {
            posted = app_js_post(f->inst, APP_JS_JOB_FETCH, APP_JS_NO_SLOT, &f->idx, 1);
            if (!posted)
                vTaskDelay(pdMS_TO_TICKS(20));
        }
        if (posted && psram_stack) {
            /* 栈在 PSRAM 的任务不能自删（静态分配的栈没人回收,会漏 12KB 栈和 TCB）。挂起自己,
             * js 任务处理结果时用 vTaskDeleteWithCaps() 来删。下面这行正常情况下不会返回 */
            vTaskSuspend(NULL);
        }
        if (posted)
            vTaskDelete(NULL);   /* 内部栈的原路自删;槽位由 js 任务处理结果时收 */
        /* 投不回去:发起的实例已经停了（detach 把 inst 清了）,或者队列满了整整 1 秒。没人会来收这个槽——
         * 2026-12-26 以前走到这儿直接自删,槽位、正文 8KB、PSRAM 栈 12KB 全漏;现在按孤儿自己收。
         * 队列满那种情况回调句柄还挂在实例的表里（只能在 js 任务里放,这边放不了）,漏一个 */
        ESP_LOGE(TAG, "fetch #%d result dropped (%s)", idx,
                 (f->inst == NULL) ? "instance stopping" : "job queue full for 1 s");
    }
    /* 没人要这个结果了:槽位现在就收回,自己等收尸（句柄用自己的,不经槽位——槽位可能已被新请求占用） */
    heap_caps_free(f->body);
    f->body = NULL;
    taskENTER_CRITICAL(&s_fetch_mux);
    f->used = false;   /* 最后一步,和占槽同一把锁:别的实例扫到这个空槽时,上面的收尾都已写完 */
    taskEXIT_CRITICAL(&s_fetch_mux);
    if (psram_stack) {
        fetch_reap_t *r = heap_caps_calloc(1, sizeof(*r), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        const esp_timer_create_args_t args = { .callback = fetch_reap_cb, .arg = r, .name = "js_reap" };
        if (r != NULL && esp_timer_create(&args, &r->timer) == ESP_OK) {
            r->task = xTaskGetCurrentTaskHandle();
            esp_timer_start_once(r->timer, 100000);   /* 100ms 后来删自己 */
            vTaskSuspend(NULL);
        }
        heap_caps_free(r);
        ESP_LOGE(TAG, "fetch #%d orphan: reaper not created, stack leaked", idx);
    }
    vTaskDelete(NULL);
}

/* 发请求的那个实例的 js 任务里调:把结果交给脚本的回调 */
void app_js_net_fetch_done(app_js_inst_t *in, int idx)
{
    JSContext *ctx = (in != NULL) ? in->ctx : NULL;
    net_fetch_t *f;
    JSValue argv[2];
    char msg[48];

    if (s_fetch == NULL || idx < 0 || idx >= NET_FETCH_SLOTS || !s_fetch[idx].used)
        return;
    f = &s_fetch[idx];
    if (f->orphan) {
        /* 作业投出来了、但停实例等不及已经 detach 了它（取网页任务读到 orphan 之前就投的）:没人会来收——
         * 取网页任务投完就挂起等收尸,正文和槽位也都还占着。在这里按孤儿收（js 任务里调,和下面正常收尾同一边） */
        if (f->task != NULL) {
            vTaskDeleteWithCaps(f->task);
            f->task = NULL;
        }
        heap_caps_free(f->body);
        f->body = NULL;
        taskENTER_CRITICAL(&s_fetch_mux);
        f->used = false;
        taskEXIT_CRITICAL(&s_fetch_mux);
        ESP_LOGW(TAG, "fetch #%d orphan result reclaimed", idx);
        return;
    }
    if (ctx == NULL || f->inst != in)
        return;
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
    taskENTER_CRITICAL(&s_fetch_mux);
    f->used = false;   /* 最后一步,和占槽同一把锁:别的实例扫到这个空槽时,上面的收尾都已写完 */
    taskEXIT_CRITICAL(&s_fetch_mux);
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
    if (app_js_inst_of(ctx)->stopping)
        return JS_ThrowInternalError(ctx, "script is stopping");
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
    /* 找空槽和占下它必须是一步:槽位表是所有实例共用的,几个实例的 js 任务可能同时在两个核上跑 net.fetch。
     * 2026-12-26 收工复核抓到的崩溃就出在这儿——两路同时看中同一个空槽,后一路把 body / inst / task 整个覆盖:
     * 先完的那一路让 js 任务把 body 放掉,另一路还在 TLS 握手,第一次读正文就往空指针上拷
     * （StoreProhibited,esp_http_client_read 里的 memcpy）;更早见过一次来路不明的 HTTP 400,多半也是网址被覆盖了一半 */
    bool https_full = false;
    taskENTER_CRITICAL(&s_fetch_mux);
    for (i = 0; i < NET_FETCH_SLOTS; i++) {
        if (s_fetch[i].used) {
            if (s_fetch[i].is_tls)
                tls_busy++;
        } else if (free_slot < 0) {
            free_slot = i;
        }
    }
    if (is_tls && tls_busy >= NET_FETCH_HTTPS_MAX) {
        https_full = true;
    } else if (free_slot >= 0) {
        s_fetch[free_slot].used = true;         /* 先占下:别的实例再扫到它会跳过 */
        s_fetch[free_slot].is_tls = is_tls;     /* HTTPS 名额的计数要马上算上 */
        s_fetch[free_slot].inst = NULL;         /* 清掉上一个主人留下的 inst:那个实例停的时候（detach）才不会把这个刚易主的槽当成自己的在途请求 */
        s_fetch[free_slot].orphan = false;
    }
    taskEXIT_CRITICAL(&s_fetch_mux);
    if (https_full) {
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

    f->cb = app_js_cb_hold(ctx, argv[1]);
    f->body = heap_caps_malloc(NET_FETCH_MAX_BODY + 1, MALLOC_CAP_SPIRAM);
    if (f->cb == NULL || f->body == NULL) {
        app_js_cb_release(f->cb);
        f->cb = NULL;
        heap_caps_free(f->body);
        f->body = NULL;
        f->used = false;                        /* 占下的槽还回去 */
        return JS_ThrowInternalError(ctx, "fetch: no memory / callback slots full");
    }
    f->inst = app_js_inst_of(ctx);
    f->len = 0;
    f->status = 0;
    f->err = ESP_ERR_INVALID_STATE;
    f->truncated = false;
    f->idx = (uint8_t)free_slot;
    f->task = NULL;
    f->psram_stack = false;
    f->stack_free = 0;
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

    if (s_fetch == NULL) {
        s_fetch = heap_caps_calloc(NET_FETCH_SLOTS, sizeof(*s_fetch), MALLOC_CAP_SPIRAM);
        s_dns_mux = xSemaphoreCreateMutex();
    }
    if (s_fetch == NULL || s_dns_mux == NULL)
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
