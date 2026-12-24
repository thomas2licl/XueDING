/* app_js — JS 脚本运行时核心（2026-12-22 起;接口契约见 设计/JS运行时与脚本接口.md,选型见进度 §6.9 十九）
 *
 * 线程模型:
 *   js 任务   最低优先级、栈在 PSRAM、引擎堆整体走 PSRAM。所有 JS 都在这里跑;没事就阻塞在作业队列上。
 *   别的任务 只能调 app_js_post() 往作业队列投一条把 js 任务叫醒——不许直接碰引擎。
 *   显示任务 ui.* 的操作由 app_js_ui 入队,LVGL 定时器在显示任务里按帧应用（PROJECT_MEMORY #102）。
 * 脚本:先找 /store/js/main.js,没有就跑固件内嵌的 scripts/main.js。
 * 护栏:引擎堆上限、JS 栈上限（递归深度与源码里表达式的嵌套深度都算在内,PROJECT_MEMORY #113）、单次最长运行时间（超了被中断,只丢这一次回调）。
 * 纪律（bsp_task.h）:本任务栈在 PSRAM,不得调任何走 flash 驱动的 API——存储一律经 app_storage,取网页在独立任务。
 *
 * 本文件还提供原生接口 console.* 与 sys.*:
 *   console.log(a, b, ...)                  打一行日志（连接成一行,超 159 字节截断）
 *   sys.on(事件名, cb)                       订阅系统事件（每个事件只能订一次）;cb 在 js 任务里被调:载荷是 1/2/4 字节时转成数字,键名这类字符串转成字符串（storeChanged）,上下滑转成对象 {dir, scr, x}（swipe,2026-12-24）
 *   sys.setTimeout(cb, ms) → id             10ms ~ 24h;到点在 js 任务里调 cb()
 *   sys.setInterval(cb, ms) → id
 *   sys.clearTimeout(id) / clearInterval(id)
 *   sys.heapUsed()                          引擎堆已用字节数 */

#include <string.h>
#include <stdio.h>
#include <inttypes.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_event.h"

#include "quickjs.h"
#include "bsp_task.h"
#include "app_event.h"
#include "app_storage.h"

#include "app_js.h"
#include "app_js_internal.h"

static const char *TAG = "app_js";

/* ---- 参数 ---- */
/* 任务栈与 JS 栈上限（2026-12-23 放大,PROJECT_MEMORY #113）:QuickJS 解析嵌套表达式走的是 C 栈递归
 * （每读一个 token 查一次栈）,所以 JS 栈上限同时管着"表达式能套多深"和"递归能走多深"。
 * 原先 16KB / 10KB 时实测:括号只能套 5 层、函数里套函数只有 2 层、递归只有 22 层——
 * "函数里返回数组、数组里再放回调"这种常见写法一加载就栈溢出。栈在 PSRAM,放大不占内部 RAM;
 * 任务栈比 JS 栈上限多出的部分,留给深层调用时原生函数与日志的余量。
 * 实际用到多深看日志 "js stack: … used at the deepest point" */
#define JS_TASK_STACK          (96 * 1024)
#define JS_TASK_PRIO           1              /* 必须低于全部业务任务（PROJECT_MEMORY #101） */
#define JS_ENGINE_STACK_BYTES  (64 * 1024)
#define JS_HEAP_LIMIT_BYTES    (256 * 1024)   /* 引擎堆上限（在 PSRAM 里）;超了脚本收到 out of memory */
#define JS_MAX_RUN_MS          1000           /* 单次脚本 / 回调最长跑多久 */
#define JS_IDLE_GC_MS          20000          /* 空闲这么久做一次垃圾回收 */
#define JS_JOB_QUEUE_LEN       32
#define JS_CB_SLOTS            32             /* 回调句柄槽:事件订阅 + 定时器 + 取网页共用 */
#define JS_TIMERS              12
#define JS_SUBS                12
/* 脚本路径与大小上限是公开常量（app_js.h 的 APP_JS_SCRIPT_*）,设备管理页上传时按同一组写 */
#define JS_SCRIPT_DIR          APP_JS_SCRIPT_DIR
#define JS_SCRIPT_PATH         APP_JS_SCRIPT_PATH
#define JS_SCRIPT_MAX_BYTES    APP_JS_SCRIPT_MAX_BYTES

