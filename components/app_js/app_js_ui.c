/* app_js_ui — 原生接口 ui.*:JS 只往队列里写"要做什么",LVGL 定时器在显示任务里按帧应用
 * （2026-12-22;为什么不能让 JS 任务自己拿 LVGL 锁见 PROJECT_MEMORY #102）
 *
 *   2026-12-23 起脚本有了正式的地盘:天气页（app_ui 的 app_ui_js_host;同日第三版起是整页 640×172,
 *   页面上没有 C 画的标题）。
 *   原先是 top layer 上一块默认隐藏的容器,只够做验证。
 *
 *   ui.label({x, y, text, font, color, hidden}) → id    文字,中文可用
 *   ui.icon({x, y, name, size, color, hidden}) → id     图标,名字见 k_icons
 *   ui.rect({x, y, w, h, color, hidden}) → id           色块（分隔线、底条）
 *   ui.set_text(id, text) → bool
 *   ui.set_icon(id, name) → bool
 *   ui.set_pos(id, x, y) → bool
 *   ui.set_color(id, color) → bool
 *   ui.show(id) / ui.hide(id) → bool                    单个控件显示 / 隐藏
 *   ui.del(id) → bool
 *   ui.width / ui.height                                内容区尺寸（640 / 172）,排版用
 *
 * 入队即返回,不等界面;队列满了这次操作丢弃（建控件的那三个抛异常并收回句柄,其余返回 false）。
 * 坐标 = 内容区自己的坐标,左上角 (0,0);越出内容区的部分被裁掉。
 * 文字经队列的 128 字节字段传给显示任务,超过 127 字节截断——按 UTF-8 字符边界截,不会截出半个字。
 * 字号只能从编进固件的字库里挑:文字 16 / 24 / 64px（64px 只有数字和 : % - +）,图标 16 / 24 / 48px。
 * 颜色写 0xRRGGBB 的数字,或写调色板名字（k_colors,同 ui_style.h）。
 * 护栏:最多 UI_MAX_OBJS 个控件,句柄可回收复用;所有控件都不响应点击。
 * 脚本顶层抛异常时,核心调 app_js_ui_notice() 在内容区中间放一行提示。 */

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#include "quickjs.h"
#include "bsp_lcd.h"
#include "app_ui.h"
#include "ui_style.h"

#include "app_js_internal.h"

#define UIQ_LEN          256
#define UIQ_TEXT_BYTES   128
#define UIQ_FLUSH_MS     33           /* 约每帧应用一次 */
#define UI_MAX_OBJS      48

#define UIOP_LABEL       1
#define UIOP_ICON        2
#define UIOP_RECT        3
#define UIOP_SET_TEXT    4
#define UIOP_SET_POS     5
#define UIOP_SET_COLOR   6
#define UIOP_DEL         7
#define UIOP_SHOW        8
#define UIOP_HIDE        9
#define UIOP_NOTICE      10           /* 脚本没跑起来:内容区中间放一行提示（核心调,不占句柄） */

#define COUNT_OF(a)      (sizeof(a) / sizeof((a)[0]))

typedef struct {
    uint8_t kind;
    uint8_t font;      /* 字号 px:label 记 16/24/64,icon 记 16/24/48 */
    uint8_t hidden;    /* 建完先隐藏 */
    int16_t id;
    int16_t x, y;
    int16_t w, h;      /* 只有色块用 */
    uint32_t color;    /* 0xRRGGBB */
    char text[UIQ_TEXT_BYTES];
} ui_op_t;

static const char *TAG = "app_js_ui";

/* 字号 → 字库:界面只能用编进固件的这几套（都在 app_ui） */
static const struct { uint8_t px; const lv_font_t *font; } k_text_fonts[] = {
    { 16, &noto_sans_sc_16 }, { 24, &noto_sans_sc_24 }, { 64, &noto_num_64 },
};
static const struct { uint8_t px; const lv_font_t *font; } k_icon_fonts[] = {
    { 16, &ll_icon_16 }, { 24, &ll_icon_24 }, { 48, &ll_icon_48 },
};

