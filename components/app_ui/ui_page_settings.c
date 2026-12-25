/* ui_page_settings — 设置页（U7,一级页;设计稿 09_settings.png + 2026-12-03 用户定稿）
 *
 * 结构:左侧"设置"标题 + 分类列表（显示/时间/闹钟/网络/声音）+ 右侧内容面板。
 *  - 分类切换 = 面板显隐 + 160ms 滑动（与主页卡片切换同手感）,不走 push;
 *  - 无返回箭头:本页是一级页,横滑即回;标题在左列上方（2026-12-03 用户三轮反馈后定）;
 *  - 分类记住上次选中（文件级静态）,首次进页落在"显示"（2026-12-03 用户定;原为闹钟）;
 *  - 全屏编辑类（新建闹钟/WiFi 密码键盘页）由面板自行 push 二级页,pop 回本页 on_show 刷当前面板。
 * 分类=插件:实现 create(parent,name) 返回面板容器 + 可选 refresh(),在 k_cats 登记即可。
 * 已落地:显示（U12a,ui_panel_display）/闹钟（U7.2）/网络（U8 配网,ui_panel_network）/声音（2026-12-14 由原一级声音页迁入并取代"语音"占位,ui_panel_sound）;
 * 其余分类先占位,随功能阶段逐个替换:时间→设时页。 */

#include <stdio.h>

#include "esp_log.h"
#include "lvgl.h"

#include "app_ui_nav.h"
#include "ui_page_settings.h"
#include "ui_page_alarms.h"
#include "ui_panel_display.h"
#include "ui_panel_network.h"
#include "ui_panel_sound.h"
#include "ui_style.h"

static const char *TAG = "ui_settings";

/* 几何（640×172）:左列表 150 宽,24px 字体;列表与右面板上下对齐（2026-12-03 用户反馈:
 * 字体调大、列表与面板间加淡蓝竖线且不顶到头） */
#define CAT_W        144
#define CAT_H        23
#define CAT_GAP      1
#define TITLE_X      18      /* 标题与分类文字同一左缘（按钮内文字 pad 10 → x=18）;2026-12-03 用户定 */
#define TITLE_Y      4       /* "设置"标题在左列上方（2026-12-03 用户定;去掉"电源"后 5 项放得下） */
#define CAT_Y0       36
#define PANEL_X      162
#define PANEL_Y      6
#define PANEL_W      (640 - PANEL_X - 8)
#define PANEL_H      (CAT_Y0 + 5 * (CAT_H + CAT_GAP) - CAT_GAP - PANEL_Y)   /* =149,底部与 5 项列表底对齐 */
#define DIVIDER_X    157   /* 1px 细线,居选块(8..152)与面板(162)之间的间隙,不紧挨选中块 */
#define DIVIDER_W    1
#define DIVIDER_H    (PANEL_H * 3 / 4)                                  /* 内缩分隔线:中间 75% 高,两端留空——有分割感不断整体 */
#define DIVIDER_Y    (PANEL_Y + (PANEL_H - DIVIDER_H) / 2)
#define PANEL_ANIM_MS 160

typedef struct {
    const char *name;
    lv_obj_t *(*create)(lv_obj_t *parent, const char *name);   /* 面板内容,首次选中时创建 */
    void (*refresh)(void);                                     /* 进页/切回时刷新,可 NULL */
} settings_cat_t;

/* 占位面板:"xx设置 · 待接入"一句 */
static lv_obj_t *panel_placeholder(lv_obj_t *parent, const char *name)
{
    lv_obj_t *cont = lv_obj_create(parent);
    lv_obj_set_size(cont, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cont, 0, 0);
    lv_obj_set_style_pad_all(cont, 0, 0);
    lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lab = lv_label_create(cont);
    lv_obj_set_style_text_font(lab, UI_FONT_TITLE, 0);
    lv_obj_set_style_text_color(lab, lv_color_hex(UI_COL_WEAK), 0);
    lv_label_set_text_fmt(lab, "%s · 待接入", name);
    lv_obj_align(lab, LV_ALIGN_CENTER, 0, 0);
    return cont;
}