/* 内嵌默认脚本（CMake EMBED_TXTFILES;IDF 5.5 只拿文件名生成符号,不含目录） */
extern const char js_embed_script_start[] asm("_binary_main_js_start");
extern const char js_embed_script_end[] asm("_binary_main_js_end");

/* ---- 状态 ---- */
struct app_js_cb {
    JSValue fn;
    uint8_t used;
    uint8_t gen;      /* 每次被重新占用 +1:已排队但已过期的作业靠它作废 */
    uint8_t exec;     /* 正在被调用的层数（回调里还可能触发别的回调） */
    uint8_t defer;    /* 执行期间被要求放掉:等调用返回再放 */
};

typedef struct {
    esp_timer_handle_t timer;
    app_js_cb_t *cb;
    uint8_t used;
    uint8_t interval;
    uint8_t gen;    /* 下标每被新定时器占用一次就 +1:排队中的旧到期作业凭它作废 */
} js_timer_t;

typedef struct {
    ll_event_id_t id;
    app_js_cb_t *cb;
    uint8_t used;
} js_sub_t;

static struct app_js_cb *s_cbs;
static js_timer_t *s_timers;
static js_sub_t *s_subs;
static QueueHandle_t s_job_q;
static JSRuntime *s_rt;
static JSContext *s_ctx;
static int64_t s_slice_start_us;
static int64_t s_last_yield_us;
static uint32_t s_dropped;
static uint32_t s_dropped_logged;
static unsigned s_stack_free_low = UINT32_MAX;   /* js 任务栈"最少剩多少"的最低纪录,只往下走 */
static bool s_inited;
static bsp_task_psram_mem_t s_task_mem;
/* 当前脚本的来源与大小:load_script 记下,设备管理页的状态接口经 app_js_script_info() 读（2026-12-24） */
static const char *s_script_src = "none";
static volatile size_t s_script_len = 0;

/* ====================== 引擎 ====================== */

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

/* 引擎隔一段执行就回调一次:单次跑超时 → 返回 1 让引擎抛 interrupted;
 * 另外定期让出 CPU 喂看门狗（js 任务优先级最低,不影响别人） */
static int js_interrupt(JSRuntime *rt, void *opaque)
{
    int64_t now = esp_timer_get_time();
    (void)rt;
    (void)opaque;
    if (now - s_slice_start_us > (int64_t)JS_MAX_RUN_MS * 1000)
        return 1;
    if (now - s_last_yield_us > 100000) {
        s_last_yield_us = now;
        vTaskDelay(1);
    }
    return 0;
}

/* 打印一个异常值（错误对象带 stack）。exc 是借来的,这里不释放它 */
static void log_error_value(JSContext *ctx, JSValueConst exc, const char *what)
{
    JSValue stack = JS_UNDEFINED;
    const char *msg = NULL;
    const char *st = NULL;

    if (JS_IsError(exc))
        stack = JS_GetPropertyStr(ctx, exc, "stack");
    msg = JS_ToCStringLen2(ctx, NULL, exc, 0);
    if (JS_IsString(stack))
        st = JS_ToCStringLen2(ctx, NULL, stack, 0);
    ESP_LOGE(TAG, "%s: %s%s%s", what, msg ? msg : "?", st ? "\n" : "", st ? st : "");
    JS_FreeCString(ctx, st);
    JS_FreeCString(ctx, msg);
    JS_FreeValue(ctx, stack);
}

static void log_exception(JSContext *ctx)
{
    JSValue exc = JS_GetException(ctx);

    log_error_value(ctx, exc, "script error");
    JS_FreeValue(ctx, exc);
}

/* Promise 被拒绝却没人接（then 里抛了、async 函数的返回值没人 await）:
 * 引擎在一个作业跑完后回调这里。不装这个钩子,这类错误一声不响就没了 */
static void promise_rejection_tracker(JSContext *ctx, JSValueConst promise, JSValueConst reason,
                                      bool is_handled, void *opaque)
{
    (void)promise;
    (void)opaque;
    if (!is_handled)
        log_error_value(ctx, reason, "unhandled promise rejection");
}

/* ====================== 回调句柄 ====================== */

static int cb_index(const app_js_cb_t *cb)
{
    return (int)(cb - s_cbs);
}

app_js_cb_t *app_js_cb_hold(JSValueConst v)
{
    int i;

    if (s_ctx == NULL || !JS_IsFunction(s_ctx, v))
        return NULL;
    for (i = 0; i < JS_CB_SLOTS; i++) {
        if (!s_cbs[i].used) {
            s_cbs[i].fn = JS_DupValue(s_ctx, v);
            s_cbs[i].used = true;
            s_cbs[i].gen++;
            return &s_cbs[i];
        }
    }
    ESP_LOGW(TAG, "callback slots full (%d)", JS_CB_SLOTS);
    return NULL;
}

