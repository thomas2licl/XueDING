#ifndef UI_PAGE_SETTINGS_H
#define UI_PAGE_SETTINGS_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 设置页（一级页,U7;设计稿 09_settings.png + 2026-12-03 用户定稿）——
 * 左分类列表 + 右内容面板,分类切换在页内完成（非 push）;全屏编辑类（新建闹钟）
 * 由面板自行 push 二级页,pop 回本页时 on_show 刷当前面板。 */
lv_obj_t *ui_settings_create(void);
void ui_settings_on_show(void);      /* 进页/pop 回来:刷新当前面板 */

#ifdef __cplusplus
}
#endif

#endif /* UI_PAGE_SETTINGS_H */
