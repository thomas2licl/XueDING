#ifndef UI_PAGE_HOURGLASS_H
#define UI_PAGE_HOURGLASS_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 沙漏页（一级页 3/8,U5）——设置态档位/运行态漏沙联动;翻转启动（本页待机时） */
lv_obj_t *ui_hourglass_create(void);
void ui_hourglass_on_show(void);
void ui_hourglass_on_hide(void);

/* 本页在 nav 页表中的下标（2026-12-03 闹钟迁入设置后为第 3 页,下标 2;app_ui.c k_pages 同步）
 * 用途:翻转启动只在沙漏页前台时生效;DONE 态翻转要 goto 本页 */
#define UI_PAGE_IDX_HOURGLASS   2

#ifdef __cplusplus
}
#endif

#endif /* UI_PAGE_HOURGLASS_H */
