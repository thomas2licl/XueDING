/* app_ui_nav — 横滑页面导航框架实现（U1）。机制说明见 app_ui_nav.h 头注释。 */

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "lvgl.h"

#include "app_ui_nav.h"
#include "bsp_lcd.h"
#include "app_power.h"

/* 中文字体（U2,fonts/ 目录）——占位页页面名显示用 */
LV_FONT_DECLARE(noto_sans_sc_24);

static const char *TAG = "app_ui_nav";

/* 视觉规范（XueDING 交互规范 §三;色值与 ui_style.h 同源） */
#define COL_BG_PAGE     0x080A0E     /* 主背景 */
#define COL_BRAND       0x3988E8     /* 品牌蓝（选中） */
#define COL_DIM         0xA0A9B6     /* 次级文字 */
#define COL_DOT_IDLE    0x626D7B     /* 未选中页点 */

/* 页面表:开机全建好,屏幕按页面 id 存（s_scr[id]）;当前显示顺序 s_order[位置] = 页面 id,页数 s_count 可变
 * （天气和自定义的页数跟着设置走,app_ui_nav_rebuild 重排;2026-12-25 之前页数是常量、下标即页面） */
static const ui_page_def_t *s_pages = NULL;   /* 按页面 id 存:表里第 i 项的 id 必须等于 i */
static int s_total = 0;                       /* 表里有几页（= UI_PAGE_ID_COUNT） */
static lv_obj_t *s_scr[UI_PAGE_ID_COUNT];
static uint8_t s_order[UI_PAGE_ID_COUNT];     /* 前后顺序,只有前 s_count 个有效 */
static int s_count = 0;
static int s_cur = -1;                        /* 当前页在顺序里的位置 */
static lv_obj_t *s_dots[UI_PAGE_ID_COUNT];    /* 页点,按顺序里的位置（top layer 容器内） */
static bool s_anim_busy = false;
static lv_obj_t *s_sec_scr = NULL;            /* 当前二级页（页面栈一层,最深两级） */
static void (*s_vertical_cb)(lv_dir_t, int32_t) = NULL;   /* 竖向手势接管(主页卡片) */

/* 页点自动隐藏（2026-11-19 用户建议,符合"安静"设计理念）:
 * 触摸淡入,3s 无操作淡出;二级页期间隐藏,程序切页点亮 3s。 */
#define UI_DOTS_IDLE_MS   3000
#define UI_DOTS_FADE_MS   150
static lv_obj_t *s_dots_cont = NULL;
static bool s_dots_shown = true;
static uint32_t s_touch_ms = 0;

static void dots_show(void);              /* 前向声明（nav_load/touch_cb 先用） */
static void dots_hide(void);
static void dots_fill(void);

int app_ui_nav_pos_of(int id)
{
    for (int i = 0; i < s_count; i++) {
        if (s_order[i] == id)
            return i;
    }
    return -1;
}

static bool s_dots_saved = false;      /* 截图藏页点之前它露没露着（restore 照原样恢复） */

void app_ui_nav_dots_hide_now(void)
{
    if (s_dots_cont == NULL) return;
    s_dots_saved = s_dots_shown;
    s_dots_shown = false;
    lv_obj_add_flag(s_dots_cont, LV_OBJ_FLAG_HIDDEN);   /* 不走淡出动画:截图要立刻没有 */
}

void app_ui_nav_dots_restore(void)
{
    if (s_dots_cont == NULL) return;
    if (!s_dots_saved) return;                          /* 本来就没露着:不露 */
    s_dots_shown = true;                                /* 立刻露出来并重计 3 秒,不走淡入 */
    s_touch_ms = lv_tick_get();
    lv_obj_clear_flag(s_dots_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_opa(s_dots_cont, LV_OPA_COVER, 0);
}

/* ------------------------------------------------------------------ */
/* 内部：切页                                                           */
/* ------------------------------------------------------------------ */
static void anim_busy_clear_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    s_anim_busy = false;
}

static void dots_update(void)
{
    for (int i = 0; i < s_count; i++) {
        lv_obj_set_style_bg_color(s_dots[i],
                                  lv_color_hex(i == s_cur ? COL_BRAND : COL_DOT_IDLE), 0);
    }
}

/* 动画渲染心跳（2026-11-21 破案:单缓冲 DIRECT 下 screen 动画的 invalidate
   唤不醒渲染定时器,但其他动画(页点淡入)的 invalidate 可以——"等3秒后滑有
   动画"正是页点淡入顺带渲染了切页;自动切页实验证实无触摸干扰时动画正常。
   解法:动画期间 33ms 一拍 invalidate 激活屏(等价一个"伴生动画"持续唤醒渲染),
   只 1 屏、负载与正常动画相同——勿学首版 invalidate 3 屏会把 LVGL 任务打爆） */
