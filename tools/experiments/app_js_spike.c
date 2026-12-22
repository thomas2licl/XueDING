/* 【已归档,不参与编译】2026-12-22 JS 引擎三步验证用的探针,数据与结论见进度 §6.9 十九。
 * 运行时已由 components/app_js 的正式实现取代;本文件依赖当时的 app_js.h（APP_JS_SPIKE 开关）
 * 与 QuickJS-NG 接口,留档备查。下面是原头注释。 */

/* app_js_spike — JS 引擎验证探针（QuickJS-NG;临时,量完即删;结论记进度 §6.9 十九）
 *
 * 2026-12-22 三步验证:
 *   第 1 步（编译期）flash / 静态内部 RAM 增量、第 2 步（上板）运行期内存 / JSON 解析 / 基准 /
 *   GC / C↔JS ——都已量完（两个候选对比后定了 QuickJS-NG）。
 *   第 3 步（本文件,上板）:最小界面绑定——JS 建控件、改文字,量:
 *     ① C 调一次 JS 函数到底多贵（拆开:每次现查全局函数 vs 提前存好函数值）
 *     ② JS 每秒改 10 个 label 的文字要多久（日常用法）
 *     ③ JS 连续尽快改时每轮多久、界面掉不掉帧（压力上限）
 *   第 3 步先做过"JS 任务直接拿 LVGL 锁改控件"的版本:界面一忙,每次锁交接都让显示任务画满
 *   一帧(40ms),连续改到第 19 轮 JS 就拿不到锁(200ms 超时)。现在这版改成"JS 只入队、
 *   显示任务里按帧统一应用",量同样的三项做对照。
 *
 * 纪律（bsp_task.h / PROJECT_MEMORY #101）:本任务栈在 PSRAM,不得调任何走 flash 驱动的 API;
 * 优先级必须低于全部业务任务（只用别人让出来的 CPU 时间）;本任务不直接调 LVGL。 */

#include <stdbool.h>
#include <stdarg.h>
#include <string.h>
#include <stdio.h>
#include <inttypes.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "quickjs.h"
#include "bsp_task.h"
#include "bsp_lcd.h"

#include "app_js.h"

#if APP_JS_SPIKE

static const char *TAG = "js_spike";

/* ---- 探针参数 ---- */
#define SPIKE_START_DELAY_MS   15000
#define SPIKE_HEAP_LIMIT_BYTES (256 * 1024)  /* 引擎堆上限（JS_SetMemoryLimit）,实际按需增长 */
#define SPIKE_TASK_STACK       (16 * 1024)   /* 第 2 步实测最多用 6.3KB,留两倍余量 */
#define SPIKE_JS_STACK_BYTES   (10 * 1024)   /* JS 调用深度上限,须小于任务栈 */
#define SCRIPT_BYTES           (16 * 1024)
#define PARSE_ROUNDS           20
#define NOOP_ROUNDS            1000
#define UI_LABELS              10
#define UI_SLOW_ROUNDS         6      /* 每秒改一轮 */
#define UI_BURST_ROUNDS        100    /* 连续尽快改 */
#define UI_MAX_OBJS            (UI_LABELS + 4)
#define ENGINE_NAME            "QuickJS-NG (espressif/quickjs-ng 0.14.0)"

/* ====================== 引擎适配:QuickJS-NG ====================== */

typedef struct {
    JSRuntime *rt;
    JSContext *ctx;
} eng_t;

/* 分配器:QuickJS 默认走 malloc——本工程 ≤16KB 的 malloc 落内部 RAM,而它全是小对象,
 * 会把内部 RAM 吃光。这里整体改道 PSRAM。 */
static void *eng_calloc(void *opaque, size_t count, size_t size)
{
    return heap_caps_calloc(count, size, MALLOC_CAP_SPIRAM);
}
static void *eng_malloc(void *opaque, size_t size)
{
    return heap_caps_malloc(size ? size : 1, MALLOC_CAP_SPIRAM);
}
static void eng_free_fn(void *opaque, void *ptr)
{
    heap_caps_free(ptr);
}
static void *eng_realloc(void *opaque, void *ptr, size_t size)
{
    return heap_caps_realloc(ptr, size ? size : 1, MALLOC_CAP_SPIRAM);
}
static size_t eng_usable_size(const void *ptr)
{
    return heap_caps_get_allocated_size((void *)ptr);   /* heap_caps 的声明没带 const */
}
static const JSMallocFunctions s_eng_alloc = {
    eng_calloc, eng_malloc, eng_free_fn, eng_realloc, eng_usable_size,
};

