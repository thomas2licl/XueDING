/* ui_page_sound — 声音页（S3 第一版,一级页 4/7,2026-12-10 用户定:先只放两根音量滑条）
 *
 * 布局（640×172,24px 字体,滑条视觉与设置页显示面板同一套）:
 *   声音
 *   系统音量  [滑条 416×10]                        60   ← 拖动每 200ms 出一声"嘀"试听,松手落 NVS
 *   闹钟音量  [滑条 416×10]                        80   ← 同上;闹钟响着时拖,下一声"嘀"就用新音量
 * 两档音量各自保存、互不影响:倒计时结束走系统音量,闹钟响铃走闹钟音量;试听用所拖那一档的音量（app_audio）。
 * 拖动中每一步先把音量写进内存（app_audio_set_vol_live,不落盘）——试听和正在响的闹钟立刻按新值走;
 * 松手才落盘,而且只点没拖（值没变）不写 flash。
 * 滑条调 ui_gesture_owner_mark():拖动不触发翻页（契约见 app_ui_nav.h）。
 * 正式的声音页（白噪音 + 动画）按设计稿另做,届时整体替换本页。 */

#include <stdint.h>

#include "esp_log.h"
#include "lvgl.h"

#include "app_audio.h"
#include "app_ui_nav.h"
#include "ui_page_sound.h"
#include "ui_style.h"

static const char *TAG = "ui_sound";

/* 行几何。字体统一 UI_FONT_TITLE 24px（行高 29）;左缘与设置页标题同为 x=18 */
#define FONT_ROW     UI_FONT_TITLE
#define FONT_H       24
#define LINE_H       29
#define TITLE_X      18
#define TITLE_Y      6
#define LAB_X        18
#define LAB_W        (4 * FONT_H)              /* "系统音量" 4 字 */
#define SL_X         (LAB_X + LAB_W + 24)      /* 138 */
#define SL_W         416                       /* 右端 554,数值在其右 */
#define SL_H         10
#define HIT_PAD      12                        /* 轨道细:触摸命中区上下各外扩 12px（两行间隔 68,不重叠） */
#define ROW1_Y       65                        /* 系统音量滑条 65..75:行中线 70 */
#define ROW2_Y       133                       /* 闹钟音量滑条 133..143:行中线 138 */
#define VAL_X        570
#define VAL_W        52                        /* "100" 3 位右对齐:数值变了不抖 */
#define PREVIEW_MIN_MS   200                   /* 拖动试听节流 */

static lv_obj_t *s_sl[2];                      /* 下标 = ll_audio_slot_t */
static lv_obj_t *s_val[2];
static uint32_t s_preview_ms[2] = { 0, 0 };
static uint8_t s_saved[2] = { 0, 0 };           /* 已提交保存的值（交给 storage_task 即算）:松手时和它比,只点没拖不写 flash */
static bool s_syncing = false;                 /* on_show 写控件值时屏蔽事件回调 */

/* 拖动试听 / 松手落盘 */
static void slider_cb(lv_event_t *e)
{
    if (s_syncing) return;
    const ll_audio_slot_t slot = (ll_audio_slot_t)(intptr_t)lv_event_get_user_data(e);
    const uint8_t v = (uint8_t)lv_slider_get_value(lv_event_get_target(e));
    lv_label_set_text_fmt(s_val[slot], "%u", (unsigned)v);
    switch (lv_event_get_code(e)) {
    case LV_EVENT_VALUE_CHANGED:
        app_audio_set_vol_live(slot, v);        /* 先让试听/正在响的闹钟按新音量走（不落盘） */
        /* 触摸 10ms 读一点,拖动时 VALUE_CHANGED 连发:节流 200ms 才排一声试听 */
        if (lv_tick_elaps(s_preview_ms[slot]) >= PREVIEW_MIN_MS) {
            s_preview_ms[slot] = lv_tick_get();
            app_audio_preview(slot);
        }
        break;
    case LV_EVENT_RELEASED:
        if (v != s_saved[slot]) {               /* 只点没拖（值没变）不写 flash */
            if (app_audio_set_vol(slot, v) == ESP_OK) s_saved[slot] = v;   /* 没交出去就不记,下次松手会再存 */
            ESP_LOGI(TAG, "%s volume -> %u", slot == LL_AUDIO_ALARM ? "alarm" : "sys", (unsigned)v);
        }
        break;
    default:
        break;
    }
}

