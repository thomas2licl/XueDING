/* app_web_page — 内嵌页面的发送。源文件 web/index.html,CMake 里 EMBED_TXTFILES;
 * IDF 5.5 只拿文件名生成符号,不含目录（同 app_js 的内嵌脚本）。 */

#include "esp_http_server.h"

#include "app_web_page.h"

extern const char s_html_start[] asm("_binary_index_html_start");
extern const char s_html_end[]   asm("_binary_index_html_end");

esp_err_t app_web_page_get(httpd_req_t *req)
{
    /* EMBED_TXTFILES 会在末尾补一个 NUL,别发给浏览器 */
    size_t len = (size_t)(s_html_end - s_html_start);
    if (len > 0 && s_html_start[len - 1] == '\0') len--;

    /* 固件升级会换页面:不让浏览器缓存（局域网内十几 KB 一次就传完） */
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, s_html_start, len);
}