/* 调色板:名字与色值同 ui_style.h */
static const struct { const char *name; uint32_t rgb; } k_colors[] = {
    { "bg", UI_COL_BG },     { "panel", UI_COL_PANEL }, { "fg", UI_COL_FG },
    { "dim", UI_COL_DIM },   { "weak", UI_COL_WEAK },   { "brand", UI_COL_BRAND },
    { "sky", UI_COL_SKY },   { "green", UI_COL_GREEN }, { "orange", UI_COL_ORANGE },
    { "red", UI_COL_RED },
};

/* 图标名 → 码位。字形取自 LVGL 自带的 FontAwesome 5（天气类 26 个）;
 * 每个码位对应什么长相用 tools/fonts/glyph_preview.py 逐个看过（2026-12-23） */
static const struct { const char *name; uint32_t cp; } k_icons[] = {
    { "sun", 0xF185 },                  { "moon", 0xF186 },
    { "cloud-sun", 0xF6C4 },            { "cloud", 0xF0C2 },
    { "cloud-rain", 0xF73D },           { "cloud-showers-heavy", 0xF740 },
    { "cloud-sun-rain", 0xF743 },       { "cloud-hail", 0xF73B },
    { "snowflake", 0xF2DC },            { "smog", 0xF75F },
    { "bolt", 0xF0E7 },                 { "wind", 0xF72E },
    { "droplet", 0xF043 },              { "umbrella", 0xF0E9 },
    { "thermometer", 0xF2C9 },          { "temperature-high", 0xF769 },
    { "temperature-low", 0xF76B },      { "map-marker", 0xF3C5 },
    { "location-arrow", 0xF124 },       { "rainbow", 0xF75B },
    { "meteor", 0xF753 },               { "water", 0xF773 },
    { "fire", 0xF06D },                 { "icicles", 0xF7AD },
    { "clock", 0xF017 },                { "warning", 0xF071 },
};

static ui_op_t *s_q;
static volatile int s_head;          /* 消费者读（显示任务） */
static volatile int s_tail;          /* 生产者写（js 任务） */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static lv_obj_t *s_root;
static lv_obj_t *s_notice;                      /* 脚本没跑起来时的提示行（只有显示任务改） */
static lv_obj_t *s_objs[UI_MAX_OBJS];           /* 只有显示任务改 */
static uint8_t s_kind[UI_MAX_OBJS];             /* 每个句柄上放的是什么（只有显示任务改） */
static uint8_t s_alloc[UI_MAX_OBJS];            /* 只有 js 任务改:句柄是否已分配出去 */

/* ====================== 小工具 ====================== */

/* 按字符边界截断的拷贝（cap 含结尾的 NUL）。直接按字节截会把多字节字符截成半个,
 * label 上就是一个缺字方框 */
static void utf8_copy(char *dst, size_t cap, const char *src)
{
    size_t n = strlcpy(dst, src, cap);   /* 返回值 = 源串长度 */

    if (n < cap)
        return;
    n = cap - 1;
    while (n > 0 && ((unsigned char)dst[n - 1] & 0xC0) == 0x80)
        n--;                             /* 去掉首字节已被截掉的后续字节 */
    if (n > 0 && ((unsigned char)dst[n - 1] & 0xC0) == 0xC0)
        n--;                             /* 去掉后续字节已被截掉的首字节 */
    dst[n] = '\0';
}