static int eng_interrupt(JSRuntime *rt, void *opaque)
{
    static int64_t s_last_us = 0;
    int64_t now = esp_timer_get_time();
    (void)rt;
    (void)opaque;
    if (now - s_last_us > 100000) {   /* 定期让出:喂看门狗 */
        s_last_us = now;
        vTaskDelay(1);
    }
    return 0;
}

/* ====================== JS → 界面:入队,显示任务里统一应用 ======================
 * JS 任务只往队列里写"要做什么"（不阻塞、不拿 LVGL 锁）;一个 LVGL 定时器在显示任务里
 * 按帧把队列应用掉。单生产者（JS 任务）单消费者（显示任务）环形队列,下标用自旋锁护住。 */

#define UIQ_LEN          512
#define UIQ_TEXT_BYTES   40
#define UIQ_FLUSH_MS     30          /* 约每帧应用一次 */
#define UIQ_CREATE       1
#define UIQ_SET_TEXT     2
#define UIQ_SET_POS      3

typedef struct {
    uint8_t kind;         /* UIQ_CREATE / UIQ_SET_TEXT / UIQ_SET_POS */
    int16_t id;
    int16_t x, y;
    char text[UIQ_TEXT_BYTES];
} uiq_op_t;

static uiq_op_t *s_q;
static volatile int s_q_head;        /* 消费者读 */
static volatile int s_q_tail;        /* 生产者写 */
static portMUX_TYPE s_q_mux = portMUX_INITIALIZER_UNLOCKED;
static int s_q_dropped;
static int s_q_applied;
static lv_timer_t *s_flush_timer;
static lv_obj_t *s_panel;
static lv_obj_t *s_objs[UI_MAX_OBJS];
static int s_obj_count;              /* 已分配出去的句柄数（含队列里还没真正创建的） */

static bool uiq_push(const uiq_op_t *op)
{
    int next;
    bool ok;

    taskENTER_CRITICAL(&s_q_mux);
    next = (s_q_tail + 1) % UIQ_LEN;
    if (next == s_q_head) {
        s_q_dropped++;
        ok = false;
    } else {
        s_q[s_q_tail] = *op;
        s_q_tail = next;
        ok = true;
    }
    taskEXIT_CRITICAL(&s_q_mux);
    return ok;
}

/* LVGL 定时器回调:在显示任务里跑,不需要再拿锁 */
static void uiq_flush_cb(lv_timer_t *timer)
{
    uiq_op_t op;
    lv_obj_t *obj;

    (void)timer;
    if (s_q == NULL)
        return;
    for (;;) {
        taskENTER_CRITICAL(&s_q_mux);
        if (s_q_head == s_q_tail) {
            taskEXIT_CRITICAL(&s_q_mux);
            break;
        }
        op = s_q[s_q_head];
        s_q_head = (s_q_head + 1) % UIQ_LEN;
        taskEXIT_CRITICAL(&s_q_mux);
        s_q_applied++;

        obj = (op.id >= 0 && op.id < UI_MAX_OBJS) ? s_objs[op.id] : NULL;
        switch (op.kind) {
        case UIQ_CREATE:
            if (obj != NULL || s_panel == NULL)
                break;
            obj = lv_label_create(s_panel);
            s_objs[op.id] = obj;
            lv_obj_set_style_text_color(obj, lv_color_white(), LV_PART_MAIN);
            lv_obj_set_pos(obj, op.x, op.y);
            lv_label_set_text(obj, op.text);
            break;
        case UIQ_SET_TEXT:
            if (obj != NULL)
                lv_label_set_text(obj, op.text);
            break;
        case UIQ_SET_POS:
            if (obj != NULL)
                lv_obj_set_pos(obj, op.x, op.y);
            break;
        default:
            break;
        }
    }
}

/* ---- 原生接口 `ui`:JS 调它们只入队 ---- */

