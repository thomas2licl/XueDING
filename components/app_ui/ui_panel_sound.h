#ifndef UI_PANEL_SOUND_H
#define UI_PANEL_SOUND_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 设置页「声音」分类面板（2026-12-14 由原一级声音页迁入并取代原「语音」占位）:
 *   系统音量滑条 + 闹钟音量滑条 + 语音灵敏（低/中/高 三档按钮） */
lv_obj_t *ui_sound_panel_create(lv_obj_t *parent, const char *name);
void ui_sound_panel_refresh(void);

#ifdef __cplusplus
}
#endif

#endif /* UI_PANEL_SOUND_H */