/* 图标码位都在 U+F000..U+F8FF,UTF-8 固定 3 字节 */
static void utf8_put(char *dst, uint32_t cp)
{
    dst[0] = (char)(0xE0 | (cp >> 12));
    dst[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    dst[2] = (char)(0x80 | (cp & 0x3F));
    dst[3] = '\0';
}

static bool font_known(bool icon, int32_t px)
{
    size_t i, n = icon ? COUNT_OF(k_icon_fonts) : COUNT_OF(k_text_fonts);

    for (i = 0; i < n; i++) {
        if (icon ? (k_icon_fonts[i].px == px) : (k_text_fonts[i].px == px))
            return true;
    }
    return false;
}

static const lv_font_t *font_find(bool icon, int32_t px)
{
    size_t i, n = icon ? COUNT_OF(k_icon_fonts) : COUNT_OF(k_text_fonts);

    for (i = 0; i < n; i++) {
        if (icon ? (k_icon_fonts[i].px == px) : (k_text_fonts[i].px == px))
            return icon ? k_icon_fonts[i].font : k_text_fonts[i].font;
    }
    return icon ? &ll_icon_24 : &noto_sans_sc_24;   /* 不在表里（不该发生）:给默认字号,不让显示任务停摆 */
}

static int icon_find(const char *name)
{
    size_t i;

    for (i = 0; i < COUNT_OF(k_icons); i++) {
        if (strcmp(name, k_icons[i].name) == 0)
            return (int)i;
    }
    return -1;
}

static const char *op_name(uint8_t kind)
{
    switch (kind) {
    case UIOP_LABEL: return "label";
    case UIOP_ICON:  return "icon";
    case UIOP_RECT:  return "rect";
    default:         return "?";
    }
}

/* 只在 js 任务里调（ui.* 的原生函数都在那儿）:满了丢这一条并告警 */
static bool uiq_push(const ui_op_t *op)
{
    int next;
    bool ok;

    taskENTER_CRITICAL(&s_mux);
    next = (s_tail + 1) % UIQ_LEN;
    if (next == s_head) {
        ok = false;   /* 满了:出了临界区再打日志 */
    } else {
        s_q[s_tail] = *op;
        s_tail = next;
        ok = true;
    }
    taskEXIT_CRITICAL(&s_mux);
    if (!ok)
        ESP_LOGW(TAG, "ui queue full, operation dropped");
    return ok;
}

/* ====================== 显示任务这一侧 ====================== */

static void obj_set_color(int slot, lv_obj_t *obj, uint32_t color)
{
    if (s_kind[slot] == UIOP_RECT)
        lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    else
        lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
}

static void obj_create(const ui_op_t *op)
{
    lv_obj_t *obj;

    if (op->kind == UIOP_RECT) {
        obj = lv_obj_create(s_root);
        lv_obj_set_size(obj, op->w, op->h);
        lv_obj_set_style_bg_color(obj, lv_color_hex(op->color), 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(obj, 0, 0);
        lv_obj_set_style_radius(obj, 0, 0);
        lv_obj_set_style_pad_all(obj, 0, 0);
        lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    } else {
        /* 文字和图标都是 label:图标 = 用图标字库的 label,内容是那一个码位 */
        obj = lv_label_create(s_root);
        lv_obj_set_style_text_font(obj, font_find(op->kind == UIOP_ICON, op->font), 0);
        lv_obj_set_style_text_color(obj, lv_color_hex(op->color), 0);
        lv_label_set_text(obj, op->text);
    }
    lv_obj_set_pos(obj, op->x, op->y);
    if (op->hidden)
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    s_objs[op->id] = obj;
    s_kind[op->id] = op->kind;
}

static void notice_show(const char *text)
{
    if (s_root == NULL)
        return;
    if (s_notice == NULL) {
        s_notice = lv_label_create(s_root);
        lv_obj_set_style_text_font(s_notice, &noto_sans_sc_16, 0);
        lv_obj_set_style_text_color(s_notice, lv_color_hex(UI_COL_WEAK), 0);
        lv_obj_align(s_notice, LV_ALIGN_CENTER, 0, 0);
    }
    lv_label_set_text(s_notice, text);
}

/* LVGL 定时器回调:在显示任务里跑,不需要再拿锁 */
static void uiq_flush_cb(lv_timer_t *timer)
{
    ui_op_t op;
    lv_obj_t *obj;

    (void)timer;
    if (s_q == NULL)
        return;
    for (;;) {
        taskENTER_CRITICAL(&s_mux);
        if (s_head == s_tail) {
            taskEXIT_CRITICAL(&s_mux);
            break;
        }
        op = s_q[s_head];
        s_head = (s_head + 1) % UIQ_LEN;
        taskEXIT_CRITICAL(&s_mux);

        obj = (op.id >= 0 && op.id < UI_MAX_OBJS) ? s_objs[op.id] : NULL;
        switch (op.kind) {
        case UIOP_LABEL:
        case UIOP_ICON:
        case UIOP_RECT:
            if (op.id < 0 || op.id >= UI_MAX_OBJS || s_root == NULL)
                break;
            if (obj == NULL) {
                obj_create(&op);
            } else {   /* 这个句柄上已经有控件（不该发生）:按已有控件更新一遍 */
                lv_obj_set_pos(obj, op.x, op.y);
                if (op.kind == UIOP_RECT)
                    lv_obj_set_size(obj, op.w, op.h);
                else
                    lv_label_set_text(obj, op.text);
                obj_set_color(op.id, obj, op.color);
            }
            break;
        case UIOP_SET_TEXT:
            if (obj != NULL)
                lv_label_set_text(obj, op.text);
            break;
        case UIOP_SET_POS:
            if (obj != NULL)
                lv_obj_set_pos(obj, op.x, op.y);
            break;
        case UIOP_SET_COLOR:
            if (obj != NULL)
                obj_set_color(op.id, obj, op.color);
            break;
        case UIOP_DEL:
            if (obj != NULL) {
                lv_obj_delete(obj);
                s_objs[op.id] = NULL;
            }
            break;
        case UIOP_SHOW:
            if (obj != NULL)
                lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
            break;
        case UIOP_HIDE:
            if (obj != NULL)
                lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
            break;
        case UIOP_NOTICE:
            notice_show(op.text);
            break;
        default:
            break;
        }
    }
}

/* ====================== JS 侧的入口:只做参数检查和入队 ====================== */

/* 读选项里的整数（没写时保持 *out 不动）;越界截到 int16 */
static bool opt_i16(JSContext *ctx, JSValueConst obj, const char *name, int16_t *out)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, name);
    int32_t n = 0;
    bool ok = true;

    if (!JS_IsUndefined(v)) {
        ok = (JS_ToInt32(ctx, &n, v) == 0);
        if (ok)
            *out = (int16_t)((n < -32768) ? -32768 : ((n > 32767) ? 32767 : n));
    }
    JS_FreeValue(ctx, v);
    return ok;
}