bool app_js_cb_call(app_js_cb_t *cb, int argc, JSValueConst *argv)
{
    JSValue ret;
    bool ok;

    if (cb == NULL || !cb->used || s_ctx == NULL)
        return false;
    cb->exec++;
    ret = JS_Call(s_ctx, cb->fn, JS_UNDEFINED, argc, argv);
    cb->exec--;
    ok = !JS_IsException(ret);
    if (!ok)
        log_exception(s_ctx);
    JS_FreeValue(s_ctx, ret);
    /* 回调里 clearInterval / 重复订阅时会要求放掉自己:那时函数还在 C 栈上,不能当场放 */
    if (cb->exec == 0 && cb->defer) {
        cb->defer = 0;
        app_js_cb_release(cb);
    }
    return ok;
}

void app_js_cb_release(app_js_cb_t *cb)
{
    if (cb == NULL || !cb->used)
        return;
    if (cb->exec > 0) {
        cb->defer = 1;   /* 正在执行:等 app_js_cb_call 返回后再放 */
        return;
    }
    JS_FreeValue(s_ctx, cb->fn);
    cb->used = false;
}

JSContext *app_js_ctx(void)
{
    return s_ctx;
}

/* ====================== 作业队列 ====================== */

bool app_js_post(uint8_t type, uint8_t slot, const void *payload, size_t len)
{
    js_job_t job;

    if (s_job_q == NULL)
        return false;
    memset(&job, 0, sizeof(job));
    job.type = type;
    job.slot = slot;
    job.len = (uint8_t)((len > APP_JS_JOB_MAX_PAYLOAD) ? APP_JS_JOB_MAX_PAYLOAD : len);
    if (payload != NULL && job.len > 0)
        memcpy(job.payload, payload, job.len);
    if (slot < JS_CB_SLOTS && s_cbs != NULL)
        job.gen = s_cbs[slot].gen;
    if (xQueueSend(s_job_q, &job, 0) != pdTRUE) {
        s_dropped++;
        return false;
    }
    return true;
}

/* ====================== 原生接口:console ====================== */

static JSValue js_console_log(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    char line[160];
    size_t n = 0;
    int i;

    (void)this_val;
    for (i = 0; i < argc; i++) {
        size_t len;
        const char *s = JS_ToCStringLen2(ctx, &len, argv[i], 0);
        if (s == NULL)
            return JS_EXCEPTION;
        if (i > 0 && n + 1 < sizeof(line))
            line[n++] = ' ';
        if (n + len >= sizeof(line))
            len = sizeof(line) - 1 - n;
        memcpy(line + n, s, len);
        n += len;
        JS_FreeCString(ctx, s);
        if (n + 1 >= sizeof(line))
            break;
    }
    line[n] = '\0';
    ESP_LOGI(TAG, "[js] %s", line);
    return JS_UNDEFINED;
}

/* ====================== 原生接口:sys 定时器 ====================== */

static void timer_release(int idx)
{
    js_timer_t *t = &s_timers[idx];

    if (!t->used)
        return;
    esp_timer_stop(t->timer);
    esp_timer_delete(t->timer);
    app_js_cb_release(t->cb);
    t->cb = NULL;
    t->used = false;
}

/* esp_timer 任务上下文:只投一条作业,不碰引擎。带上代次——投出去到被处理之间,
 * 这个下标可能已经被清掉又被另一只定时器占用 */
static void timer_fire(void *arg)
{
    js_timer_t *t = arg;
    uint8_t msg[2];

    msg[0] = (uint8_t)(t - s_timers);
    msg[1] = t->gen;
    app_js_post(APP_JS_JOB_TIMER, APP_JS_NO_SLOT, msg, sizeof(msg));
}

