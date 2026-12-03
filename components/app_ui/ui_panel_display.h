#ifndef UI_PANEL_DISPLAY_H
#define UI_PANEL_DISPLAY_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 显示面板（设置页"显示"分类的右面板内容,U12a.4）——两档亮度滑条 + 夜间模式开关 + 时段小时滚轮,
 * 全在 470×149 内,无二级页（用户 2026-12-03 定）。数据/逻辑归 app_power（U12a.2）。
 * 面板接口约定见 ui_page_settings.c 的 settings_cat_t:create(parent,name)/refresh() */
lv_obj_t *ui_display_panel_create(lv_obj_t *parent, const char *name);
void ui_display_panel_refresh(void);    /* 进面板/切回时同步控件值 */

#ifdef __cplusplus
}
#endif

#endif /* UI_PANEL_DISPLAY_H */