static void opt_hidden(JSContext *ctx, JSValueConst obj, bool *out)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, "hidden");

    if (!JS_IsUndefined(v))
        *out = JS_ToBool(ctx, v);
    JS_FreeValue(ctx, v);
}

/* 颜色值:数字 0xRRGGBB 或调色板名字。不认识的名字抛异常、返回 false */
static bool value_color(JSContext *ctx, JSValueConst val, const char *what, uint32_t *out)
{
    int32_t n = 0;

    if (JS_IsString(val)) {
        const char *s = JS_ToCStringLen2(ctx, NULL, val, 0);
        size_t i;
        bool ok = false;

        for (i = 0; s != NULL && i < COUNT_OF(k_colors); i++) {
            if (strcmp(s, k_colors[i].name) == 0) {
                *out = k_colors[i].rgb;
                ok = true;
                break;
            }
        }
        if (!ok && s != NULL)
            JS_ThrowTypeError(ctx, "ui.%s: unknown color name '%s'", what, s);
        JS_FreeCString(ctx, s);
        return ok;
    }
    /* 数字（负数也收:0xF06464 这样的字面量按 int32 传过来是负的） */
    if (JS_ToInt32(ctx, &n, val) != 0)
        return false;   /* 转换时抛的异常原样交回脚本,别吞掉 */
    *out = (uint32_t)n & 0xFFFFFF;
    return true;
}

/* 选项里的 color（没写时保持默认） */
static bool opt_color(JSContext *ctx, JSValueConst obj, const char *what, uint32_t *out)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, "color");
    bool ok = true;

    if (!JS_IsUndefined(v))
        ok = value_color(ctx, v, what, out);
    JS_FreeValue(ctx, v);
    return ok;
}