static lv_timer_t *s_anim_kick = NULL;
static uint8_t s_kick_cnt = 0;

static void anim_kick_once(lv_obj_t *scr)
{
    /* MOVE 动画两屏都在动:目标屏 + 当前激活屏(动画初期可能尚未切换),都踢 */
    lv_obj_invalidate(scr);
    lv_obj_t *act = lv_display_get_screen_active(lv_display_get_default());
    if (scr != act) lv_obj_invalidate(act);
}

static void anim_kick_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    anim_kick_once(s_scr[s_order[s_cur]]);
    if (++s_kick_cnt >= UI_NAV_ANIM_MS / 33 + 2) {
        lv_timer_delete(t);
        s_anim_kick = NULL;
    }
}

/* 切到顺序里的第 idx 页（按位置,左右滑用） */
static void nav_load(int idx, lv_screen_load_anim_t anim, uint32_t time)
{
    if (idx < 0 || idx >= s_count || idx == s_cur) return;   /* 线性到头即停,不回弹 */
    const uint8_t id = s_order[idx];

    if (s_cur >= 0 && s_pages[s_order[s_cur]].on_hide) s_pages[s_order[s_cur]].on_hide();

    lv_screen_load_anim(s_scr[id], anim, time, 0, false);     /* 页面常驻不销毁 */

    if (time > 0 && !s_anim_busy) {          /* 动画窗口内忽略后续手势（防重入） */
        s_anim_busy = true;
        lv_timer_t *t = lv_timer_create(anim_busy_clear_cb, UI_NAV_ANIM_BUSY_MS, NULL);
        lv_timer_set_repeat_count(t, 1);

        s_kick_cnt = 0;                      /* 渲染心跳起搏:立即首拍+周期拍 */
        if (s_anim_kick) lv_timer_delete(s_anim_kick);
        anim_kick_once(s_scr[id]);           /* 首拍不等 33ms,抢在动画首帧前唤醒渲染 */
        s_anim_kick = lv_timer_create(anim_kick_cb, 33, NULL);
        lv_timer_set_repeat_count(s_anim_kick, -1);   /* cb 内自数自停 */
    }

    s_cur = idx;
    if (s_pages[id].on_show) s_pages[id].on_show();
    if (!s_sec_scr) dots_show();          /* 程序切页也点亮页点 3s（语音/场景联动路径） */
    dots_update();
    ESP_LOGI(TAG, "page %d/%d: %s", idx + 1, s_count, s_pages[id].name);
}

/* ------------------------------------------------------------------ */
/* 手势回调：indev 级事件（LVGL 任务上下文=锁内）                        */
/* ------------------------------------------------------------------ */
static int32_t s_press_start_x = -1;     /* 按下起点（边缘返回手势判定用） */

/* lv_indev_t 结构体 LVGL9 已私有化,拿不到 gesture_sum 回推起点——
 * 改由 indev 级 PRESSED/RELEASED 事件自记按下点;同时驱动页点显示/计时 */
static void touch_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    lv_indev_t *indev = bsp_lcd_get_touch_indev();
    if (indev == NULL) return;

    s_touch_ms = lv_tick_get();           /* 任何触摸=有操作,重置页点 3s 计时 */
    app_power_notify_activity();          /* 也是用户活动:夜间模式（不论自动/手动）立即退出 + 重计 30s（U12a.3/U12b） */
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        s_press_start_x = p.x;
    }
    if (!s_sec_scr) dots_show();          /* 二级页期间不出页点,返回一级再亮 */
}

/* 手势冷却:触摸芯片拖动报点间隔(200~400ms)超过去抖窗口(30ms),一次长滑会被
 * 拆成多次按下→多次手势→连切多页(2026-11-20 真机);冷却期内忽略新手势=一滑一页。
 * 计时点只有三处——二级页左边缘返回、左滑翻页、右滑翻页成功时;那道判断对所有方向生效,但转给页面的
 * 上下滑自己不计时:连续上下滑不受冷却,防连发由页面 / 脚本自己管（2026-12-24 核对,PROJECT_MEMORY #134） */
#define UI_NAV_GESTURE_COOLDOWN_MS  350