static JSValue ui_label(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    uiq_op_t op;
    int32_t x = 0, y = 0;
    const char *text = NULL;   /* 只有 JS_ToCStringLen2 的返回值才能交给 JS_FreeCString */
    JSValue v;

    (void)this_val;
    if (argc >= 1 && JS_IsObject(argv[0])) {
        v = JS_GetPropertyStr(ctx, argv[0], "x");
        JS_ToInt32(ctx, &x, v);
        JS_FreeValue(ctx, v);
        v = JS_GetPropertyStr(ctx, argv[0], "y");
        JS_ToInt32(ctx, &y, v);
        JS_FreeValue(ctx, v);
        v = JS_GetPropertyStr(ctx, argv[0], "text");
        text = JS_ToCStringLen2(ctx, NULL, v, 0);
        JS_FreeValue(ctx, v);
    }
    if (s_q == NULL || s_panel == NULL || s_obj_count >= UI_MAX_OBJS) {
        if (text != NULL)
            JS_FreeCString(ctx, text);
        return JS_ThrowInternalError(ctx, "ui.label: no panel or too many objects");
    }
    memset(&op, 0, sizeof(op));
    op.kind = UIQ_CREATE;
    op.id = (int16_t)s_obj_count;
    op.x = (int16_t)x;
    op.y = (int16_t)y;
    strlcpy(op.text, text ? text : "", sizeof(op.text));
    if (text != NULL)
        JS_FreeCString(ctx, text);
    s_objs[s_obj_count] = NULL;   /* 真正的控件由显示任务创建 */
    s_obj_count++;
    uiq_push(&op);
    return JS_NewInt32(ctx, op.id);
}

static JSValue ui_set_text(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    uiq_op_t op;
    int32_t id = -1;
    const char *text;
    bool ok;

    (void)this_val;
    if (argc < 2 || JS_ToInt32(ctx, &id, argv[0]) != 0 || id < 0 || id >= s_obj_count)
        return JS_ThrowTypeError(ctx, "ui.set_text(id, text): bad id");
    text = JS_ToCStringLen2(ctx, NULL, argv[1], 0);
    if (text == NULL)
        return JS_EXCEPTION;
    memset(&op, 0, sizeof(op));
    op.kind = UIQ_SET_TEXT;
    op.id = (int16_t)id;
    strlcpy(op.text, text, sizeof(op.text));
    JS_FreeCString(ctx, text);
    ok = uiq_push(&op);
    return JS_NewBool(ctx, ok);
}

static JSValue ui_set_pos(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    uiq_op_t op;
    int32_t id = -1, x = 0, y = 0;

    (void)this_val;
    if (argc < 3 || JS_ToInt32(ctx, &id, argv[0]) != 0 || id < 0 || id >= s_obj_count)
        return JS_ThrowTypeError(ctx, "ui.set_pos(id, x, y): bad id");
    JS_ToInt32(ctx, &x, argv[1]);
    JS_ToInt32(ctx, &y, argv[2]);
    memset(&op, 0, sizeof(op));
    op.kind = UIQ_SET_POS;
    op.id = (int16_t)id;
    op.x = (int16_t)x;
    op.y = (int16_t)y;
    return JS_NewBool(ctx, uiq_push(&op));
}

/* JS 的 print → 日志 */
static JSValue js_print(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    int i;
    (void)this_val;
    for (i = 0; i < argc; i++) {
        size_t len;
        const char *s = JS_ToCStringLen2(ctx, &len, argv[i], 0);
        if (s == NULL)
            return JS_EXCEPTION;
        ESP_LOGI(TAG, "[js] %.*s", (int)len, s);
        JS_FreeCString(ctx, s);
    }
    return JS_UNDEFINED;
}

