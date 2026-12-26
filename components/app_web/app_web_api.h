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

/* GET /api/state:全量状态（版本 / 开机时长 / 网络 / 内存 / 页面顺序 / 地点 / 闹钟 / 显示 / 声音 / 自定义槽位 / 天气缓存） */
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
 * （NVS js/locs）并发 LL_EV_STORE_CHANGED;天气各屏收到后各自按 ui.slot 重新认领地点,
 * app_ui 收到事件后重排页面数和主页天气卡的张数（各自由定时器做,最多晚 1 秒） */
esp_err_t app_web_api_locs(httpd_req_t *req);

/* （原 POST /api/script、/api/script/reset —— 整份脚本压过内嵌 weather.js 的那条上传路,2026-12-25 按槽位上传后取消） */

/* 自定义界面槽位 /api/custom/<X>（一条通配路由,按方法和最后一段分派;设计/自定义界面与脚本槽位设计.md §4.4）:
 *   POST   /api/custom/<X>       上传,正文就是脚本（≤ APP_JS_SCRIPT_MAX_BYTES）:先写 custom<X>.js.tmp,收完改名
 *   GET    /api/custom/<X>       读回板上这一槽的脚本（text/plain）;空槽位 404
 *   DELETE /api/custom/<X>       删掉这一槽的脚本（本来就没有也算成功）
 *   POST   /api/custom/<X>/on    正文 {"on":true|false}:拨"显示运行"开关
 * 槽位号不对 404;太大 413;开关正文不对 400;写失败 / 起不来 500。当场生效,不用重启（停一个在跑的要等它
 * 的在途取网页收干净,最多 25 秒） */
esp_err_t app_web_api_custom(httpd_req_t *req);

/* GET /api/screenshot?page=<页面 id>（2026-12-25;设计/自定义界面与脚本槽位设计.md §4.5）:整屏截图,正文 = 显示缓冲
 * 原样（RGB565 小端,按 stride 一行行排）,头里带 X-Width / X-Height / X-Stride / X-Format。不带 page = 当前页;
 * 页面 id 没排进导航 404。板子上那一页会闪一下（约 0.2 秒）回到原页;图里没有页点,夜间模式下拍的也是页面 */
esp_err_t app_web_api_screenshot(httpd_req_t *req);

#ifdef __cplusplus
}
#endif