static JSValue timer_add(JSContext *ctx, int argc, JSValueConst *argv, bool interval)
{
    esp_timer_create_args_t args = {
        .callback = timer_fire,
        .name = "js_tmr",
    };
    int32_t ms = 0;
    int i;
    esp_err_t err;

    if (argc < 2 || !JS_IsFunction(ctx, argv[0]) || JS_ToInt32(ctx, &ms, argv[1]) != 0 ||
        ms < 10 || ms > 86400000)
        return JS_ThrowTypeError(ctx, "setTimer(cb, ms): cb must be a function, ms in 10..86400000");
    for (i = 0; i < JS_TIMERS; i++) {
        if (!s_timers[i].used)
            break;
    }
    if (i >= JS_TIMERS)
        return JS_ThrowInternalError(ctx, "too many timers (%d)", JS_TIMERS);

    args.arg = &s_timers[i];
    if (esp_timer_create(&args, &s_timers[i].timer) != ESP_OK)
        return JS_ThrowInternalError(ctx, "timer create failed");
    s_timers[i].cb = app_js_cb_hold(argv[0]);
    if (s_timers[i].cb == NULL) {
        esp_timer_delete(s_timers[i].timer);
        return JS_ThrowInternalError(ctx, "callback slots full");
    }
    s_timers[i].used = true;
    s_timers[i].interval = interval ? 1 : 0;
    s_timers[i].gen++;
    if (interval)
        err = esp_timer_start_periodic(s_timers[i].timer, (uint64_t)ms * 1000);
    else
        err = esp_timer_start_once(s_timers[i].timer, (uint64_t)ms * 1000);
    if (err != ESP_OK) {
        timer_release(i);   /* 不留占着槽的半成品 */
        return JS_ThrowInternalError(ctx, "timer start failed (%s)", esp_err_to_name(err));
    }
    return JS_NewInt32(ctx, i + 1);   /* 0 留给"无效" */
}

static JSValue sys_set_timeout(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    return timer_add(ctx, argc, argv, false);
}

static JSValue sys_set_interval(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    return timer_add(ctx, argc, argv, true);
}

static JSValue timer_clear(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    int32_t id = 0;

    (void)this_val;
    if (argc < 1 || JS_ToInt32(ctx, &id, argv[0]) != 0 || id < 1 || id > JS_TIMERS ||
        !s_timers[id - 1].used)
        return JS_FALSE;
    timer_release(id - 1);
    return JS_TRUE;
}

static JSValue sys_heap_used(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSMemoryUsage mu;

    (void)this_val;
    (void)argc;
    (void)argv;
    JS_ComputeMemoryUsage(s_rt, &mu);
    return JS_NewFloat64(ctx, (double)mu.malloc_size);
}

/* ====================== 原生接口:sys 事件 ====================== */

/* 暴露给脚本的事件:名字 / 总线事件号 / 载荷字节数。
 * 载荷 1/2/4 字节的转成数字给回调;结构体载荷的（对时、电量）暂给 undefined;
 * 本来就没有载荷的（闹钟列表变更 / 停铃 / 天气更新）回调没有参数。
 * 载荷是 C 字符串的（存储里改了的键名）记 EV_PLEN_STR:回调收到一个字符串参数,
 * 最多 APP_JS_JOB_MAX_PAYLOAD - 1 个字符（2026-12-24）。
 * 上下滑手势记 EV_PLEN_SWIPE:载荷是 4 字节 { 方向, 屏号, x 低字节, x 高字节 },回调收到一个
 * 对象参数 {dir: 'up' | 'down', scr, x}（2026-12-24 第二步,天气页上的上下滑;发方 = app_ui 的导航层） */
#define EV_PLEN_STR   0xFF
#define EV_PLEN_SWIPE 0xFE

static const struct {
    const char *name;
    ll_event_id_t id;
    uint8_t plen;
} s_events[] = {
    { "timeSynced",     LL_EV_TIME_SYNCED,      0 },
    { "netState",       LL_EV_NET_STATE,        1 },   /* 0 未配置 1 连接中 2 已连接 3 无网络 4 找不到热点 5 密码错误 */
    { "wifiScanDone",   LL_EV_WIFI_SCAN_DONE,   2 },
    { "alarmFired",     LL_EV_ALARM_FIRED,      4 },   /* int32,响的那条闹钟的 id */
    { "alarmChanged",   LL_EV_ALARM_CHANGED,    0 },
    { "alarmStopped",   LL_EV_ALARM_STOPPED,    0 },
    { "timerFired",     LL_EV_TIMER_FIRED,      4 },   /* int32,这次倒计时的总秒数 */
    { "nightMode",      LL_EV_NIGHT_MODE,       1 },   /* 1 进入 / 0 退出 */
    { "nightlightState", LL_EV_NIGHTLIGHT_STATE, 1 },
    { "orientation",    LL_EV_ORIENTATION,      4 },
    { "batteryState",   LL_EV_BATTERY_STATE,    0 },
    { "weatherUpdated", LL_EV_WEATHER_UPDATED,  0 },
    { "storeChanged",   LL_EV_STORE_CHANGED,    EV_PLEN_STR },   /* 字符串:改了的键名（设备管理页写地点库 locs） */
    { "swipe",          LL_EV_SWIPE,            EV_PLEN_SWIPE }, /* 对象 {dir, scr, x}:天气页上的上下滑（2026-12-24） */
};