static void gesture_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    lv_indev_t *indev = bsp_lcd_get_touch_indev();
    if (indev == NULL) return;

    /* 手势起于拖动归属控件（UI_FLAG_GESTURE_OWNER 契约,见头注释）:拖动归控件,不翻页。
     * 目标取"手指按住的对象"= lv_indev_get_active_obj()（indev 处理中的当前对象）,沿父链查标。
     * 不能用 event param:LVGL 9 给一切带父对象的对象默认置 GESTURE_BUBBLE（lv_obj.c 构造函数）,
     * indev_gesture 把手势沿父链冒到 screen 才发 indev 级事件,param 恒为 screen
     * （2026-12-03 真机日志:active=slider 而 param=设置页 screen,标志查不到 → 翻页） */
    lv_obj_t *target = lv_indev_get_active_obj();
    if (target == NULL) target = (lv_obj_t *)lv_event_get_param(e);
    for (lv_obj_t *o = target; o != NULL; o = lv_obj_get_parent(o)) {
        if (lv_obj_has_flag(o, UI_FLAG_GESTURE_OWNER)) return;
    }

    if (s_anim_busy) return;
    static uint32_t last_gesture_ms = 0;
    if (lv_tick_elaps(last_gesture_ms) < UI_NAV_GESTURE_COOLDOWN_MS) return;

    const lv_dir_t dir = lv_indev_get_gesture_dir(indev);

    /* 二级页:仅"起点在左边缘的右滑"=返回;其余方向不消费（页面控件优先） */
    if (s_sec_scr != NULL) {
        if (dir == LV_DIR_RIGHT && s_press_start_x >= 0 && s_press_start_x <= UI_NAV_EDGE_PX) {
            if (app_ui_nav_pop()) last_gesture_ms = lv_tick_get();
        }
        return;
    }

    switch (dir) {
    case LV_DIR_LEFT:                                   /* 左滑 → 下一页,新屏从右滑入 */
        if (s_cur + 1 < s_count) {
            nav_load(s_cur + 1, LV_SCREEN_LOAD_ANIM_MOVE_LEFT, UI_NAV_ANIM_MS);
            last_gesture_ms = lv_tick_get();
        }
        break;
    case LV_DIR_RIGHT:                                  /* 右滑 → 上一页,新屏从左滑入 */
        if (s_cur > 0) {
            nav_load(s_cur - 1, LV_SCREEN_LOAD_ANIM_MOVE_RIGHT, UI_NAV_ANIM_MS);
            last_gesture_ms = lv_tick_get();
        }
        break;
    default:                                            /* 上下滑:转发给页面注册的回调 */
        if (s_vertical_cb) s_vertical_cb(dir, s_press_start_x);
        break;
    }
}

void app_ui_nav_set_vertical_cb(void (*cb)(lv_dir_t dir, int32_t start_x))
{
    s_vertical_cb = cb;
}

/* ------------------------------------------------------------------ */
/* 页点指示器：top layer 底部居中（非 clickable → 不挡页面触摸）          */
/* 3s 无操作自动淡出,触摸淡入（2026-11-19）;二级页期间隐藏               */
/* ------------------------------------------------------------------ */
static void dots_opa_cb(void *obj, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)v, 0);
}

static void dots_hidden_cb(lv_anim_t *a)
{
    lv_obj_add_flag((lv_obj_t *)a->var, LV_OBJ_FLAG_HIDDEN);
}

static void dots_show(void)
{
    s_touch_ms = lv_tick_get();           /* 显示即重置 3s 计时 */
    if (s_dots_shown) return;
    s_dots_shown = true;
    lv_obj_clear_flag(s_dots_cont, LV_OBJ_FLAG_HIDDEN);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_dots_cont);
    lv_anim_set_exec_cb(&a, dots_opa_cb);
    lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_duration(&a, UI_DOTS_FADE_MS);
    lv_anim_start(&a);
}

static void dots_hide(void)
{
    if (!s_dots_shown) return;
    s_dots_shown = false;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_dots_cont);
    lv_anim_set_exec_cb(&a, dots_opa_cb);
    lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_duration(&a, UI_DOTS_FADE_MS);
    lv_anim_set_completed_cb(&a, dots_hidden_cb);
    lv_anim_start(&a);
}

/* 500ms 检查一次空闲超时（隐藏延迟精度要求低,不必高频） */
static void dots_idle_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    if (s_dots_shown && lv_tick_elaps(s_touch_ms) >= UI_DOTS_IDLE_MS) {
        dots_hide();
    }
}

