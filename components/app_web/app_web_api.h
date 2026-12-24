/* app_web_api — 板上网页服务"设备管理页"的接口（页面在浏览器里调）。组件内部接口,只有 app_web.c 登记。
 * 设计见 设计/设备管理页设计.md §4.2 / §4.3。
 * 鉴权:每个接口先过 web_authorized()——请求头 Authorization: Bearer <管理密码>,不对回 401。
 * 线程:处理函数全跑在 httpd 任务里（栈在 PSRAM）——不直接碰 flash / NVS / 文件系统 / LVGL,
 *      存储一律经 app_storage,界面变化走事件或锁内入口。
 * 各组件的设置接口（app_power / app_audio / app_voice / app_alarm）都是"自己落盘经 app_storage、
 * 不碰 flash 驱动",所以在 httpd 任务里调是安全的;要碰 LVGL 对象的只有面板刷新,拿 LVGL 锁调
 * ui_settings_external_change()。 */

#pragma once

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

/* GET /api/state:全量状态（版本 / 开机时长 / 网络 / 内存 / 地点 / 闹钟 / 显示 / 声音 / 脚本 / 天气缓存） */
esp_err_t app_web_api_state(httpd_req_t *req);

/* POST /api/display:显示与夜间,整份 {b_day, b_night, n_on, n_start, n_end}。
 * 板上马上生效（当前模式那一档的背光立即变）并落盘;设置页在前台时面板跟着刷 */
esp_err_t app_web_api_display(httpd_req_t *req);

/* POST /api/sound:声音,整份 {sys, al, voice};落盘,下一声起用新值;设置页在前台时面板跟着刷 */
esp_err_t app_web_api_sound(httpd_req_t *req);

/* POST /api/alarms:闹钟整份覆盖,数组 ≤8 条 {on, h, m, rep};一次落盘一次通知,
 * 主页"下一条闹钟"和设置里的闹钟列表自己跟着刷;设置页在前台时面板跟着刷 */
esp_err_t app_web_api_alarms(httpd_req_t *req);

/* POST /api/locs:地点库整份覆盖,数组 ≤5 条 {n, la, lo, s},显示的 ≤4 条。写进脚本的键值存储
 * （NVS js/locs）并发 LL_EV_STORE_CHANGED,天气脚本收到后换到第一个显示的地点 */
esp_err_t app_web_api_locs(httpd_req_t *req);

/* POST /api/script:上传脚本,正文就是 main.js（≤ APP_JS_SCRIPT_MAX_BYTES）,分块写到板上;
 * POST /api/script/reset:删掉板上的脚本,回到固件内嵌的那份。两个都是"应答完一秒后板子重启"生效 */
esp_err_t app_web_api_script(httpd_req_t *req);
esp_err_t app_web_api_script_reset(httpd_req_t *req);

#ifdef __cplusplus
}
#endif
