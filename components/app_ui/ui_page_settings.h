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

/* 本页在 nav 页表中的下标（第 6 页,下标 5;app_ui.c k_pages 同步） */
#define UI_PAGE_IDX_SETTINGS   5

/* 设置页的分类下标（app_ui.c 里 k_cats 的顺序:显示 / 时间 / 闹钟 / 网络 / 声音）:别的模块改了哪一块就报哪个 */
#define UI_SETTINGS_CAT_DISPLAY   0
#define UI_SETTINGS_CAT_ALARM     2
#define UI_SETTINGS_CAT_SOUND     4

/* 板上的设置在别处被改了（2026-12-24:板上网页服务"设备管理页"）:设置页正在前台、正好停在 cat 这一块、
 * 没有二级页盖着时,把面板的控件值刷成新值（滑条 / 开关 / 档位跟着动）。只刷对得上的那一块——停在
 * "网络"里挑热点时,网页上改闹钟不去动它。调用方须持 LVGL 锁;不在前台时什么也不做——面板的 refresh()
 * 不判空,而 pop 回来时 on_show 会刷 */
void ui_settings_external_change(int cat);

#ifdef __cplusplus
}
#endif

#endif /* UI_PAGE_SETTINGS_H */