/* 页点按当前页数摆:页数变了就重摆（最多 13 个时宽 148px,屏幕 640 宽,居中） */
static void dots_fill(void)
{
    lv_display_t *disp = lv_display_get_default();
    const int32_t w = lv_display_get_horizontal_resolution(disp);
    const int32_t h = lv_display_get_vertical_resolution(disp);
    const int dot = 4, gap = 8;
    const int total = s_count * dot + (s_count - 1) * gap;

    if (s_count <= 0) return;             /* 还没有页（表是坏的）:什么都不画 */
    if (s_dots_cont == NULL) {
        s_dots_cont = lv_obj_create(lv_layer_top());
        lv_obj_set_style_bg_opa(s_dots_cont, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(s_dots_cont, 0, 0);
        lv_obj_set_style_pad_all(s_dots_cont, 0, 0);
        lv_obj_clear_flag(s_dots_cont, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_timer_create(dots_idle_cb, 500, NULL);
    }
    lv_obj_clean(s_dots_cont);            /* 旧页点全删了重建:个数变了没法逐个改 */
    memset(s_dots, 0, sizeof(s_dots));
    lv_obj_set_size(s_dots_cont, total, dot);
    lv_obj_set_pos(s_dots_cont, (w - total) / 2, h - 12);

    for (int i = 0; i < s_count; i++) {
        lv_obj_t *d = lv_obj_create(s_dots_cont);
        lv_obj_set_size(d, dot, dot);
        lv_obj_set_pos(d, i * (dot + gap), 0);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(d, 0, 0);
        lv_obj_set_style_pad_all(d, 0, 0);
        lv_obj_clear_flag(d, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        s_dots[i] = d;
    }
    s_touch_ms = lv_tick_get();
}

/* ------------------------------------------------------------------ */
/* 占位页工厂                                                           */
/* ------------------------------------------------------------------ */
lv_obj_t *app_ui_nav_placeholder(const char *name, const char *symbol)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG_PAGE), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *icon = lv_label_create(scr);
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(icon, lv_color_hex(COL_BRAND), 0);
    lv_label_set_text(icon, symbol);
    lv_obj_align(icon, LV_ALIGN_CENTER, 0, -16);

    lv_obj_t *label = lv_label_create(scr);
    lv_obj_set_style_text_font(label, &noto_sans_sc_24, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(COL_DIM), 0);
    lv_label_set_text(label, name);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, 36);
    return scr;
}

