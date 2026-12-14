/* ui_panel_display — 显示面板（U12a.4,2026-12-03 用户定稿）
 *
 * 布局（设置页右面板 470×149;2026-12-03 用户三轮反馈定:三行,夜间模式开关挪到时段行右侧,
 * 两根滑条行距 34px、两行命中区之间留 8px 空档不再误触;面板内字体统一 24px,行标签按 4 字宽两端对齐）:
 *   亮度       [滑条 322×10]                       ← 拖动实时预览背光,松手落 NVS（异步写,值没变不写）;命中区上下各外扩 8px
 *   夜间亮度   [滑条 322×10]                       ← 同上;松手后预览再保持 2s 再按当前模式恢复
 *   时段 [起 小时滚轮] 至 [止 小时滚轮]  夜间模式 (开关) ← 滚轮松手（RELEASED）才落 NVS;
 *                                                            开关右缘对齐滑条右端;关=立刻退出夜间
 * 亮度%经 bsp_lcd_set_brightness 映射到实测有效 duty 30~155（两端死区,U12a.1）。
 * 夜间进入/退出规则见 app_power.c 头注释。
 * 滑条/滚轮调 ui_gesture_owner_mark():拖动不触发翻页（契约见 app_ui_nav.h）。 */

#include <string.h>

#include "esp_log.h"
#include "lvgl.h"

#include "app_power.h"
#include "app_ui_nav.h"
#include "ui_panel_display.h"
#include "ui_style.h"

static const char *TAG = "ui_display";

#define BRIGHT_MIN   10
#define BRIGHT_MAX   100

/* 行几何（面板内坐标）。字体统一 UI_FONT_TITLE 24px（行高 29,字宽 24） */
#define FONT_ROW   UI_FONT_TITLE
#define FONT_H     24
#define LINE_H     29
#define LAB_X      10
#define LAB_W      (4 * FONT_H)             /* 标签列宽 = 最长"夜间亮度"4 字 */
#define SL_X       118                      /* LAB_X + LAB_W + 12 */
#define SL_W       322                      /* 右端 440;开关右缘对齐此 */
#define SL_H       10
#define SL_HIT_PAD 8                        /* 轨道细:触摸命中区上下各外扩 8px（2026-12-11 显式设定;此前吃的是 LVGL 滑条默认外扩 LV_DPX(8)=7px,而注释写的是 8px） */
#define SL1_Y      18                       /* 亮度滑条 18..27:命中区 10..35（2026-12-03 用户:原 y=10 贴屏顶难触,下移） */
#define SL2_Y      52                       /* 夜间亮度滑条 52..61:命中区 44..69（与上行命中区留 8px 空档） */
#define RL_Y       80                       /* 滚轮 80..148（2026-12-03 用户:时段行整体下移,离滑条远些） */
#define RL_LINE_SP 2                        /* 行距（默认主题给 6,过高） */
#define RL_H       68                       /* ≈2.2 行(29+2):选中行完整,上下邻行各露 ~18px */
#define RL_W       60                       /* "22时" 24px ≈50 + 内边距 8 */
#define RL1_X      SL_X
#define TO_X       (RL1_X + RL_W + 8)
#define RL2_X      (TO_X + FONT_H + 8)
#define SW_W       46
#define SW_H       22
#define SW_X       (SL_X + SL_W - SW_W)     /* 开关右缘对齐滑条右端 */
#define SW_Y       (RL_Y + RL_H / 2 - SW_H / 2)
#define SW_LAB_X   (SW_X - LAB_W - 8)       /* "夜间模式" 4 字,开关左侧 8px */

static lv_obj_t *s_sl_normal, *s_sl_night, *s_sw_night, *s_rl_start, *s_rl_end;
static bool s_syncing = false;    /* refresh 写控件值时屏蔽事件回调 */

/* 行标签:全部与 4 字宽 LAB_W 两端对齐——短标签用字间距撑开（"亮　度" 2 字 → 间距 48;
 * 2026-12-03 用户定）。本面板标签全是 CJK（UTF-8 3 字节/字）,"至"单字不撑 */
