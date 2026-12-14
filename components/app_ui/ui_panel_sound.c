/* ui_panel_sound — 设置页「声音」分类面板（2026-12-14 由原一级声音页迁入并取代「语音」占位）
 *
 * 布局（设置页右面板 470×149,与「显示」面板同套视觉与列对齐:24px 字体、4 字标签列、右滑条无数值）:
 *   系统音量   [滑条 322×10]           ← 拖动每 200ms 出一声"嘀"试听、即时改音量,松手异步落 NVS
 *   闹钟音量   [滑条 322×10]           ← 同上;闹钟响着时拖,下一声"嘀"就用新音量
 *   语音灵敏   [ 低 ]  [ 中 ]  [ 高 ]   ← 3 档按钮（默认中）,点选即异步落 NVS（ll/voice）,给 S4 语音用
 * 滑条调 ui_gesture_owner_mark():拖动不触发翻页（契约见 app_ui_nav.h）。
 * 只点没拖 / 点当前已选档位（值没变）不写 flash。 */

#include <stdint.h>

#include "esp_log.h"
#include "lvgl.h"

#include "app_audio.h"
#include "app_voice.h"
#include "app_ui_nav.h"
#include "ui_panel_sound.h"
#include "ui_style.h"

static const char *TAG = "ui_sound";

/* 行几何（面板内坐标 470×149）。字体统一 UI_FONT_TITLE 24px（行高 29,字宽 24）,
 * 左标签列与右控件起止 x 与 ui_panel_display 完全对齐（LAB_X=10, SL_X=118, 右端 440） */
#define FONT_ROW        UI_FONT_TITLE
#define FONT_H          24
#define LINE_H          29
#define LAB_X           10
#define LAB_W           (4 * FONT_H)        /* 4 字标签:系统音量/闹钟音量/语音灵敏 */
#define SL_X            118                 /* LAB_X + LAB_W + 12 */
#define SL_W            322                 /* 右端 440 */
#define SL_H            10
#define SL_HIT_PAD      10                  /* 轨道细:触摸命中区上下各外扩 10px（两行命中区间留 14px 空档） */
#define SL1_Y           22                  /* 系统音量滑条 22..32:命中区 12..42 */
#define SL2_Y           66                  /* 闹钟音量滑条 66..76:命中区 56..86 */
#define BTN_Y           104                 /* 语音灵敏按钮 104..138:距上行命中区 18px,距底 11px */
#define BTN_H           34
#define BTN_GAP         8
#define BTN_W           ((SL_W - 2 * BTN_GAP) / 3)   /* 102: 3×102 + 2×8 = 322,与滑条左右对齐 */
#define PREVIEW_MIN_MS  200                 /* 拖动试听节流 */

#define ROW_LAB_Y(ctl_y, ctl_h)  ((ctl_y) + (ctl_h) / 2 - LINE_H / 2)

static lv_obj_t *s_sl[2];                   /* 下标 = ll_audio_slot_t */
static lv_obj_t *s_sens_btn[3];             /* 下标 = ll_voice_sens_t（低/中/高） */
static uint32_t s_preview_ms[2] = { 0, 0 };
static uint8_t s_saved_vol[2] = { 0, 0 };   /* 已提交落盘的音量:松手时和它比,只点没拖不写 flash */
static bool s_syncing = false;              /* refresh 写控件值时屏蔽事件回调 */

static void row_label(lv_obj_t *parent, const char *text, int32_t y)
{
    lv_obj_t *lab = lv_label_create(parent);
    lv_obj_set_style_text_font(lab, FONT_ROW, 0);
    lv_obj_set_style_text_color(lab, lv_color_hex(UI_COL_FG), 0);
    lv_label_set_text(lab, text);
    lv_obj_set_pos(lab, LAB_X, y);
}

static void sens_highlight(ll_voice_sens_t active)
{
    for (int i = 0; i < 3; i++) {
        const bool sel = ((int)active == i);
        lv_obj_set_style_bg_color(s_sens_btn[i], lv_color_hex(sel ? UI_COL_BRAND : UI_COL_PANEL), 0);
        lv_obj_set_style_text_color(s_sens_btn[i], lv_color_hex(sel ? UI_COL_FG : UI_COL_DIM), 0);
    }
}