/* esp_event 的 sys_evt 任务栈很小:只查表、投作业 */
static void ev_handler(void *handler_ctx, esp_event_base_t base, int32_t id, void *data)
{
    js_sub_t *s = handler_ctx;
    uint8_t plen = 0;
    uint8_t type = APP_JS_JOB_EVENT;
    size_t i;

    (void)base;
    (void)id;
    for (i = 0; i < sizeof(s_events) / sizeof(s_events[0]); i++) {
        if (s_events[i].id == s->id) {
            plen = s_events[i].plen;
            break;
        }
    }
    if (plen == EV_PLEN_STR) {
        /* 发布方给的载荷是带结尾 0 的 C 字符串;这里按字符串量长,超过 11 个字符的截掉 */
        type = APP_JS_JOB_EVENT_STR;
        plen = (data == NULL) ? 0 : (uint8_t)strnlen((const char *)data, APP_JS_JOB_MAX_PAYLOAD - 1);
    } else if (plen == EV_PLEN_SWIPE) {
        type = APP_JS_JOB_SWIPE;
        plen = 4;
    }
    app_js_post(type, (uint8_t)cb_index(s->cb), data, plen);
}

static JSValue sys_on(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *name;
    size_t i;
    int slot;

    (void)this_val;
    if (argc < 2 || !JS_IsFunction(ctx, argv[1]))
        return JS_ThrowTypeError(ctx, "on(name, cb): cb must be a function");
    name = JS_ToCStringLen2(ctx, NULL, argv[0], 0);
    if (name == NULL)
        return JS_EXCEPTION;
    for (i = 0; i < sizeof(s_events) / sizeof(s_events[0]); i++) {
        if (strcmp(name, s_events[i].name) == 0)
            break;
    }
    JS_FreeCString(ctx, name);
    if (i >= sizeof(s_events) / sizeof(s_events[0]))
        return JS_ThrowTypeError(ctx, "on(): unknown event name");

    /* 总线对同一事件按"处理函数"去重,而所有订阅共用一个 ev_handler:同一事件订第二次
     * 只会把第一次的上下文顶掉（那个回调从此收不到事件,句柄也漏了）。所以每个事件只许订一次 */
    for (slot = 0; slot < JS_SUBS; slot++) {
        if (s_subs[slot].used && s_subs[slot].id == s_events[i].id)
            return JS_ThrowTypeError(ctx, "on(%s): already subscribed", s_events[i].name);
    }
    for (slot = 0; slot < JS_SUBS; slot++) {
        if (!s_subs[slot].used)
            break;
    }
    if (slot >= JS_SUBS)
        return JS_ThrowInternalError(ctx, "too many subscriptions (%d)", JS_SUBS);

    s_subs[slot].cb = app_js_cb_hold(argv[1]);
    if (s_subs[slot].cb == NULL)
        return JS_ThrowInternalError(ctx, "callback slots full");
    s_subs[slot].id = s_events[i].id;   /* 先登记再订阅:回调靠它查载荷长度,订阅那一下事件就可能来 */
    if (app_event_subscribe(s_events[i].id, ev_handler, &s_subs[slot]) != ESP_OK) {
        app_js_cb_release(s_subs[slot].cb);
        s_subs[slot].cb = NULL;
        return JS_ThrowInternalError(ctx, "subscribe failed");
    }
    s_subs[slot].used = true;
    return JS_TRUE;
}

/* ====================== 原生接口登记 ====================== */

static void set_fn(JSContext *ctx, JSValueConst obj, const char *name, JSCFunction *fn, int nargs)
{
    JS_SetPropertyStr(ctx, obj, name, JS_NewCFunction(ctx, fn, name, nargs));
}