static lv_obj_t *row_label(lv_obj_t *parent, const char *text, int32_t y)
{
    lv_obj_t *lab = lv_label_create(parent);
    lv_obj_set_style_text_font(lab, FONT_ROW, 0);
    lv_obj_set_style_text_color(lab, lv_color_hex(UI_COL_FG), 0);
    const int32_t n = (int32_t)(strlen(text) / 3);
    if (n > 1) lv_obj_set_style_text_letter_space(lab, (LAB_W - n * FONT_H) / (n - 1), 0);
    lv_label_set_text(lab, text);
    lv_obj_set_pos(lab, LAB_X, y);
    return lab;
}

/* 行标签 y:相对控件中线垂直居中 */
#define ROW_LAB_Y(ctl_y, ctl_h)  ((ctl_y) + (ctl_h) / 2 - LINE_H / 2)

static lv_obj_t *make_slider(lv_obj_t *parent, int32_t y, bool night_slot)
{
    lv_obj_t *sl = lv_slider_create(parent);
    lv_obj_set_size(sl, SL_W, SL_H);
    lv_obj_set_pos(sl, SL_X, y);
    lv_obj_set_ext_click_area(sl, SL_HIT_PAD);       /* 命中区外扩（与声音面板滑条同一做法） */
    lv_slider_set_range(sl, BRIGHT_MIN, BRIGHT_MAX);
    /* 轨道用弱化灰:原用 UI_COL_PANEL 在深底上近纯黑,看不到满位在哪（2026-12-03 用户反馈） */
    lv_obj_set_style_bg_color(sl, lv_color_hex(UI_COL_WEAK), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, lv_color_hex(UI_COL_BRAND), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(UI_COL_FG), LV_PART_KNOB);
    lv_obj_add_flag(sl, LV_OBJ_FLAG_EVENT_BUBBLE);   /* 事件冒泡到面板容器,按 slot 分发 */
    ui_gesture_owner_mark(sl);                       /* 拖动归滑条:手势不翻页 + 按住锁定 */
    lv_obj_set_user_data(sl, (void *)(intptr_t)night_slot);
    return sl;
}

static lv_obj_t *make_roller(lv_obj_t *parent, int32_t x)
{
    /* 选项串必须是字串常量:首版用 121B 静态缓冲 sprintf 拼接,但"时"是 UTF-8 3 字节
     * （每项 6B,共 143B）,溢出 22B 踩坏相邻 .bss 指针,点"显示"即死机（2026-12-03 真机） */
    static const char k_hour_opts[] =
        "00时\n01时\n02时\n03时\n04时\n05时\n06时\n07时\n08时\n09时\n10时\n11时"
        "\n12时\n13时\n14时\n15时\n16时\n17时\n18时\n19时\n20时\n21时\n22时\n23时";
    lv_obj_t *rl = lv_roller_create(parent);
    lv_roller_set_options(rl, k_hour_opts, LV_ROLLER_MODE_NORMAL);
    lv_obj_set_style_text_font(rl, FONT_ROW, 0);
    /* 字体必须先于高度:set_visible_row_count 按"当时的字体"算高度——先按默认 14px 字体算出
     * 32px 再换中文字体,装不下,下半截被裁掉（2026-12-03 真机）。
     * 默认主题还给滚轮套 card 样式（阴影 + 行距 6 + 内边距 10）:3 行实高超出面板被裁,
     * 阴影只剩上半截——显式压行距、去阴影、收内边距,高度直接给定（2026-12-03 真机） */
    lv_obj_set_style_text_line_space(rl, RL_LINE_SP, 0);
    lv_obj_set_style_pad_all(rl, 4, 0);
    lv_obj_set_style_shadow_width(rl, 0, 0);
    lv_obj_set_size(rl, RL_W, RL_H);
    lv_obj_set_style_bg_color(rl, lv_color_hex(UI_COL_PANEL), 0);
    lv_obj_set_style_border_width(rl, 0, 0);
    lv_obj_set_pos(rl, x, RL_Y);
    lv_obj_add_flag(rl, LV_OBJ_FLAG_EVENT_BUBBLE);
    ui_gesture_owner_mark(rl);                       /* 拖动归滚轮（斜着拖也不翻页） */
    return rl;
}

