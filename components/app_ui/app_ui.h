#ifndef APP_UI_H
#define APP_UI_H

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* app_ui — LVGL 界面总装（架构 §10）：主页 v2（三槽卡片）装配 + 一级页表（6 页）+ 夜间覆盖层/
 * 小夜灯白层/响铃横幅（均挂 top layer）+ 事件订阅。调用方须已持 LVGL 锁（bsp_lcd_lock）。 */
esp_err_t app_ui_init(void);

#ifdef __cplusplus
}
#endif

#endif /* APP_UI_H */
