/* app_web_page — 把内嵌的页面发出去（GET /）。组件内部接口,只有 app_web.c 用。 */

#pragma once

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

/* GET / :设备管理页的页面（源文件 web/index.html,编进固件） */
esp_err_t app_web_page_get(httpd_req_t *req);

#ifdef __cplusplus
}
#endif