static bool eng_init(eng_t *e)
{
    JSValue global, ui;

    e->rt = JS_NewRuntime2(&s_eng_alloc, NULL);
    if (e->rt == NULL)
        return false;
    /* 默认上限 1MB,远大于任务栈——深递归会在越界检查生效前冲破栈,必须压到任务栈以内 */
    JS_SetMaxStackSize(e->rt, SPIKE_JS_STACK_BYTES);
    JS_SetMemoryLimit(e->rt, SPIKE_HEAP_LIMIT_BYTES);
    JS_SetInterruptHandler(e->rt, eng_interrupt, NULL);
    e->ctx = JS_NewContext(e->rt);
    if (e->ctx == NULL)
        return false;

    /* 运行期注册 C 函数（QuickJS 系的常规绑定方式,无限制） */
    global = JS_GetGlobalObject(e->ctx);
    ui = JS_NewObject(e->ctx);
    JS_SetPropertyStr(e->ctx, ui, "label", JS_NewCFunction(e->ctx, ui_label, "label", 1));
    JS_SetPropertyStr(e->ctx, ui, "set_text", JS_NewCFunction(e->ctx, ui_set_text, "set_text", 2));
    JS_SetPropertyStr(e->ctx, ui, "set_pos", JS_NewCFunction(e->ctx, ui_set_pos, "set_pos", 3));
    JS_SetPropertyStr(e->ctx, global, "ui", ui);
    JS_SetPropertyStr(e->ctx, global, "print", JS_NewCFunction(e->ctx, js_print, "print", 1));
    JS_FreeValue(e->ctx, global);
    return true;
}

static void eng_print_exc(eng_t *e)
{
    JSValue exc = JS_GetException(e->ctx);
    const char *s = JS_ToCStringLen2(e->ctx, NULL, exc, 0);
    ESP_LOGE(TAG, "exception: %s", s ? s : "(null)");
    JS_FreeCString(e->ctx, s);
    JS_FreeValue(e->ctx, exc);
}

static bool eng_eval(eng_t *e, const char *script, size_t len)
{
    JSValue v = JS_Eval(e->ctx, script, len, "<spike>", JS_EVAL_TYPE_GLOBAL);
    if (!JS_IsException(v))
        return true;
    eng_print_exc(e);
    return false;
}

/* 取全局函数的值（QuickJS 引用计数,可长期持有,用完 JS_FreeValue） */
static JSValue eng_get_fn(eng_t *e, const char *fn)
{
    JSValue global = JS_GetGlobalObject(e->ctx);
    JSValue fval = JS_GetPropertyStr(e->ctx, global, fn);
    JS_FreeValue(e->ctx, global);
    return fval;
}

/* 纯调用:函数值已给,不再查全局对象 */
static bool eng_call_fn(eng_t *e, JSValue fn, int argc, const int *args, int32_t *out)
{
    JSValue ret, argv[2];
    int i;

    for (i = 0; i < argc && i < 2; i++)
        argv[i] = JS_NewInt32(e->ctx, args[i]);
    ret = JS_Call(e->ctx, fn, JS_UNDEFINED, argc, argv);
    if (JS_IsException(ret) || JS_ToInt32(e->ctx, out, ret) != 0) {
        eng_print_exc(e);
        JS_FreeValue(e->ctx, ret);
        return false;
    }
    JS_FreeValue(e->ctx, ret);
    return true;
}

/* 每次现查全局函数再调用 */
static bool eng_call_int(eng_t *e, const char *fn, int argc, const int *args, int32_t *out)
{
    JSValue fval = eng_get_fn(e, fn);
    bool ok = eng_call_fn(e, fval, argc, args, out);
    JS_FreeValue(e->ctx, fval);
    return ok;
}

static bool eng_call_str(eng_t *e, const char *fn, char *out, size_t out_cap)
{
    bool ok = false;
    size_t len;
    JSValue fval = eng_get_fn(e, fn);
    JSValue ret = JS_Call(e->ctx, fval, JS_UNDEFINED, 0, NULL);
    const char *s;

    if (JS_IsException(ret)) {
        eng_print_exc(e);
    } else {
        s = JS_ToCStringLen2(e->ctx, &len, ret, 0);
        if (s != NULL) {
            strlcpy(out, s, out_cap);
            ok = true;
            JS_FreeCString(e->ctx, s);
        }
    }
    JS_FreeValue(e->ctx, ret);
    JS_FreeValue(e->ctx, fval);
    return ok;
}

static void eng_free(eng_t *e)
{
    JS_FreeContext(e->ctx);
    JS_FreeRuntime(e->rt);
}

/* ---- 测试面板:盖在 top layer 上的深色底 + 标题,测完整块删掉 ---- */