/* 音量滑条:拖动实时改内存音量 + 200ms 试听 / 松手落盘 */
static void slider_cb(lv_event_t *e)
{
    if (s_syncing) return;
    const ll_audio_slot_t slot = (ll_audio_slot_t)(intptr_t)lv_event_get_user_data(e);
    const uint8_t v = (uint8_t)lv_slider_get_value(lv_event_get_target(e));
    switch (lv_event_get_code(e)) {
    case LV_EVENT_VALUE_CHANGED:
        app_audio_set_vol_live(slot, v);
        if (lv_tick_elaps(s_preview_ms[slot]) >= PREVIEW_MIN_MS) {
            s_preview_ms[slot] = lv_tick_get();
            app_audio_preview(slot);
        }
        break;
    case LV_EVENT_RELEASED:
        if (v != s_saved_vol[slot]) {
            if (app_audio_set_vol(slot, v) == ESP_OK) s_saved_vol[slot] = v;
            ESP_LOGI(TAG, "%s volume -> %u", slot == LL_AUDIO_ALARM ? "alarm" : "sys", (unsigned)v);
        }
        break;
    default:
        break;
    }
}

static void sens_btn_cb(lv_event_t *e)
{
    if (s_syncing) return;
    const ll_voice_sens_t sens = (ll_voice_sens_t)(intptr_t)lv_event_get_user_data(e);
    app_voice_set_sensitivity(sens);
    sens_highlight(sens);
}

static lv_obj_t *make_slider(lv_obj_t *parent, int32_t y, ll_audio_slot_t slot)
{
    lv_obj_t *sl = lv_slider_create(parent);
    lv_obj_set_size(sl, SL_W, SL_H);
    lv_obj_set_pos(sl, SL_X, y);
    lv_obj_set_ext_click_area(sl, SL_HIT_PAD);
    lv_slider_set_range(sl, 0, APP_AUDIO_VOL_MAX);
    lv_obj_set_style_bg_color(sl, lv_color_hex(UI_COL_WEAK), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, lv_color_hex(UI_COL_BRAND), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(UI_COL_FG), LV_PART_KNOB);
    lv_obj_add_event_cb(sl, slider_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)slot);
    lv_obj_add_event_cb(sl, slider_cb, LV_EVENT_RELEASED, (void *)(intptr_t)slot);
    ui_gesture_owner_mark(sl);
    return sl;
}

lv_obj_t *ui_sound_panel_create(lv_obj_t *parent, const char *name)
{
    LV_UNUSED(name);
    lv_obj_t *cont = lv_obj_create(parent);
    lv_obj_set_size(cont, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cont, 0, 0);
    lv_obj_set_style_pad_all(cont, 0, 0);
    lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);

    row_label(cont, "系统音量", ROW_LAB_Y(SL1_Y, SL_H));
    s_sl[LL_AUDIO_SYS] = make_slider(cont, SL1_Y, LL_AUDIO_SYS);

    row_label(cont, "闹钟音量", ROW_LAB_Y(SL2_Y, SL_H));
    s_sl[LL_AUDIO_ALARM] = make_slider(cont, SL2_Y, LL_AUDIO_ALARM);

    row_label(cont, "语音灵敏", ROW_LAB_Y(BTN_Y, BTN_H));
    static const char *const k_sens_labels[3] = { "低", "中", "高" };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = lv_button_create(cont);
        lv_obj_set_size(b, BTN_W, BTN_H);
        lv_obj_set_pos(b, SL_X + i * (BTN_W + BTN_GAP), BTN_Y);
        lv_obj_set_style_radius(b, 6, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_add_event_cb(b, sens_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *lab = lv_label_create(b);
        lv_obj_set_style_text_font(lab, FONT_ROW, 0);
        lv_label_set_text(lab, k_sens_labels[i]);
        lv_obj_center(lab);
        s_sens_btn[i] = b;
    }

    ui_sound_panel_refresh();
    return cont;
}

void ui_sound_panel_refresh(void)
{
    s_syncing = true;
    for (int i = 0; i < 2; i++) {
        const uint8_t v = app_audio_get_vol((ll_audio_slot_t)i);
        lv_slider_set_value(s_sl[i], v, LV_ANIM_OFF);
        s_saved_vol[i] = v;
    }
    sens_highlight(app_voice_get_sensitivity());
    s_syncing = false;
}
