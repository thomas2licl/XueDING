/* app_js_ui — 原生接口 ui.*:JS 只往队列里写"要做什么",LVGL 定时器在显示任务里按帧应用
 * （2026-12-22;为什么不能让 JS 任务自己拿 LVGL 锁见 PROJECT_MEMORY #102）
 *
 *   ui.label({x, y, text}) → id      在 JS 的容器里建一个 label
 *   ui.set_text(id, text) → bool
 *   ui.set_pos(id, x, y) → bool
 *   ui.del(id) → bool
 *   ui.show() / ui.hide()            显示 / 隐藏 JS 的整块容器（挂在 top layer,开机默认隐藏）
 * 入队即返回,不等界面;队列满了这次操作丢弃（ui.label 抛异常,其余返回 false）。
 * 文字经 48 字节的队列字段传给显示任务,超过 47 字节截断。
 * 约束（V1）:只有 label、用默认字体（ASCII）;中文字体、更多控件、挂到哪个页面 = 待定,
 * 见 设计/JS运行时与脚本接口.md。 */

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#include "quickjs.h"
#include "bsp_lcd.h"

#include "app_js_internal.h"

#define UIQ_LEN          256
#define UIQ_TEXT_BYTES   48
#define UIQ_FLUSH_MS     33           /* 约每帧应用一次 */
#define UI_MAX_OBJS      24
#define UIOP_LABEL       1
#define UIOP_SET_TEXT    2
#define UIOP_SET_POS     3
#define UIOP_DEL         4
#define UIOP_SHOW        5
#define UIOP_HIDE        6

typedef struct {
    uint8_t kind;
    int16_t id;
    int16_t x, y;
    char text[UIQ_TEXT_BYTES];
} ui_op_t;

static const char *TAG = "app_js_ui";

static ui_op_t *s_q;
static volatile int s_head;          /* 消费者读（显示任务） */
static volatile int s_tail;          /* 生产者写（js 任务） */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static lv_obj_t *s_root;
static lv_obj_t *s_objs[UI_MAX_OBJS];   /* 只有显示任务改 */
static uint8_t s_alloc[UI_MAX_OBJS];    /* 只有 js 任务改:句柄是否已分配出去 */

/* 只在 js 任务里调（console / ui.* 的原生函数都在那儿）:满了丢这一条并告警 */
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
            if (op.id < 0 || op.id >= UI_MAX_OBJS || s_root == NULL)
                break;
            if (obj == NULL) {
                obj = lv_label_create(s_root);
                s_objs[op.id] = obj;
            }
            lv_obj_set_pos(obj, op.x, op.y);
            lv_label_set_text(obj, op.text);
            break;
        case UIOP_SET_TEXT:
            if (obj != NULL)
                lv_label_set_text(obj, op.text);
            break;
        case UIOP_SET_POS:
            if (obj != NULL)
                lv_obj_set_pos(obj, op.x, op.y);
            break;
        case UIOP_DEL:
            if (obj != NULL) {
                lv_obj_delete(obj);
                s_objs[op.id] = NULL;
            }
            break;
        case UIOP_SHOW:
            if (s_root != NULL)
                lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
            break;
        case UIOP_HIDE:
            if (s_root != NULL)
                lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
            break;
        default:
            break;
        }
    }
}

/* ---- JS 侧的入口:只做参数检查和入队 ---- */

static JSValue ui_label(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    ui_op_t op;
    int32_t x = 0, y = 0;
    const char *text = NULL;   /* 只有 JS_ToCStringLen2 的返回值才能交给 JS_FreeCString */
    JSValue v;
    bool bad = false;
    int i;

    (void)this_val;
    if (argc >= 1 && JS_IsObject(argv[0])) {
        v = JS_GetPropertyStr(ctx, argv[0], "x");
        bad = (JS_ToInt32(ctx, &x, v) != 0);
        JS_FreeValue(ctx, v);
        v = JS_GetPropertyStr(ctx, argv[0], "y");
        bad = bad || (JS_ToInt32(ctx, &y, v) != 0);
        JS_FreeValue(ctx, v);
        v = JS_GetPropertyStr(ctx, argv[0], "text");
        text = JS_ToCStringLen2(ctx, NULL, v, 0);
        JS_FreeValue(ctx, v);
        if (bad || text == NULL)
            return JS_EXCEPTION;   /* 取属性 / 转数字时抛的异常原样交回脚本,别吞掉 */
    }
    for (i = 0; i < UI_MAX_OBJS; i++) {
        if (!s_alloc[i])
            break;
    }
    if (s_q == NULL || i >= UI_MAX_OBJS) {
        JS_FreeCString(ctx, text);
        return JS_ThrowInternalError(ctx, "ui.label: no room (%d objects max)", UI_MAX_OBJS);
    }

    memset(&op, 0, sizeof(op));
    op.kind = UIOP_LABEL;
    op.id = (int16_t)i;
    op.x = (int16_t)x;
    op.y = (int16_t)y;
    strlcpy(op.text, text ? text : "", sizeof(op.text));
    JS_FreeCString(ctx, text);

    s_alloc[i] = 1;
    if (!uiq_push(&op)) {
        s_alloc[i] = 0;
        return JS_ThrowInternalError(ctx, "ui.label: queue full");
    }
    return JS_NewInt32(ctx, i);
}