static bool panel_create(void)
{
    lv_obj_t *title;

    s_q = heap_caps_calloc(UIQ_LEN, sizeof(uiq_op_t), MALLOC_CAP_SPIRAM);
    if (s_q == NULL)
        return false;
    s_q_head = 0;
    s_q_tail = 0;
    s_q_dropped = 0;
    s_q_applied = 0;
    s_obj_count = 0;
    memset(s_objs, 0, sizeof(s_objs));

    if (!bsp_lcd_lock(200)) {
        heap_caps_free(s_q);
        s_q = NULL;
        return false;
    }
    s_panel = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_panel, lv_pct(100), lv_pct(100));
    lv_obj_set_pos(s_panel, 0, 0);
    lv_obj_set_style_bg_color(s_panel, lv_color_hex(0x101820), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_panel, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_panel, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(s_panel, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_panel, 0, LV_PART_MAIN);
    lv_obj_clear_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    title = lv_label_create(s_panel);
    lv_label_set_text(title, "JS UI spike: queued (QuickJS-NG)");
    lv_obj_set_pos(title, 380, 6);
    lv_obj_set_style_text_color(title, lv_color_hex(0x7fd0ff), LV_PART_MAIN);
    s_flush_timer = lv_timer_create(uiq_flush_cb, UIQ_FLUSH_MS, NULL);
    bsp_lcd_unlock();
    return true;
}

