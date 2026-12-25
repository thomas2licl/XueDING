#ifndef APP_UI_H
#define APP_UI_H

#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* app_ui — LVGL 界面总装（架构 §10）：主页 v2（三槽卡片）装配 + 一级页表（按页面 id,页数可变）+ 夜间覆盖层/
 * 小夜灯白层/响铃横幅（均挂 top layer）+ 事件订阅。调用方须已持 LVGL 锁（bsp_lcd_lock）。 */
esp_err_t app_ui_init(void);

/* ---- 脚本页的地盘（2026-12-23;2026-12-25 起每个脚本页一个,按页面 id 取）----
 * 天气页（页面 id UI_PAGE_ID_WEATHER + k）和自定义页（UI_PAGE_ID_CUSTOM + k）整页都交给 JS 脚本:
 * app_js 运行时给实例登记原生接口时把它的根容器挂进来,之后这一页显示什么全由脚本决定
 * （设计/JS运行时与脚本接口.md §4 ui）。2026-12-23 第三版（用户看实物后定）:页标题"天气"去掉——没有标题的
 * 一级页,横滑即回、页点照旧;地盘从"标题下面 640×138"放大到整页 640×172。
 * 须持 LVGL 锁调用;不是脚本页的 id、或界面还没建好（app_ui_init 之前）返回 NULL。 */
#define APP_UI_JS_HOST_W   640
#define APP_UI_JS_HOST_H   172
lv_obj_t *app_ui_js_host(int page_id);

/* 自定义界面的哪几个槽位有页面（2026-12-25,页数可变）:mask 第 X 位 = 槽位 X 的页面排进导航,按槽位号排在
 * 天气页后面、沙漏页前面。app_js 开机起完实例、运行中起 / 停一个槽位时调;这里重排页面和页点,
 * 拿得到 LVGL 锁就当场排,拿不到就置脏标志、1 秒内由定时器排 */
void app_ui_set_custom_pages(uint8_t mask);

/* ---- 截图接口的配合（2026-12-25,设计/自定义界面与脚本槽位设计.md §4.5）----
 * 板上网页服务的 GET /api/screenshot 按这个顺序调,每一步都要持 LVGL 锁:
 *   1. app_ui_shot_begin(page_id):无动画切到 page_id 这一页（-1 = 当前页;二级页盖着时也只拍当前屏）,
 *      再临时藏起夜间层、小夜灯白层和页点（切页会点亮页点,所以切完再藏）;
 *   2. 放锁等约 150ms,让脚本的界面队列应用完;
 *   3. app_ui_shot_capture(out, cap):整帧重画一遍,把显示缓冲拷进 out,返回字节数（0 = 没拷到;
 *      640×172 RGB565 = 220160 字节,cap 要够）;
 *   4. app_ui_shot_end():切回原来那一页、层和页点恢复原样、整帧重画。
 * 板子上看得到:那一页闪一下（约 0.2 秒）回到原页;夜间模式下会亮一下。开发工具,接受。 */
#define APP_UI_SHOT_W        640
#define APP_UI_SHOT_H        172
#define APP_UI_SHOT_BYTES    (APP_UI_SHOT_W * APP_UI_SHOT_H * 2)
void app_ui_shot_begin(int page_id);
size_t app_ui_shot_capture(void *out, size_t cap);
void app_ui_shot_end(void);

/* 脚本页在前台时,上下滑经 LL_EV_SWIPE 交给脚本（2026-12-24 第二步）;载荷里带的是当前页的页面 id,
 * app_js 只投给画在这一页上的脚本实例。页表下标不对外——别的模块认 id（app_ui_nav.h 的 UI_PAGE_ID_*） */

#ifdef __cplusplus
}
#endif

#endif /* APP_UI_H */