static lv_obj_t *make_row(lv_obj_t *parent, const char *text, int32_t y, ll_audio_slot_t slot)
{
    const int32_t lab_y = y + SL_H / 2 - LINE_H / 2;   /* 行标签/数值相对滑条中线垂直居中 */

    lv_obj_t *lab = lv_label_create(parent);
    lv_obj_set_style_text_font(lab, FONT_ROW, 0);
    lv_obj_set_style_text_color(lab, lv_color_hex(UI_COL_FG), 0);
    lv_label_set_text(lab, text);
    lv_obj_set_pos(lab, LAB_X, lab_y);

    lv_obj_t *sl = lv_slider_create(parent);
    lv_obj_set_size(sl, SL_W, SL_H);
    lv_obj_set_pos(sl, SL_X, y);
    lv_obj_set_ext_click_area(sl, HIT_PAD);
    lv_slider_set_range(sl, 0, APP_AUDIO_VOL_MAX);
    lv_slider_set_value(sl, app_audio_get_vol(slot), LV_ANIM_OFF);
    lv_obj_set_style_bg_color(sl, lv_color_hex(UI_COL_WEAK), LV_PART_MAIN);       /* 轨道 */
    lv_obj_set_style_bg_color(sl, lv_color_hex(UI_COL_BRAND), LV_PART_INDICATOR); /* 已调部分 */
    lv_obj_set_style_bg_color(sl, lv_color_hex(UI_COL_FG), LV_PART_KNOB);
    lv_obj_add_event_cb(sl, slider_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)slot);
    lv_obj_add_event_cb(sl, slider_cb, LV_EVENT_RELEASED, (void *)(intptr_t)slot);
    ui_gesture_owner_mark(sl);                   /* 拖动归滑条:手势不翻页 + 按住锁定 */

    lv_obj_t *val = lv_label_create(parent);
    lv_obj_set_style_text_font(val, FONT_ROW, 0);
    lv_obj_set_style_text_color(val, lv_color_hex(UI_COL_DIM), 0);
    lv_obj_set_style_text_align(val, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_size(val, VAL_W, LINE_H);
    lv_obj_set_pos(val, VAL_X, lab_y);
    lv_label_set_text_fmt(val, "%u", (unsigned)app_audio_get_vol(slot));

    s_sl[slot] = sl;
    s_val[slot] = val;
    s_saved[slot] = app_audio_get_vol(slot);
    return sl;
}

lv_obj_t *ui_sound_create(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(UI_COL_BG), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(scr);
    lv_obj_set_style_text_font(title, FONT_ROW, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(UI_COL_FG), 0);
    lv_label_set_text(title, "声音");
    lv_obj_set_pos(title, TITLE_X, TITLE_Y);

    make_row(scr, "系统音量", ROW1_Y, LL_AUDIO_SYS);
    make_row(scr, "闹钟音量", ROW2_Y, LL_AUDIO_ALARM);
    return scr;
}

void ui_sound_on_show(void)
{
    s_syncing = true;
    for (int i = 0; i < 2; i++) {
        const uint8_t v = app_audio_get_vol((ll_audio_slot_t)i);
        lv_slider_set_value(s_sl[i], v, LV_ANIM_OFF);
        lv_label_set_text_fmt(s_val[i], "%u", (unsigned)v);
        s_saved[i] = v;
    }
    s_syncing = false;
}