static void panel_delete(void)
{
    int tries;

    if (s_panel != NULL) {
        for (tries = 0; tries < 10; tries++) {
            if (bsp_lcd_lock(200)) {
                lv_timer_delete(s_flush_timer);
                lv_obj_delete(s_panel);
                bsp_lcd_unlock();
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }
    s_panel = NULL;
    s_flush_timer = NULL;
    s_obj_count = 0;
    if (s_q != NULL) {
        heap_caps_free(s_q);
        s_q = NULL;
    }
}

/* 读回一个 label 当前显示的文字（拿锁,只在测量点用） */
static void label_peek(int id, char *out, size_t out_cap)
{
    out[0] = '\0';
    if (id < 0 || id >= UI_MAX_OBJS || s_objs[id] == NULL)
        return;
    if (bsp_lcd_lock(200)) {
        strlcpy(out, lv_label_get_text(s_objs[id]), out_cap);
        bsp_lcd_unlock();
    }
}

/* ====================== 测试脚本 ====================== */

typedef struct {
    char *buf;
    size_t cap;
    size_t n;
} sb_t;

static void sb_put(sb_t *sb, const char *s)
{
    while (*s != '\0' && sb->n + 1 < sb->cap)
        sb->buf[sb->n++] = *s++;
}

static void sb_fmt(sb_t *sb, const char *fmt, ...)
{
    va_list ap;
    int r;

    if (sb->n + 1 >= sb->cap)
        return;
    va_start(ap, fmt);
    r = vsnprintf(sb->buf + sb->n, sb->cap - sb->n, fmt, ap);
    va_end(ap);
    if (r > 0)
        sb->n += (size_t)r;   /* 可能超出 cap:超出后后续写入全跳过,收尾时截断 */
}

static void sb_finish(sb_t *sb)
{
    if (sb->n >= sb->cap)
        sb->n = sb->cap - 1;
    sb->buf[sb->n] = '\0';
}

/* 测试用天气 JSON:仿 Open-Meteo forecast 的形状（设计/天气数据源选型.md §5）
 * current + 72 小时逐小时 + 7 天逐日,拼出来约 2.5KB。里面只有双引号,可直接放进 JS 单引号串 */
static void put_weather_json(sb_t *sb)
{
    int i;

    sb_put(sb, "{\"latitude\":39.89455,\"longitude\":116.35983,\"timezone\":\"Asia/Shanghai\",");
    sb_put(sb, "\"current\":{\"time\":\"2026-12-22T09:00\",\"interval\":900,\"temperature_2m\":0.3,");
    sb_put(sb, "\"relative_humidity_2m\":43,\"apparent_temperature\":-5.5,\"weather_code\":0},");
    sb_put(sb, "\"hourly\":{\"time\":[");
    for (i = 0; i < 72; i++)
        sb_fmt(sb, "%s\"2026-12-%02dT%02d:00\"", i ? "," : "", 22 + i / 24, i % 24);
    sb_put(sb, "],\"temperature_2m\":[");
    for (i = 0; i < 72; i++)
        sb_fmt(sb, "%s%d.%d", i ? "," : "", (i * 7) % 9 - 4, (i * 3) % 10);
    sb_put(sb, "],\"precipitation_probability\":[");
    for (i = 0; i < 72; i++)
        sb_fmt(sb, "%s%d", i ? "," : "", (i * 13) % 101);
    sb_put(sb, "],\"weather_code\":[");
    for (i = 0; i < 72; i++)
        sb_fmt(sb, "%s%d", i ? "," : "", i % 5);
    sb_put(sb, "]},\"daily\":{\"time\":[");
    for (i = 0; i < 7; i++)
        sb_fmt(sb, "%s\"2026-12-%02d\"", i ? "," : "", 22 + i);
    sb_put(sb, "],\"weather_code\":[");
    for (i = 0; i < 7; i++)
        sb_fmt(sb, "%s%d", i ? "," : "", i % 5);
    sb_put(sb, "],\"temperature_2m_max\":[");
    for (i = 0; i < 7; i++)
        sb_fmt(sb, "%s%d.%d", i ? "," : "", i % 4, i);
    sb_put(sb, "],\"temperature_2m_min\":[");
    for (i = 0; i < 7; i++)
        sb_fmt(sb, "%s-%d.%d", i ? "," : "", 5 + i % 4, (i * 3) % 10);
    sb_put(sb, "]}}");
}

static const char s_script_body[] =
    "print('hello from js');\n"
    "var g_weather = null;\n"
    "function noop() {}\n"
    "function parseLoop(count) {\n"
    "    var i;\n"
    "    for (i = 0; i < count; i++) { g_weather = JSON.parse(WX_JSON); }\n"
    "    return count;\n"
    "}\n"
    "function weatherSummary() {\n"
    "    var d = g_weather.daily, c = g_weather.current;\n"
    "    return d.time[0] + ' ' + c.temperature_2m + 'C max' + d.temperature_2m_max[0]\n"
    "        + ' min' + d.temperature_2m_min[6] + ' hours' + g_weather.hourly.time.length;\n"
    "}\n"
    "// 界面绑定:ui.label 建控件并返回句柄(按下标 0..9 用),ui.set_text / ui.set_pos 改它\n"
    "function setup() {\n"
    "    var i, id = -1;\n"
    "    for (i = 0; i < 10; i++) { id = ui.label({ x: 12, y: 6 + i * 16, text: 'label ' + i + ' ready' }); }\n"
    "    return id + 1;\n"
    "}\n"
    "function tick(n) {\n"
    "    var i;\n"
    "    for (i = 0; i < 10; i++) { ui.set_text(i, 'tick ' + n + '  label ' + i + '  ' + (n * (i + 1)) % 997); }\n"
    "    ui.set_pos(0, 12 + (n % 4) * 20, 6);\n"
    "    return n;\n"
    "}\n"
    "// 对照:同样拼 10 段文字但不碰界面\n"
    "function tickTextOnly(n) {\n"
    "    var i, s = '';\n"
    "    for (i = 0; i < 10; i++) { s += 'tick ' + n + '  label ' + i + '  ' + (n * (i + 1)) % 997; }\n"
    "    return s.length;\n"
    "}\n";

static void build_script(sb_t *sb)
{
    sb_put(sb, "var WX_JSON = '");
    put_weather_json(sb);
    sb_put(sb, "';\n");
    sb_put(sb, s_script_body);
}

/* ====================== 探针任务 ====================== */

typedef struct {
    uint32_t internal;
    uint32_t psram;
} heap_snap_t;

static void heap_snap(heap_snap_t *s)
{
    s->internal = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    s->psram = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
}

static void log_snap(const char *stage, const heap_snap_t *base)
{
    heap_snap_t now;
    heap_snap(&now);
    ESP_LOGI(TAG, "%-20s internal free %7d (vs base %+d)   psram free %8d (vs base %+d)", stage,
             (int)now.internal, (int)now.internal - (int)base->internal,
             (int)now.psram, (int)now.psram - (int)base->psram);
}

static int64_t now_us(void)
{
    return esp_timer_get_time();
}

static void log_us(const char *what, int64_t t0, const char *detail)
{
    ESP_LOGI(TAG, "%-22s %9.2f ms  %s", what, (double)(now_us() - t0) / 1000.0,
             detail ? detail : "");
}

static bsp_task_psram_mem_t s_spike_mem;

static void spike_task(void *arg)
{
    heap_snap_t base;
    eng_t e;
    sb_t sb;
    bool eng_ready = false;
    char detail[112], strout[160];
    int32_t v = 0;
    JSValue fn;
    int64_t t0, dt, dt_min, dt_max, sum;
    int i, n;

    (void)arg;
    memset(&sb, 0, sizeof(sb));
    vTaskDelay(pdMS_TO_TICKS(SPIKE_START_DELAY_MS));
    ESP_LOGI(TAG, "==== JS spike step 3b (UI via queue): %s (on core %d when started) ====",
             ENGINE_NAME, (int)xPortGetCoreID());

    heap_snap(&base);
    ESP_LOGI(TAG, "baseline: internal free %d / total %d, psram free %d / total %d",
             (int)base.internal, (int)heap_caps_get_total_size(MALLOC_CAP_INTERNAL),
             (int)base.psram, (int)heap_caps_get_total_size(MALLOC_CAP_SPIRAM));

    /* 引擎 + 脚本 */
    eng_ready = eng_init(&e);
    if (!eng_ready) {
        ESP_LOGE(TAG, "engine init failed");
        goto done;
    }
    log_snap("after init", &base);
    sb.buf = heap_caps_malloc(SCRIPT_BYTES, MALLOC_CAP_SPIRAM);
    if (sb.buf == NULL) {
        ESP_LOGE(TAG, "script buffer alloc failed");
        goto done;
    }
    sb.cap = SCRIPT_BYTES;
    build_script(&sb);
    sb_finish(&sb);
    t0 = now_us();
    if (!eng_eval(&e, sb.buf, sb.n)) {
        ESP_LOGE(TAG, "script failed, stop here");
        goto done;
    }
    log_us("compile+run script", t0, NULL);
    heap_caps_free(sb.buf);
    sb.buf = NULL;
    log_snap("after script", &base);

    /* 复核:栈从 64KB 降到 16KB 后 JSON 解析照常 */
    i = PARSE_ROUNDS;
    t0 = now_us();
    if (eng_call_int(&e, "parseLoop", 1, &i, &v)) {
        snprintf(detail, sizeof(detail), "-> %d parses, %.1f us/parse", PARSE_ROUNDS,
                 (double)(now_us() - t0) / PARSE_ROUNDS);
        log_us("JSON.parse xN", t0, detail);
    }
    if (eng_call_str(&e, "weatherSummary", strout, sizeof(strout)))
        ESP_LOGI(TAG, "%-22s %s", "weather summary", strout);

    /* ① 调用开销 */
    t0 = now_us();
    for (i = 0; i < NOOP_ROUNDS; i++) {
        if (!eng_call_int(&e, "noop", 0, NULL, &v))
            break;
    }
    snprintf(detail, sizeof(detail), "-> lookup global fn + call: %.2f us/call (%d calls)",
             (double)(now_us() - t0) / NOOP_ROUNDS, i);
    log_us("call overhead A", t0, detail);

    fn = eng_get_fn(&e, "noop");
    t0 = now_us();
    for (i = 0; i < NOOP_ROUNDS; i++) {
        if (!eng_call_fn(&e, fn, 0, NULL, &v))
            break;
    }
    snprintf(detail, sizeof(detail), "-> cached fn value + call: %.2f us/call (%d calls)",
             (double)(now_us() - t0) / NOOP_ROUNDS, i);
    log_us("call overhead B", t0, detail);
    JS_FreeValue(e.ctx, fn);

    /* ② 界面:建 10 个 label（这里只入队,控件由显示任务创建） */
    if (!panel_create()) {
        ESP_LOGE(TAG, "panel create failed (lvgl lock)");
        goto done;
    }
    t0 = now_us();
    if (eng_call_int(&e, "setup", 0, NULL, &v)) {
        snprintf(detail, sizeof(detail), "-> %d labels requested (expect %d)", (int)v, UI_LABELS);
        log_us("UI setup", t0, detail);
    }
    vTaskDelay(pdMS_TO_TICKS(300));   /* 等显示任务把创建应用掉 */
    label_peek(9, strout, sizeof(strout));
    ESP_LOGI(TAG, "%-22s label 9 shows \"%s\" (expect \"label 9 ready\")", "UI setup check", strout);
    log_snap("after UI setup", &base);

    /* ③ 日常用法:每秒改一轮（10 个 label + 挪一下第 0 个） */
    dt_min = INT64_MAX;
    dt_max = 0;
    sum = 0;
    n = 0;
    for (i = 1; i <= UI_SLOW_ROUNDS; i++) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        t0 = now_us();
        if (!eng_call_int(&e, "tick", 1, &i, &v))
            break;
        dt = now_us() - t0;
        if (dt < dt_min)
            dt_min = dt;
        if (dt > dt_max)
            dt_max = dt;
        sum += dt;
        n++;
    }
    snprintf(detail, sizeof(detail), "-> %d rounds, per round min %lld / avg %lld / max %lld us",
             n, (long long)dt_min, n ? (long long)(sum / n) : 0LL, (long long)dt_max);
    ESP_LOGI(TAG, "%-22s %s", "UI 1 Hz x 10 labels", detail);

    /* ④ 压力:连续尽快改 */
    dt_min = INT64_MAX;
    dt_max = 0;
    sum = 0;
    n = 0;
    for (i = 0; i < UI_BURST_ROUNDS; i++) {
        t0 = now_us();
        if (!eng_call_int(&e, "tick", 1, &i, &v))
            break;
        dt = now_us() - t0;
        if (dt < dt_min)
            dt_min = dt;
        if (dt > dt_max)
            dt_max = dt;
        sum += dt;
        n++;
    }
    snprintf(detail, sizeof(detail), "-> %d rounds back-to-back, per round min %lld / avg %lld / max %lld us",
             n, (long long)dt_min, n ? (long long)(sum / n) : 0LL, (long long)dt_max);
    ESP_LOGI(TAG, "%-22s %s", "UI burst x 100", detail);

    /* 对照:同样拼 10 段文字、不碰界面 */
    t0 = now_us();
    for (i = 0; i < UI_BURST_ROUNDS; i++) {
        if (!eng_call_int(&e, "tickTextOnly", 1, &i, &v))
            break;
    }
    snprintf(detail, sizeof(detail), "-> text only, no ui calls: %.1f us/round", (double)(now_us() - t0) / UI_BURST_ROUNDS);
    log_us("UI contrast", t0, detail);

    /* ⑤ 等队列排空,核对界面确实跟到了最后一轮 */
    vTaskDelay(pdMS_TO_TICKS(400));
    label_peek(0, strout, sizeof(strout));
    ESP_LOGI(TAG, "%-22s label 0 \"%s\"; label 9 ", "UI final check", strout);
    label_peek(9, strout, sizeof(strout));
    ESP_LOGI(TAG, "%-22s   \"%s\" (expect tick 99 ...); queue applied %d, dropped %d",
             "UI final check", strout, s_q_applied, s_q_dropped);

    /* ⑥ 清理 */
    t0 = now_us();
    panel_delete();
    log_us("UI teardown", t0, "timer + panel + labels deleted, queue freed");
    log_snap("after UI teardown", &base);

done:
    if (sb.buf != NULL)
        heap_caps_free(sb.buf);
    if (s_panel != NULL)
        panel_delete();
    if (eng_ready) {
        t0 = now_us();
        eng_free(&e);
        log_us("free(engine)", t0, NULL);
    }
    log_snap("after free", &base);
    ESP_LOGI(TAG, "task stack free at least %u B of %u; spike done",
             (unsigned)uxTaskGetStackHighWaterMark(NULL), (unsigned)SPIKE_TASK_STACK);
    vTaskDelete(NULL);
}

void app_js_spike_start(void)
{
    /* 优先级必须低于业务任务（slow_tick / 按键 / 显示都是 2 以上）:2026-12-22 上板用优先级 3 时,
     * 死循环把 slow_tick 饿了 ~3s,里面读 RTC 的 I2C 超时 → ESP_ERROR_CHECK abort 重启;
     * 同时 LVGL 单帧从 40ms 涨到 350~930ms。JS 只能用别的任务让出来的 CPU 时间。 */
    bsp_task_create_psram_stack(spike_task, "js_spike", SPIKE_TASK_STACK, NULL, 1, &s_spike_mem);
}

#endif /* APP_JS_SPIKE */
