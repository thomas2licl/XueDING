#ifndef UI_PAGE_HOURGLASS_H
#define UI_PAGE_HOURGLASS_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 沙漏页（一级页,U5）——设置态档位/运行态漏沙联动;翻转启动（本页待机时）。
 * 页面 id = UI_PAGE_ID_HOURGLASS（app_ui_nav.h）;2026-12-25 起页数可变,本页认 id 不认下标 */
lv_obj_t *ui_hourglass_create(void);
void ui_hourglass_on_show(void);
void ui_hourglass_on_hide(void);

#ifdef __cplusplus
}
#endif

#endif /* UI_PAGE_HOURGLASS_H */