static void register_natives(JSContext *ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue obj;

    obj = JS_NewObject(ctx);
    set_fn(ctx, obj, "log", js_console_log, 1);
    JS_SetPropertyStr(ctx, global, "console", obj);
    set_fn(ctx, global, "print", js_console_log, 1);

    obj = JS_NewObject(ctx);
    set_fn(ctx, obj, "on", sys_on, 2);
    set_fn(ctx, obj, "setTimeout", sys_set_timeout, 2);
    set_fn(ctx, obj, "setInterval", sys_set_interval, 2);
    set_fn(ctx, obj, "clearTimeout", timer_clear, 1);
    set_fn(ctx, obj, "clearInterval", timer_clear, 1);
    set_fn(ctx, obj, "heapUsed", sys_heap_used, 0);
    JS_SetPropertyStr(ctx, global, "sys", obj);

    if (!app_js_ui_register(ctx))
        ESP_LOGE(TAG, "ui API register failed");
    if (!app_js_net_register(ctx))
        ESP_LOGE(TAG, "net API register failed");
    if (!app_js_store_register(ctx))
        ESP_LOGE(TAG, "store API register failed");

    JS_FreeValue(ctx, global);
}

/* ====================== 脚本加载 ====================== */

/* 记下当前脚本的来源与大小（给 app_js_script_info） */
static void script_note(const char *src, size_t len)
{
    s_script_src = src;
    s_script_len = len;
}

/* 返回 true = *buf / *len 可用。*buf 指向 PSRAM 缓冲时用完要 heap_caps_free;
 * 指向内嵌脚本（flash 常量）时不用释放。 */
static bool load_script(char **buf, size_t *len, const char **src)
{
    size_t size = 0;
    esp_err_t err;

    /* 脚本目录要在:file_write 不会自动建父目录,目录不存在谁都放不进脚本。
     * LittleFS 没挂上时返回 INVALID_STATE,app_storage 那边已经报过,这里不重复 */
    err = app_storage_dir_create(JS_SCRIPT_DIR);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
        ESP_LOGW(TAG, "script dir %s unusable: %s", JS_SCRIPT_DIR, esp_err_to_name(err));

    err = app_storage_file_size(JS_SCRIPT_PATH, &size);

    *buf = NULL;
    *len = 0;
    if (err == ESP_OK && size > JS_SCRIPT_MAX_BYTES)
        ESP_LOGW(TAG, "script %s too large (%u B > %u), using embedded",
                 JS_SCRIPT_PATH, (unsigned)size, (unsigned)JS_SCRIPT_MAX_BYTES);
    if (err == ESP_OK && size > 0 && size <= JS_SCRIPT_MAX_BYTES) {
        char *p = heap_caps_malloc(size + 1, MALLOC_CAP_SPIRAM);
        if (p != NULL) {
            size_t got = size;
            if (app_storage_file_read(JS_SCRIPT_PATH, p, &got) == ESP_OK && got > 0) {
                p[got] = '\0';
                *buf = p;
                *len = got;
                *src = "littlefs";
                script_note(*src, *len);
                return true;
            }
            heap_caps_free(p);
        }
    }
    *buf = (char *)js_embed_script_start;
    *len = (size_t)(js_embed_script_end - js_embed_script_start);
    /* EMBED_TXTFILES 会在末尾补一个 NUL,它也算在长度里——不去掉引擎会把它当成多余的记号 */
    while (*len > 0 && (*buf)[*len - 1] == '\0')
        (*len)--;
    *src = "embedded";
    script_note(*src, *len);
    return true;
}

/* ====================== JS 任务 ====================== */

/* 事件作业要调的回调:槽位上的回调已放掉、或已被别的回调占用时返回 NULL */
static app_js_cb_t *event_job_cb(const js_job_t *job)
{
    if (job->slot >= JS_CB_SLOTS)
        return NULL;
    app_js_cb_t *cb = &s_cbs[job->slot];
    return (cb->used && cb->gen == job->gen) ? cb : NULL;
}

