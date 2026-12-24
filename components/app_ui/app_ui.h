#ifndef APP_UI_H
#define APP_UI_H

#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* app_ui — LVGL 界面总装（架构 §10）：主页 v2（三槽卡片）装配 + 一级页表（6 页）+ 夜间覆盖层/
 * 小夜灯白层/响铃横幅（均挂 top layer）+ 事件订阅。调用方须已持 LVGL 锁（bsp_lcd_lock）。 */
esp_err_t app_ui_init(void);

/* ---- 脚本页的地盘（2026-12-23）----
 * 天气页整页都交给 JS 脚本:app_js 运行时开机时把它的根容器挂进来,之后这一页显示什么全由脚本决定
 * （设计/JS运行时与脚本接口.md §4 ui）。同日第三版（用户看实物后定）:页标题"天气"去掉——没有标题的
 * 一级页,横滑即回、页点照旧;地盘从"标题下面 640×138"放大到整页 640×172。
 * 须持 LVGL 锁调用;界面还没建好（app_ui_init 之前）返回 NULL。 */
#define APP_UI_JS_HOST_W   640
#define APP_UI_JS_HOST_H   172
lv_obj_t *app_ui_js_host(void);

/* 本页在 nav 页表中的下标（第 2 页,下标 1;app_ui.c k_pages 同步）。天气页在前台时,上下滑经
 * LL_EV_SWIPE 交给脚本（2026-12-24 第二步）——"第几屏天气"按当前页下标减它来算 */
#define UI_PAGE_IDX_WEATHER    1

#ifdef __cplusplus
}
#endif

#endif /* APP_UI_H */