/* ------------------------------------------------------------------ */
/* 公共接口                                                             */
/* ------------------------------------------------------------------ */
void app_ui_nav_init(const ui_page_def_t *pages, int count, const uint8_t *order, int order_count)
{
    s_pages = pages;
    s_total = (count > UI_PAGE_ID_COUNT) ? UI_PAGE_ID_COUNT : count;

    /* 表里第 i 项的 id 必须等于 i:屏幕按 id 存,顺序表里放的也是 id */
    bool ids_ok = (s_total > 0);
    for (int i = 0; i < s_total && ids_ok; i++) {
        ids_ok = (pages[i].id == i);
        if (ids_ok) s_scr[i] = pages[i].create();
    }
    if (!ids_ok) {
        ESP_LOGE(TAG, "page table broken: entry index must equal its id");
        s_total = 0;
    }

    app_ui_nav_rebuild(order, order_count);   /* 定顺序、建页点（容器和空闲检查定时器在 dots_fill 里建） */

    lv_indev_add_event_cb(bsp_lcd_get_touch_indev(), gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_indev_add_event_cb(bsp_lcd_get_touch_indev(), touch_cb, LV_EVENT_PRESSED, NULL);
    lv_indev_add_event_cb(bsp_lcd_get_touch_indev(), touch_cb, LV_EVENT_RELEASED, NULL);

    ESP_LOGI(TAG, "nav ready: %d pages (table %d), swipe to switch", s_count, s_total);
}

void app_ui_nav_rebuild(const uint8_t *order, int count)
{
    const uint8_t cur_id = (s_cur >= 0) ? s_order[s_cur] : 0;
    int new_pos = -1;
    int n = 0;

    if (s_total == 0) return;
    /* 收新顺序:表里没有的、重复的不要;空顺序不收（至少留主页） */
    for (int i = 0; i < count && n < UI_PAGE_ID_COUNT; i++) {
        const uint8_t id = order[i];
        if (id >= s_total || s_scr[id] == NULL) continue;
        bool dup = false;
        for (int j = 0; j < n; j++) dup = dup || (s_order[j] == id);
        if (dup) continue;
        s_order[n++] = id;
        if (id == cur_id) new_pos = n - 1;
    }
    if (n == 0) return;

    const bool first = (s_cur < 0);
    const bool kept = !first && (new_pos >= 0);   /* 开机第一次 cur_id 取 0 当初值,不算"留着":必须真载入主页
                                                    * （2026-12-25 真机:少了这个 !first,开机后激活屏一直是开机图那屏,
                                                    *   要等第一次滑动才换过来——截图接口拍主页拍到开机图才查出来） */
    if (!kept) {
        /* 当前页被摘掉了（或开机第一次）:先把当前这页收了,无动画切到新顺序的第 0 页 */
        if (!first) {
            if (s_sec_scr != NULL) s_sec_scr = NULL;   /* 它的二级页一并丢掉（脚本页不会有二级页,以防万一） */
            if (s_pages[cur_id].on_hide) s_pages[cur_id].on_hide();
        }
        s_count = n;
        s_cur = 0;
        lv_screen_load_anim(s_scr[s_order[0]], LV_SCREEN_LOAD_ANIM_NONE, 0, 0, false);   /* 首次进入瞬时载入,与开机图衔接 */
        if (s_pages[s_order[0]].on_show) s_pages[s_order[0]].on_show();
    } else {
        s_count = n;
        s_cur = new_pos;
    }

    dots_fill();
    dots_update();
    if (!first) {
        dots_show();
        ESP_LOGI(TAG, "nav rebuilt: %d pages, current %s", s_count, kept ? s_pages[cur_id].name : s_pages[s_order[0]].name);
    }
}

int app_ui_nav_count(void)
{
    return s_count;
}

/* 当前页在顺序里的位置（0 起） */
int app_ui_nav_current(void)
{
    return s_cur;
}

int app_ui_nav_current_id(void)
{
    return (s_cur >= 0 && s_cur < s_count) ? (int)s_order[s_cur] : -1;
}

int app_ui_nav_page_id(int pos)
{
    return (pos >= 0 && pos < s_count) ? (int)s_order[pos] : -1;
}

const char *app_ui_nav_page_name(int pos)
{
    return (pos >= 0 && pos < s_count) ? s_pages[s_order[pos]].name : NULL;
}

void app_ui_nav_goto_id(int page_id, bool animate)
{
    if (s_anim_busy) return;
    const int idx = app_ui_nav_pos_of(page_id);
    if (idx < 0) return;                  /* 这一页现在没排进去 */
    if (idx > s_cur) {
        nav_load(idx, LV_SCREEN_LOAD_ANIM_MOVE_LEFT, animate ? UI_NAV_ANIM_MS : 0);
    } else {
        nav_load(idx, LV_SCREEN_LOAD_ANIM_MOVE_RIGHT, animate ? UI_NAV_ANIM_MS : 0);
    }
}

/* ------------------------------------------------------------------ */
/* 二级页面栈                                                           */
/* ------------------------------------------------------------------ */
static void anim_busy_arm(void)
{
    s_anim_busy = true;
    lv_timer_t *t = lv_timer_create(anim_busy_clear_cb, UI_NAV_ANIM_BUSY_MS, NULL);
    lv_timer_set_repeat_count(t, 1);
}

void app_ui_nav_push(lv_obj_t *scr)
{
    if (scr == NULL || s_sec_scr != NULL || s_anim_busy) return;
    if (s_cur >= 0 && s_pages[s_order[s_cur]].on_hide) s_pages[s_order[s_cur]].on_hide();
    anim_busy_arm();
    lv_screen_load_anim(scr, LV_SCREEN_LOAD_ANIM_MOVE_LEFT, UI_NAV_ANIM_MS, 0, false);
    s_sec_scr = scr;
    dots_hide();                          /* 二级页期间不出页点 */
    ESP_LOGI(TAG, "push secondary page");
}

bool app_ui_nav_pop(void)
{
    if (s_sec_scr == NULL || s_anim_busy) return false;
    anim_busy_arm();
    lv_screen_load_anim(s_scr[s_order[s_cur]], LV_SCREEN_LOAD_ANIM_MOVE_RIGHT, UI_NAV_ANIM_MS, 0, false);
    s_sec_scr = NULL;
    if (s_pages[s_order[s_cur]].on_show) s_pages[s_order[s_cur]].on_show();
    dots_show();                          /* 回一级页点亮 3s */
    ESP_LOGI(TAG, "pop back to: %s", s_pages[s_order[s_cur]].name);
    return true;
}

bool app_ui_nav_is_secondary(void)
{
    return s_sec_scr != NULL;
}