/* 字号选项:label 叫 font、icon 叫 size;没写按 24。字库里没有的字号抛异常 */
static bool opt_px(JSContext *ctx, JSValueConst obj, const char *what, bool icon, uint8_t *out)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, icon ? "size" : "font");
    int32_t n = 24;
    bool ok = true;

    if (!JS_IsUndefined(v)) {
        ok = (JS_ToInt32(ctx, &n, v) == 0);
        if (ok && !font_known(icon, n)) {
            JS_ThrowTypeError(ctx, "ui.%s: %s must be %s", what, icon ? "size" : "font",
                              icon ? "16, 24 or 48" : "16, 24 or 64");
            ok = false;
        }
    }
    JS_FreeValue(ctx, v);
    if (ok)
        *out = (uint8_t)n;
    return ok;
}

/* 取合法句柄:不在范围里或没分配 → 抛异常、返回 false */
static bool id_check(JSContext *ctx, int argc, JSValueConst *argv, const char *what, int32_t *id)
{
    if (argc < 1 || JS_ToInt32(ctx, id, argv[0]) != 0 || *id < 0 || *id >= UI_MAX_OBJS || !s_alloc[*id]) {
        JS_ThrowTypeError(ctx, "ui.%s: bad id", what);
        return false;
    }
    return true;
}

/* ui.label / ui.icon / ui.rect 共用:解析参数 → 分配句柄 → 入队。
 * 任何一步不成都抛异常,不留半成品 */
static JSValue obj_new(JSContext *ctx, int argc, JSValueConst *argv, uint8_t kind)
{
    const char *what = op_name(kind);
    ui_op_t op;
    bool hidden = false;
    JSValue v;
    bool ok;
    int slot;

    if (argc < 1 || !JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "ui.%s: expected an object like {x, y, …}", what);

    memset(&op, 0, sizeof(op));
    op.kind = kind;
    op.font = 24;
    op.color = UI_COL_FG;

    ok = opt_i16(ctx, argv[0], "x", &op.x) && opt_i16(ctx, argv[0], "y", &op.y) &&
         opt_color(ctx, argv[0], what, &op.color) &&
         opt_px(ctx, argv[0], what, kind == UIOP_ICON, &op.font);
    if (!ok)
        return JS_EXCEPTION;   /* 取属性 / 转数字时抛的异常原样交回脚本,别吞掉 */
    opt_hidden(ctx, argv[0], &hidden);
    op.hidden = hidden;

    if (kind == UIOP_RECT) {
        ok = opt_i16(ctx, argv[0], "w", &op.w) && opt_i16(ctx, argv[0], "h", &op.h);
        if (!ok)
            return JS_EXCEPTION;
        if (op.w < 1 || op.h < 1)
            return JS_ThrowTypeError(ctx, "ui.rect: w and h must be at least 1");
    } else {
        /* 只有 JS_ToCStringLen2 的返回值才能交给 JS_FreeCString */
        v = JS_GetPropertyStr(ctx, argv[0], kind == UIOP_ICON ? "name" : "text");
        const bool missing = JS_IsUndefined(v);   /* 没写:label 当空串,icon 当不认识的名字 */
        const char *s = missing ? NULL : JS_ToCStringLen2(ctx, NULL, v, 0);
        JS_FreeValue(ctx, v);
        if (s == NULL && !missing)
            return JS_EXCEPTION;
        if (kind == UIOP_ICON) {
            const int i = s ? icon_find(s) : -1;

            if (i < 0) {
                JS_ThrowTypeError(ctx, "ui.icon: unknown icon name '%s'", s ? s : "");
                JS_FreeCString(ctx, s);
                return JS_EXCEPTION;
            }
            utf8_put(op.text, k_icons[i].cp);
        } else {
            utf8_copy(op.text, sizeof(op.text), s ? s : "");
        }
        JS_FreeCString(ctx, s);
    }

    for (slot = 0; slot < UI_MAX_OBJS; slot++) {
        if (!s_alloc[slot])
            break;
    }
    if (s_q == NULL || slot >= UI_MAX_OBJS)
        return JS_ThrowInternalError(ctx, "ui.%s: no room (%d objects max)", what, UI_MAX_OBJS);

    op.id = (int16_t)slot;
    s_alloc[slot] = 1;
    if (!uiq_push(&op)) {
        s_alloc[slot] = 0;
        return JS_ThrowInternalError(ctx, "ui.%s: queue full", what);
    }
    return JS_NewInt32(ctx, slot);
}