static void handle_job(const js_job_t *job)
{
    JSValue argv[2];
    app_js_cb_t *cb;
    int argc = 0;
    int32_t num = 0;

    switch (job->type) {
    case APP_JS_JOB_EVENT:
        cb = event_job_cb(job);
        if (cb == NULL)
            break;
        if (job->len > 0) {
            if (job->len == 1) {
                num = job->payload[0];
            } else if (job->len == 2) {
                uint16_t u;
                memcpy(&u, job->payload, sizeof(u));
                num = (int32_t)u;
            } else {
                memcpy(&num, job->payload, sizeof(num));
            }
            argv[0] = JS_NewInt32(s_ctx, num);
            argc = 1;
        }
        app_js_cb_call(cb, argc, argv);
        if (argc > 0)
            JS_FreeValue(s_ctx, argv[0]);
        break;
    case APP_JS_JOB_EVENT_STR: {
        char text[APP_JS_JOB_MAX_PAYLOAD + 1];

        cb = event_job_cb(job);
        if (cb == NULL || job->len > APP_JS_JOB_MAX_PAYLOAD)
            break;
        memcpy(text, job->payload, job->len);
        text[job->len] = '\0';
        argv[0] = JS_NewString(s_ctx, text);
        app_js_cb_call(cb, 1, argv);
        JS_FreeValue(s_ctx, argv[0]);
        break;
    }
    case APP_JS_JOB_SWIPE: {
        /* 载荷 4 字节 = { 方向 1 上滑 / 2 下滑, 屏号, x 低字节, x 高字节 } → 对象 {dir, scr, x} */
        const uint8_t *p = job->payload;
        int16_t x = 0;

        cb = event_job_cb(job);
        if (cb == NULL || job->len < 4)
            break;
        memcpy(&x, &p[2], sizeof(x));
        argv[0] = JS_NewObject(s_ctx);
        JS_SetPropertyStr(s_ctx, argv[0], "dir", JS_NewString(s_ctx, p[0] == 1 ? "up" : "down"));
        JS_SetPropertyStr(s_ctx, argv[0], "scr", JS_NewInt32(s_ctx, p[1]));
        JS_SetPropertyStr(s_ctx, argv[0], "x", JS_NewInt32(s_ctx, x));
        app_js_cb_call(cb, 1, argv);
        JS_FreeValue(s_ctx, argv[0]);
        break;
    }
    case APP_JS_JOB_TIMER: {
        uint8_t idx = job->payload[0];
        js_timer_t *t;
        app_js_cb_t *tcb;
        bool one_shot;

        if (idx >= JS_TIMERS || job->len < 2 || !s_timers[idx].used ||
            s_timers[idx].gen != job->payload[1])
            break;   /* 已被清掉,或这个下标上已是另一只定时器 */
        t = &s_timers[idx];
        tcb = t->cb;
        one_shot = (t->interval == 0);
        app_js_cb_call(tcb, 0, NULL);
        /* 一次性的到点即放。回调里若 clearTimeout 自己又重挂,这个下标上已经是新的一只——认回调句柄,别误杀 */
        if (one_shot && t->used && t->cb == tcb)
            timer_release(idx);
        break;
    }
    case APP_JS_JOB_FETCH:
        app_js_net_fetch_done(job->payload[0]);
        break;
    default:
        break;
    }
}

/* 清空排队的微任务:Promise 的 then、async 函数 await 之后的那段靠它跑。
 * 返回 -1 = 这个微任务抛了异常且没人接:异常留在引擎里,不取走既不打日志也一直占着 */
static void drain_promise_jobs(void)
{
    JSContext *ctx1;
    int r;

    while ((r = JS_ExecutePendingJob(s_rt, &ctx1)) > 0) {
    }
    if (r < 0 && ctx1 != NULL)
        log_exception(ctx1);
}

/* js 任务栈用到过多深:开机后第一次空闲打一行,之后只在比上次记的更深 1KB 以上时再打 */
static void log_stack_hwm(void)
{
    unsigned free_bytes = (unsigned)uxTaskGetStackHighWaterMark(NULL);   /* ESP-IDF 这里返回的是字节数 */

    if (free_bytes + 1024 < s_stack_free_low) {
        s_stack_free_low = free_bytes;
        ESP_LOGI(TAG, "js stack: %u B used at the deepest point (task stack %u B)",
                 (unsigned)JS_TASK_STACK - free_bytes, (unsigned)JS_TASK_STACK);
    }
}