/* 分类顺序（2026-12-03 用户定:闹钟紧跟时间,语义相近;"电源"去掉——供电档位/低电分级/息屏
 * 策略规划为 app_power 自动行为（息屏与低电界面提示尚未实装）,无用户可设项,亮度归"显示";
 * 将来有省电开关再加回） */
static const settings_cat_t k_cats[] = {
    { "显示", ui_display_panel_create,      ui_display_panel_refresh },
    { "时间", panel_placeholder,           NULL },
    { "闹钟", ui_alarms_panel_create,      ui_alarms_panel_refresh },
    { "网络", ui_network_panel_create,     ui_network_panel_refresh },
    { "声音", ui_sound_panel_create,       ui_sound_panel_refresh },
};
/* ui_page_settings.h 里给别的模块报"改了哪一块"用的下标,要和上面这张表的顺序对得上 */
_Static_assert(UI_SETTINGS_CAT_DISPLAY == 0 && UI_SETTINGS_CAT_ALARM == 2 && UI_SETTINGS_CAT_SOUND == 4,
               "settings category indexes must match k_cats");
#define CAT_CNT (sizeof(k_cats) / sizeof(k_cats[0]))
#define CAT_DEFAULT 0   /* 首次进页:显示（2026-12-03 用户定;原为闹钟） */

static lv_obj_t *s_cat_btn[CAT_CNT];
static lv_obj_t *s_panels[CAT_CNT];        /* 懒创建的面板容器 */
static lv_obj_t *s_host = NULL;            /* 右面板宿主（固定,面板挂其内） */
static int s_cur_cat = -1;
static int s_last_cat = CAT_DEFAULT;       /* 记住上次选中 */
static bool s_busy = false;                /* 切换动画窗口内忽略新点击 */

static void panel_y_cb(void *obj, int32_t y)
{
    lv_obj_set_y((lv_obj_t *)obj, y);
}

/* 旧面板滑出结束:隐藏并复位 y（下次再显示从正确位置起滑） */
static void panel_out_done_cb(lv_anim_t *a)
{
    lv_obj_t *obj = (lv_obj_t *)a->var;
    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_y(obj, 0);
}

static void busy_clear_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    s_busy = false;
}

static void cat_highlight(int idx)
{
    for (size_t i = 0; i < CAT_CNT; i++) {
        const bool sel = ((int)i == idx);
        lv_obj_set_style_bg_color(s_cat_btn[i], lv_color_hex(sel ? UI_COL_BRAND : UI_COL_BG), 0);
        lv_obj_set_style_bg_opa(s_cat_btn[i], sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(s_cat_btn[i], lv_color_hex(sel ? UI_COL_FG : UI_COL_DIM), 0);
    }
}

static void panel_select(int idx, bool animate)
{
    if (idx < 0 || idx >= (int)CAT_CNT || idx == s_cur_cat) return;
    if (animate && s_busy) return;

    lv_obj_t *old = (s_cur_cat >= 0) ? s_panels[s_cur_cat] : NULL;
    if (s_panels[idx] == NULL) s_panels[idx] = k_cats[idx].create(s_host, k_cats[idx].name);
    lv_obj_t *nw = s_panels[idx];
    if (k_cats[idx].refresh) k_cats[idx].refresh();   /* 切入即刷新数据 */

    const bool down = idx > s_cur_cat;                 /* 新分类在下方:旧上滑出,新从下滑入 */
    if (old) {
        if (animate) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, old);
            lv_anim_set_exec_cb(&a, panel_y_cb);
            lv_anim_set_values(&a, 0, down ? -PANEL_H : PANEL_H);
            lv_anim_set_duration(&a, PANEL_ANIM_MS);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_set_completed_cb(&a, panel_out_done_cb);
            lv_anim_start(&a);
        } else {
            lv_obj_add_flag(old, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_y(old, 0);
        }
    }

    s_cur_cat = idx;
    s_last_cat = idx;
    cat_highlight(idx);
    lv_obj_clear_flag(nw, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_y(nw, animate ? (down ? PANEL_H : -PANEL_H) : 0);
    if (animate) {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, nw);
        lv_anim_set_exec_cb(&a, panel_y_cb);
        lv_anim_set_values(&a, down ? PANEL_H : -PANEL_H, 0);
        lv_anim_set_duration(&a, PANEL_ANIM_MS);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
        s_busy = true;
        lv_timer_t *t = lv_timer_create(busy_clear_cb, PANEL_ANIM_MS + 40, NULL);
        lv_timer_set_repeat_count(t, 1);
    }
    ESP_LOGI(TAG, "settings: %s", k_cats[idx].name);
}