static JSValue ui_label(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    return obj_new(ctx, argc, argv, UIOP_LABEL);
}

static JSValue ui_icon(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    return obj_new(ctx, argc, argv, UIOP_ICON);
}

static JSValue ui_rect(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    return obj_new(ctx, argc, argv, UIOP_RECT);
}

/* ui.set_text(id, text) 与 ui.set_icon(id, name):对显示任务是同一个"改 label 文字" */
static JSValue obj_set_text(JSContext *ctx, int argc, JSValueConst *argv, bool icon)
{
    const char *what = icon ? "set_icon" : "set_text";
    ui_op_t op;
    const char *s;
    int32_t id = -1;

    if (!id_check(ctx, argc, argv, what, &id))
        return JS_EXCEPTION;
    if (argc < 2)
        return JS_ThrowTypeError(ctx, "ui.%s(id, %s)", what, icon ? "name" : "text");
    s = JS_ToCStringLen2(ctx, NULL, argv[1], 0);
    if (s == NULL)
        return JS_EXCEPTION;
    memset(&op, 0, sizeof(op));
    op.kind = UIOP_SET_TEXT;
    op.id = (int16_t)id;
    if (icon) {
        const int i = icon_find(s);

        if (i < 0) {
            JS_ThrowTypeError(ctx, "ui.set_icon: unknown icon name '%s'", s);
            JS_FreeCString(ctx, s);
            return JS_EXCEPTION;
        }
        utf8_put(op.text, k_icons[i].cp);
    } else {
        utf8_copy(op.text, sizeof(op.text), s);
    }
    JS_FreeCString(ctx, s);
    return JS_NewBool(ctx, uiq_push(&op));
}

static JSValue ui_set_text(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    return obj_set_text(ctx, argc, argv, false);
}

static JSValue ui_set_icon(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    return obj_set_text(ctx, argc, argv, true);
}

static JSValue ui_set_pos(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    ui_op_t op;
    int32_t id = -1, x = 0, y = 0;

    (void)this_val;
    if (!id_check(ctx, argc, argv, "set_pos", &id))
        return JS_EXCEPTION;
    if (argc < 3 || JS_ToInt32(ctx, &x, argv[1]) != 0 || JS_ToInt32(ctx, &y, argv[2]) != 0)
        return JS_ThrowTypeError(ctx, "ui.set_pos(id, x, y): bad arguments");
    memset(&op, 0, sizeof(op));
    op.kind = UIOP_SET_POS;
    op.id = (int16_t)id;
    op.x = (int16_t)x;
    op.y = (int16_t)y;
    return JS_NewBool(ctx, uiq_push(&op));
}

static JSValue ui_set_color(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    ui_op_t op;
    int32_t id = -1;

    (void)this_val;
    if (!id_check(ctx, argc, argv, "set_color", &id))
        return JS_EXCEPTION;
    if (argc < 2)
        return JS_ThrowTypeError(ctx, "ui.set_color(id, color)");
    memset(&op, 0, sizeof(op));
    op.kind = UIOP_SET_COLOR;
    op.id = (int16_t)id;
    if (!value_color(ctx, argv[1], "set_color", &op.color))
        return JS_EXCEPTION;
    return JS_NewBool(ctx, uiq_push(&op));
}

static JSValue obj_flag(JSContext *ctx, int argc, JSValueConst *argv, uint8_t kind)
{
    ui_op_t op;
    int32_t id = -1;

    if (!id_check(ctx, argc, argv, kind == UIOP_SHOW ? "show" : "hide", &id))
        return JS_EXCEPTION;
    memset(&op, 0, sizeof(op));
    op.kind = kind;
    op.id = (int16_t)id;
    return JS_NewBool(ctx, uiq_push(&op));
}

static JSValue ui_show(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    return obj_flag(ctx, argc, argv, UIOP_SHOW);
}