static void js_task(void *arg)
{
    js_job_t job;
    char *script;
    size_t len = 0;
    const char *src = "?";
    JSMemoryUsage mu;
    JSValue ret;

    (void)arg;
    s_rt = JS_NewRuntime2(&s_eng_alloc, NULL);
    if (s_rt == NULL) {
        ESP_LOGE(TAG, "engine init failed, scripts disabled");
        vTaskDelete(NULL);
        return;
    }
    /* 引擎默认上限远大于任务栈——深递归、套得深的表达式会在越界检查生效前冲破栈,必须压到任务栈以内（#113） */
    JS_SetMaxStackSize(s_rt, JS_ENGINE_STACK_BYTES);
    JS_SetMemoryLimit(s_rt, JS_HEAP_LIMIT_BYTES);
    JS_SetInterruptHandler(s_rt, js_interrupt, NULL);
    JS_SetHostPromiseRejectionTracker(s_rt, promise_rejection_tracker, NULL);
    s_ctx = JS_NewContext(s_rt);
    if (s_ctx == NULL) {
        ESP_LOGE(TAG, "context init failed, scripts disabled");
        JS_FreeRuntime(s_rt);
        s_rt = NULL;
        vTaskDelete(NULL);
        return;
    }
    register_natives(s_ctx);

    load_script(&script, &len, &src);
    s_slice_start_us = esp_timer_get_time();
    ret = JS_Eval(s_ctx, script, len, "main.js", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(ret)) {
        ESP_LOGE(TAG, "script (%s) failed to run", src);
        log_exception(s_ctx);
        app_js_ui_notice("脚本出错，详细原因看开机日志");   /* 否则天气页内容区一片空白,看不出是哪一环没起来 */
    } else {
        JS_ComputeMemoryUsage(s_rt, &mu);
        ESP_LOGI(TAG, "ready: script %s (%u B), engine heap %d B in %d blocks",
                 src, (unsigned)len, (int)mu.malloc_size, (int)mu.malloc_count);
    }
    JS_FreeValue(s_ctx, ret);
    drain_promise_jobs();
    if (script != NULL && script != (char *)js_embed_script_start)
        heap_caps_free(script);

    for (;;) {
        if (xQueueReceive(s_job_q, &job, pdMS_TO_TICKS(JS_IDLE_GC_MS)) != pdTRUE) {
            JS_RunGC(s_rt);   /* 空闲:收一遍循环引用 */
            log_stack_hwm();
            if (s_dropped != s_dropped_logged) {
                ESP_LOGW(TAG, "%u jobs dropped (queue full) so far", (unsigned)s_dropped);
                s_dropped_logged = s_dropped;
            }
            continue;
        }
        s_slice_start_us = esp_timer_get_time();
        handle_job(&job);
        drain_promise_jobs();
    }
}

/* init 失败时把已分配的队列和表放掉（开机只走一次,留着也没人再用） */
static void js_free_static_res(void)
{
    if (s_job_q != NULL) {
        vQueueDelete(s_job_q);
        s_job_q = NULL;
    }
    heap_caps_free(s_cbs);
    heap_caps_free(s_timers);
    heap_caps_free(s_subs);
    s_cbs = NULL;
    s_timers = NULL;
    s_subs = NULL;
}

esp_err_t app_js_init(void)
{
    if (s_inited)
        return ESP_OK;

    s_job_q = xQueueCreate(JS_JOB_QUEUE_LEN, sizeof(js_job_t));
    s_cbs = heap_caps_calloc(JS_CB_SLOTS, sizeof(*s_cbs), MALLOC_CAP_SPIRAM);
    s_timers = heap_caps_calloc(JS_TIMERS, sizeof(*s_timers), MALLOC_CAP_SPIRAM);
    s_subs = heap_caps_calloc(JS_SUBS, sizeof(*s_subs), MALLOC_CAP_SPIRAM);
    if (s_job_q == NULL || s_cbs == NULL || s_timers == NULL || s_subs == NULL) {
        ESP_LOGE(TAG, "init failed: no memory");
        js_free_static_res();
        return ESP_ERR_NO_MEM;
    }
    /* 界面这边要先在显示任务里备好"按帧应用"的队列与定时器 */
    esp_err_t err = app_js_ui_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ui init failed: %s", esp_err_to_name(err));
        js_free_static_res();
        return err;
    }

    s_slice_start_us = esp_timer_get_time();
    s_last_yield_us = s_slice_start_us;
    if (bsp_task_create_psram_stack(js_task, "js", JS_TASK_STACK, NULL, JS_TASK_PRIO, &s_task_mem) != pdPASS) {
        ESP_LOGE(TAG, "init failed: js task not created, scripts disabled");   /* 降级,不 abort */
        js_free_static_res();
        return ESP_ERR_NO_MEM;
    }
    s_inited = true;
    return ESP_OK;
}

void app_js_script_info(const char **src, size_t *len)
{
    if (src != NULL) *src = s_script_src;
    if (len != NULL) *len = s_script_len;
}