/* 滑条:拖动预览 / 松手落盘（事件从滑条冒泡到面板容器;点面板空白处 target 是容器本身,忽略） */
static void slider_event_cb(lv_event_t *e)
{
    if (s_syncing) return;
    lv_obj_t *sl = lv_event_get_target(e);
    if (!lv_obj_check_type(sl, &lv_slider_class)) return;
    const bool night_slot = (bool)(intptr_t)lv_obj_get_user_data(sl);
    const int32_t v = lv_slider_get_value(sl);
    switch (lv_event_get_code(e)) {
    case LV_EVENT_VALUE_CHANGED: app_power_preview_brightness((uint8_t)v); break;
    case LV_EVENT_RELEASED:      app_power_set_brightness((uint8_t)v, night_slot); break;
    default: break;
    }
}

static void switch_cb(lv_event_t *e)
{
    if (s_syncing) return;
    const bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    app_power_set_night_enabled(on);
    ESP_LOGI(TAG, "night mode %s", on ? "enabled" : "disabled");
}

/* 滚轮停下（松手）才写:滚动过程每次变值都发 VALUE_CHANGED,不落盘 */
static void roller_event_cb(lv_event_t *e)
{
    if (s_syncing) return;
    if (lv_event_get_code(e) != LV_EVENT_RELEASED) return;
    if (!lv_obj_check_type(lv_event_get_target(e), &lv_roller_class)) return;
    const uint8_t a = (uint8_t)lv_roller_get_selected(s_rl_start);
    const uint8_t b = (uint8_t)lv_roller_get_selected(s_rl_end);
    app_power_set_night_window(a, b);
    ESP_LOGI(TAG, "night window %02u:00-%02u:00", a, b);
}

lv_obj_t *ui_display_panel_create(lv_obj_t *parent, const char *name)
{
    LV_UNUSED(name);
    lv_obj_t *cont = lv_obj_create(parent);
    lv_obj_set_size(cont, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cont, 0, 0);
    lv_obj_set_style_pad_all(cont, 0, 0);
    lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);

    row_label(cont, "亮度", ROW_LAB_Y(SL1_Y, SL_H));
    s_sl_normal = make_slider(cont, SL1_Y, false);

    row_label(cont, "夜间亮度", ROW_LAB_Y(SL2_Y, SL_H));
    s_sl_night = make_slider(cont, SL2_Y, true);

    /* 第三行:时段滚轮 ×2 + 右侧夜间模式开关 */
    const int32_t row3_lab_y = ROW_LAB_Y(RL_Y, RL_H);
    row_label(cont, "时段", row3_lab_y);
    s_rl_start = make_roller(cont, RL1_X);
    lv_obj_t *to = row_label(cont, "至", row3_lab_y);
    lv_obj_set_style_text_color(to, lv_color_hex(UI_COL_DIM), 0);
    lv_obj_set_x(to, TO_X);
    s_rl_end = make_roller(cont, RL2_X);

    lv_obj_t *sw_lab = row_label(cont, "夜间模式", row3_lab_y);
    lv_obj_set_x(sw_lab, SW_LAB_X);
    s_sw_night = lv_switch_create(cont);
    lv_obj_set_size(s_sw_night, SW_W, SW_H);
    lv_obj_set_pos(s_sw_night, SW_X, SW_Y);
    lv_obj_set_style_bg_color(s_sw_night, lv_color_hex(UI_COL_BRAND), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(s_sw_night, switch_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_add_event_cb(cont, slider_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(cont, slider_event_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(cont, roller_event_cb, LV_EVENT_RELEASED, NULL);

    ui_display_panel_refresh();
    return cont;
}

void ui_display_panel_refresh(void)
{
    const ll_display_cfg_t *c = app_power_display_cfg();
    s_syncing = true;
    lv_slider_set_value(s_sl_normal, c->normal_pct, LV_ANIM_OFF);
    lv_slider_set_value(s_sl_night, c->night_pct, LV_ANIM_OFF);
    if (c->night_en) lv_obj_add_state(s_sw_night, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_sw_night, LV_STATE_CHECKED);
    lv_roller_set_selected(s_rl_start, c->night_start_h, LV_ANIM_OFF);
    lv_roller_set_selected(s_rl_end, c->night_end_h, LV_ANIM_OFF);
    s_syncing = false;
}
