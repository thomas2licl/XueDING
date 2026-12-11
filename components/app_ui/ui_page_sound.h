#ifndef UI_PAGE_SOUND_H
#define UI_PAGE_SOUND_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 声音页（一级页 4/7,S3 第一版）——系统音量/闹钟音量两根滑条 */
lv_obj_t *ui_sound_create(void);
void ui_sound_on_show(void);

#ifdef __cplusplus
}
#endif

#endif /* UI_PAGE_SOUND_H */