static JSValue ui_hide(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    return obj_flag(ctx, argc, argv, UIOP_HIDE);
}

static JSValue ui_del(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    ui_op_t op;
    int32_t id = -1;

    (void)this_val;
    if (!id_check(ctx, argc, argv, "del", &id))
        return JS_EXCEPTION;
    memset(&op, 0, sizeof(op));
    op.kind = UIOP_DEL;
    op.id = (int16_t)id;
    s_alloc[id] = 0;   /* 句柄立刻作废;显示任务按顺序处理,先删后建不串 */
    return JS_NewBool(ctx, uiq_push(&op));
}

bool app_js_ui_register(JSContext *ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue obj = JS_NewObject(ctx);

    JS_SetPropertyStr(ctx, obj, "label", JS_NewCFunction(ctx, ui_label, "label", 1));
    JS_SetPropertyStr(ctx, obj, "icon", JS_NewCFunction(ctx, ui_icon, "icon", 1));
    JS_SetPropertyStr(ctx, obj, "rect", JS_NewCFunction(ctx, ui_rect, "rect", 1));
    JS_SetPropertyStr(ctx, obj, "set_text", JS_NewCFunction(ctx, ui_set_text, "set_text", 2));
    JS_SetPropertyStr(ctx, obj, "set_icon", JS_NewCFunction(ctx, ui_set_icon, "set_icon", 2));
    JS_SetPropertyStr(ctx, obj, "set_pos", JS_NewCFunction(ctx, ui_set_pos, "set_pos", 3));
    JS_SetPropertyStr(ctx, obj, "set_color", JS_NewCFunction(ctx, ui_set_color, "set_color", 2));
    JS_SetPropertyStr(ctx, obj, "show", JS_NewCFunction(ctx, ui_show, "show", 1));
    JS_SetPropertyStr(ctx, obj, "hide", JS_NewCFunction(ctx, ui_hide, "hide", 1));
    JS_SetPropertyStr(ctx, obj, "del", JS_NewCFunction(ctx, ui_del, "del", 1));
    JS_SetPropertyStr(ctx, obj, "width", JS_NewInt32(ctx, APP_UI_JS_HOST_W));
    JS_SetPropertyStr(ctx, obj, "height", JS_NewInt32(ctx, APP_UI_JS_HOST_H));
    JS_SetPropertyStr(ctx, global, "ui", obj);
    JS_FreeValue(ctx, global);
    return true;
}

/* 脚本没跑起来时在内容区中间放一行提示（js 任务里调,顶层代码抛异常时由核心调） */
void app_js_ui_notice(const char *text)
{
    ui_op_t op;

    if (s_q == NULL)
        return;
    memset(&op, 0, sizeof(op));
    op.kind = UIOP_NOTICE;
    strlcpy(op.text, text, sizeof(op.text));
    uiq_push(&op);
}

esp_err_t app_js_ui_start(void)
{
    lv_obj_t *host;

    if (s_q == NULL)
        s_q = heap_caps_calloc(UIQ_LEN, sizeof(ui_op_t), MALLOC_CAP_SPIRAM);
    if (s_q == NULL)
        return ESP_ERR_NO_MEM;

    /* 脚本的根容器挂在天气页的内容区里（须持 LVGL 锁）;界面还没建 = 调用顺序错了 */
    if (!bsp_lcd_lock(200))
        return ESP_ERR_TIMEOUT;
    host = app_ui_js_host();
    if (host == NULL) {
        bsp_lcd_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    s_root = lv_obj_create(host);
    lv_obj_set_size(s_root, lv_pct(100), lv_pct(100));
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_root, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(s_root, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_root, 0, LV_PART_MAIN);
    /* 不可点、不可滚:停在本页时横滑翻页照常,脚本放的控件不截触摸 */
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    if (lv_timer_create(uiq_flush_cb, UIQ_FLUSH_MS, NULL) == NULL) {
        bsp_lcd_unlock();
        return ESP_ERR_NO_MEM;   /* 没有这个定时器,队列永远没人应用 */
    }
    bsp_lcd_unlock();
    return ESP_OK;
}
