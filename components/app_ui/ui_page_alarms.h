#ifndef UI_PAGE_ALARMS_H
#define UI_PAGE_ALARMS_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 闹钟面板（设置页"闹钟"分类的右面板内容;U4 原一级页于 2026-12-03 U7.2 迁入）
 * ——列表+开关+删除+新建入口;新建闹钟仍为二级页（页面内自持,经 nav push/pop）。
 * 面板接口约定见 ui_page_settings.c 的 settings_cat_t:create(parent,name)/refresh() */
lv_obj_t *ui_alarms_panel_create(lv_obj_t *parent, const char *name);
void ui_alarms_panel_refresh(void);   /* 进面板/切回/pop 回设置页时重读列表 */

#ifdef __cplusplus
}
#endif

#endif /* UI_PAGE_ALARMS_H */
