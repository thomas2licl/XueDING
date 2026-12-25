/* app_web — 板上网页服务"设备管理页"（2026-12-24 起;设计与任务分解见 设计/设备管理页设计.md §4）
 *
 * 起服务、登记路由。开机即起、常开:不跟着网络状态启停——网络状态事件跑在 sys_evt 任务里
 * （栈只剩约 600 字节）,而 httpd_start() 要建任务、开 socket,不能在那里做。 */

#include <stdio.h>

#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"

#include "app_web.h"
#include "app_web_api.h"
#include "app_web_page.h"

/* 开发自测（默认关）:起服务 15 秒后（开机约 21 秒）自己访问一次本机的页面,把状态码和字节数打到日志。
 * 开发电脑和板子不在同一个网段、没法用电脑浏览器核对时,打开它看日志。用完改回 0。 */
#define WEB_SELFTEST 0

static const char *TAG = "app_web";

static httpd_handle_t s_hd = NULL;

#if WEB_SELFTEST
#include "esp_http_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_net.h"

static void web_selftest_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(15000));   /* 等拿到 IP、对完时 */

    app_net_info_t info;
    app_net_get_info(&info);
    if (info.ip[0] == '\0') {
        ESP_LOGW(TAG, "selftest: no ip, skipped");
        vTaskDelete(NULL);
    }

    char url[64];
    snprintf(url, sizeof(url), "http://%s/", info.ip);
    const esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 5000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        ESP_LOGE(TAG, "selftest: client init failed");
        vTaskDelete(NULL);
    }
    esp_err_t err = esp_http_client_open(client, 0);
    if (err == ESP_OK) {
        const int status = esp_http_client_fetch_headers(client);
        char buf[256];
        int total = 0, n;
        while ((n = esp_http_client_read(client, buf, sizeof(buf))) > 0) total += n;
        ESP_LOGI(TAG, "selftest: GET / -> %d, %d B", status, total);
    } else {
        ESP_LOGE(TAG, "selftest: GET / failed: %s", esp_err_to_name(err));
    }
    esp_http_client_cleanup(client);
    const int heap = (int)esp_get_free_internal_heap_size();
    ESP_LOGI(TAG, "selftest: done, internal free %d B", heap);
    vTaskDelete(NULL);
}
#endif

esp_err_t app_web_init(void)
{
    if (s_hd != NULL) return ESP_OK;

    /* 在 IDF 默认值上改（默认:优先级 5、栈 4096 在内部 RAM、7 个会话、不淘汰旧连接） */
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.task_priority    = 1;                  /* 默认 5 会饿死慢任务（PROJECT_MEMORY #101）,与 js 任务同级 */
    cfg.task_caps        = MALLOC_CAP_SPIRAM;  /* 任务栈进 PSRAM,不占内部 RAM */
    cfg.stack_size       = 8192;
    cfg.server_port      = 80;
    cfg.max_open_sockets = 2;                  /* httpd_start() 要求 max_open_sockets + 3 ≤ LWIP_MAX_SOCKETS */
    cfg.lru_purge_enable = true;               /* 会话满了淘汰最久没用的连接,不然不再接受新连接 */
    cfg.backlog_conn     = 2;
    cfg.max_uri_handlers = 10;
    cfg.uri_match_fn = httpd_uri_match_wildcard;   /* 通配匹配:"/api/custom/" 后面按槽位号分派,一条路由（2026-12-25） */

    /* 路由:页面 + 各接口（接口都要先过密码,见 app_web_api.c） */
    const httpd_uri_t uris[] = {
        { .uri = "/",            .method = HTTP_GET,  .handler = app_web_page_get,    .user_ctx = NULL },
        { .uri = "/api/state",   .method = HTTP_GET,  .handler = app_web_api_state,   .user_ctx = NULL },
        { .uri = "/api/display", .method = HTTP_POST, .handler = app_web_api_display, .user_ctx = NULL },
        { .uri = "/api/sound",   .method = HTTP_POST, .handler = app_web_api_sound,   .user_ctx = NULL },
        { .uri = "/api/alarms",  .method = HTTP_POST, .handler = app_web_api_alarms,  .user_ctx = NULL },
        { .uri = "/api/locs",    .method = HTTP_POST, .handler = app_web_api_locs,    .user_ctx = NULL },
        { .uri = "/api/custom/*", .method = HTTP_ANY, .handler = app_web_api_custom,  .user_ctx = NULL },
        { .uri = "/api/screenshot", .method = HTTP_GET, .handler = app_web_api_screenshot, .user_ctx = NULL },
    };

    const int heap_before = (int)esp_get_free_internal_heap_size();
    esp_err_t err = httpd_start(&s_hd, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s (LWIP_MAX_SOCKETS=%d, needs max_open_sockets + 3)",
                 esp_err_to_name(err), CONFIG_LWIP_MAX_SOCKETS);
        s_hd = NULL;
        return err;
    }
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        if (httpd_register_uri_handler(s_hd, &uris[i]) != ESP_OK) {
            ESP_LOGE(TAG, "register %s failed", uris[i].uri);
        }
    }
    const int heap_after = (int)esp_get_free_internal_heap_size();
    ESP_LOGI(TAG, "httpd ready: port %u, %u route(s); internal free %d -> %d B",
             (unsigned)cfg.server_port, (unsigned)(sizeof(uris) / sizeof(uris[0])),
             heap_before, heap_after);

#if WEB_SELFTEST
    xTaskCreate(web_selftest_task, "webtest", 4096, NULL, 1, NULL);
#endif
    return ESP_OK;
}