static JSValue ui_set_text(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    ui_op_t op;
    int32_t id = -1;
    const char *text;

    (void)this_val;
    if (argc < 2 || JS_ToInt32(ctx, &id, argv[0]) != 0 || id < 0 || id >= UI_MAX_OBJS || !s_alloc[id])
        return JS_ThrowTypeError(ctx, "ui.set_text(id, text): bad id");
    text = JS_ToCStringLen2(ctx, NULL, argv[1], 0);
    if (text == NULL)
        return JS_EXCEPTION;
    memset(&op, 0, sizeof(op));
    op.kind = UIOP_SET_TEXT;
    op.id = (int16_t)id;
    strlcpy(op.text, text, sizeof(op.text));
    JS_FreeCString(ctx, text);
    return JS_NewBool(ctx, uiq_push(&op));
}

static JSValue ui_set_pos(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    ui_op_t op;
    int32_t id = -1, x = 0, y = 0;

    (void)this_val;
    if (argc < 3 || JS_ToInt32(ctx, &id, argv[0]) != 0 || id < 0 || id >= UI_MAX_OBJS || !s_alloc[id] ||
        JS_ToInt32(ctx, &x, argv[1]) != 0 || JS_ToInt32(ctx, &y, argv[2]) != 0)
        return JS_ThrowTypeError(ctx, "ui.set_pos(id, x, y): bad arguments");
    memset(&op, 0, sizeof(op));
    op.kind = UIOP_SET_POS;
    op.id = (int16_t)id;
    op.x = (int16_t)x;
    op.y = (int16_t)y;
    return JS_NewBool(ctx, uiq_push(&op));
}

static JSValue ui_del(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    ui_op_t op;
    int32_t id = -1;

    (void)this_val;
    if (argc < 1 || JS_ToInt32(ctx, &id, argv[0]) != 0 || id < 0 || id >= UI_MAX_OBJS || !s_alloc[id])
        return JS_ThrowTypeError(ctx, "ui.del(id): bad id");
    memset(&op, 0, sizeof(op));
    op.kind = UIOP_DEL;
    op.id = (int16_t)id;
    s_alloc[id] = 0;   /* 句柄立刻作废;显示任务按顺序处理,先删后建不串 */
    return JS_NewBool(ctx, uiq_push(&op));
}

static JSValue ui_show(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    ui_op_t op;
    (void)this_val;
    (void)argc;
    (void)argv;
    memset(&op, 0, sizeof(op));
    op.kind = UIOP_SHOW;
    return JS_NewBool(ctx, uiq_push(&op));
}

static JSValue ui_hide(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    ui_op_t op;
    (void)this_val;
    (void)argc;
    (void)argv;
    memset(&op, 0, sizeof(op));
    op.kind = UIOP_HIDE;
    return JS_NewBool(ctx, uiq_push(&op));
}

bool app_js_ui_register(JSContext *ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue obj = JS_NewObject(ctx);

    JS_SetPropertyStr(ctx, obj, "label", JS_NewCFunction(ctx, ui_label, "label", 1));
    JS_SetPropertyStr(ctx, obj, "set_text", JS_NewCFunction(ctx, ui_set_text, "set_text", 2));
    JS_SetPropertyStr(ctx, obj, "set_pos", JS_NewCFunction(ctx, ui_set_pos, "set_pos", 3));
    JS_SetPropertyStr(ctx, obj, "del", JS_NewCFunction(ctx, ui_del, "del", 1));
    JS_SetPropertyStr(ctx, obj, "show", JS_NewCFunction(ctx, ui_show, "show", 0));
    JS_SetPropertyStr(ctx, obj, "hide", JS_NewCFunction(ctx, ui_hide, "hide", 0));
    JS_SetPropertyStr(ctx, global, "ui", obj);
    JS_FreeValue(ctx, global);
    return true;
}

esp_err_t app_js_ui_start(void)
{
    if (s_q == NULL)
        s_q = heap_caps_calloc(UIQ_LEN, sizeof(ui_op_t), MALLOC_CAP_SPIRAM);
    if (s_q == NULL)
        return ESP_ERR_NO_MEM;

    if (!bsp_lcd_lock(200))
        return ESP_ERR_TIMEOUT;
    s_root = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_root, lv_pct(100), lv_pct(100));
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_root, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(s_root, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_root, 0, LV_PART_MAIN);
    /* 不可点、不可滚:显示出来时也不挡底下的界面收触摸 */
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    if (lv_timer_create(uiq_flush_cb, UIQ_FLUSH_MS, NULL) == NULL) {
        bsp_lcd_unlock();
        return ESP_ERR_NO_MEM;   /* 没有这个定时器,队列永远没人应用 */
    }
    bsp_lcd_unlock();
    return ESP_OK;
}