static void cat_btn_cb(lv_event_t *e)
{
    panel_select((int)(intptr_t)lv_event_get_user_data(e), true);
}

lv_obj_t *ui_settings_create(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(UI_COL_BG), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* 左:分类列表（可点按钮,选中项品牌蓝底块） */
    for (size_t i = 0; i < CAT_CNT; i++) {
        lv_obj_t *b = lv_button_create(scr);
        lv_obj_set_size(b, CAT_W, CAT_H);
        lv_obj_set_pos(b, 8, CAT_Y0 + (int)i * (CAT_H + CAT_GAP));
        lv_obj_set_style_radius(b, 4, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_add_event_cb(b, cat_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *lab = lv_label_create(b);
        lv_obj_set_style_text_font(lab, UI_FONT_TEXT, 0);    /* 16px（2026-12-03 用户定:24 偏大,回小一号） */
        lv_label_set_text(lab, k_cats[i].name);
        lv_obj_align(lab, LV_ALIGN_LEFT_MID, 10, 0);
        s_cat_btn[i] = b;
    }

    /* 分隔竖线:淡蓝 1px,中间 75% 高垂直居中（内缩分隔线）,离选中块 5px、离面板 4px
     * （2026-12-03 用户三轮反馈:细、不贴选中块、短而有整体感） */
    lv_obj_t *div = lv_obj_create(scr);
    lv_obj_set_size(div, DIVIDER_W, DIVIDER_H);
    lv_obj_set_pos(div, DIVIDER_X, DIVIDER_Y);
    lv_obj_set_style_bg_color(div, lv_color_hex(UI_COL_BRAND), 0);
    lv_obj_set_style_bg_opa(div, LV_OPA_30, 0);
    lv_obj_set_style_radius(div, 0, 0);
    lv_obj_set_style_border_width(div, 0, 0);
    lv_obj_set_style_pad_all(div, 0, 0);
    lv_obj_clear_flag(div, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    /* 左上标题（与分类列表左对齐） */
    lv_obj_t *title = lv_label_create(scr);
    lv_obj_set_style_text_font(title, UI_FONT_TITLE, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(UI_COL_FG), 0);
    lv_label_set_text(title, "设置");
    lv_obj_set_pos(title, TITLE_X, TITLE_Y);

    /* 右:面板宿主（固定;各分类面板全尺寸挂其内,显隐切换） */
    s_host = lv_obj_create(scr);
    lv_obj_set_size(s_host, PANEL_W, PANEL_H);
    lv_obj_set_pos(s_host, PANEL_X, PANEL_Y);
    lv_obj_set_style_bg_opa(s_host, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_host, 0, 0);
    lv_obj_set_style_pad_all(s_host, 0, 0);
    lv_obj_clear_flag(s_host, LV_OBJ_FLAG_SCROLLABLE);
    /* 面板滑动进出时越界部分靠子对象默认裁剪到父边界（OVERFLOW_VISIBLE 默认关）隐藏 */
    lv_obj_set_style_radius(s_host, 0, 0);

    /* 首次进页:上次选中的分类,无动画 */
    panel_select(s_last_cat, false);
    return scr;
}

void ui_settings_on_show(void)
{
    /* 从新建闹钟等二级页 pop 回来:当前面板重读数据 */
    if (s_cur_cat >= 0 && k_cats[s_cur_cat].refresh) k_cats[s_cur_cat].refresh();
}

void ui_settings_external_change(int cat)
{
    /* 二级页（新建闹钟 / WiFi 键盘）盖着时不动它底下的面板:pop 回来时 on_show 会刷 */
    if (app_ui_nav_current_id() != UI_PAGE_ID_SETTINGS || app_ui_nav_is_secondary()) return;
    /* 只刷改了的那一块:正停在别的分类里（比如在网络面板里挑热点）时不去打扰 */
    if (cat != s_cur_cat) return;
    if (k_cats[s_cur_cat].refresh) k_cats[s_cur_cat].refresh();
}
