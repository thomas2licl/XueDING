/* app_js — JS 脚本运行时核心（2026-12-22 起;接口契约见 设计/JS运行时与脚本接口.md,选型见进度 §6.9 十九;
 *          多实例的设计见 设计/自定义界面与脚本槽位设计.md）
 *
 * 线程模型:
 *   一个脚本一个实例（app_js_inst_t）:自己的引擎、作业队列、回调 / 定时器 / 订阅表,自己的 js 任务。
 *   js 任务   最低优先级、栈在 PSRAM、引擎堆整体走 PSRAM。所有 JS 都在这个实例的任务里跑;没事就阻塞在作业队列上。
 *   别的任务 只能调 app_js_post() 往实例的作业队列投一条把 js 任务叫醒——不许直接碰引擎。
 *   显示任务 ui.* 的操作由 app_js_ui 入队,LVGL 定时器在显示任务里按帧应用（PROJECT_MEMORY #102）。
 *   原生函数（console / sys / net / store / ui）拿到 JSContext 后用 JS_GetContextOpaque 找回自己的实例。
 *   开机时实例一个接一个起（接力）:上一个跑完顶层代码,下一个才起——开机日志好读,也不去抢开机那一阵的 CPU。
 *   自定义槽位的实例运行中会起、会停（app_js_custom_start / stop,设备管理页拨开关 / 传脚本时调）:
 *   停 = 给它投一条 STOP 作业,它在自己的任务里按顺序收干净（退订、停定时器、等在途的取网页、放引擎、清控件）,
 *   然后挂起自己;请求方等到信号来收尸（vTaskDeleteWithCaps 删任务并回收栈,再释放实例）。顺序和道理见 inst_stop。
 * 脚本:板上这个实例的 path 存在就跑它,没有就跑它的内嵌脚本（天气 4 个实例内嵌 components/app_js/scripts/weather.js;
 *      自定义槽位只有板上的那份 /store/js/custom<X>.js）。
 * 护栏:引擎堆上限、JS 栈上限（递归深度与源码里表达式的嵌套深度都算在内,PROJECT_MEMORY #113）、
 *      单次最长运行时间（超了被中断,只丢这一次回调）——数值不变,按实例各算一份。
 * 纪律（bsp_task.h）:本任务栈在 PSRAM,不得调任何走 flash 驱动的 API——存储一律经 app_storage,取网页在独立任务。
 *
 * 本文件还提供原生接口 console.* 与 sys.*:
 *   console.log(a, b, ...)                  打一行日志（连接成一行,超 159 字节截断）
 *   sys.on(事件名, cb)                       订阅系统事件（每个实例里每个事件只能订一次）;cb 在 js 任务里被调:载荷是 1/2/4 字节时转成数字,键名这类字符串转成字符串（storeChanged）,上下滑转成对象 {dir, scr, x}（swipe,2026-12-24）
 *   sys.setTimeout(cb, ms) → id             10ms ~ 24h;到点在 js 任务里调 cb()
 *   sys.setInterval(cb, ms) → id
 *   sys.clearTimeout(id) / clearInterval(id)
 *   sys.heapUsed()                          引擎堆已用字节数 */

#include <string.h>
#include <stdio.h>
#include <stdbool.h>
#include <inttypes.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"   /* vTaskDeleteWithCaps:收尸时回收 PSRAM 里的任务栈 */
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_event.h"

#include "quickjs.h"
#include "bsp_task.h"
#include "app_event.h"
#include "app_storage.h"
#include "app_ui_nav.h"      /* UI_PAGE_ID_*:实例画在哪一页上 */
#include "app_ui.h"          /* app_ui_set_custom_pages:自定义页进不进导航 */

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

/* 一个实例的脚本从哪来、画在哪一页上 */
typedef struct {
    const char *name;
    uint8_t slot;                /* ui.slot（0~3） */
    uint8_t page;                /* 画在哪一页上（UI_PAGE_ID_*） */
    const char *embed_start;     /* 内嵌脚本;NULL = 只有板上的那份（自定义槽位） */
    const char *embed_end;
    const char *embed_name;      /* 内嵌脚本的文件名,报错信息里用 */
    const char *path;            /* 板上脚本的路径;NULL = 只跑内嵌的 */
} app_js_src_t;

/* 自定义槽位:实例名、页面 id、脚本路径（开机按开关和文件起,见 app_js_init） */
static const char *const k_custom_names[APP_JS_CUSTOM_SLOTS] = { "c0", "c1", "c2", "c3" };
static uint8_t s_custom_mask = 0;   /* 开关位图,开机从 NVS 读 */

/* 内嵌的天气页脚本（CMake EMBED_TXTFILES;IDF 5.5 只拿文件名生成符号,不含目录） */
extern const char js_embed_script_start[] asm("_binary_weather_js_start");
extern const char js_embed_script_end[] asm("_binary_weather_js_end");

/* ---- 状态 ---- */
struct app_js_cb {
    JSValue fn;
    app_js_inst_t *inst;   /* 属于哪个实例:调的时候要用它的上下文 */
    uint8_t used;
    uint8_t gen;      /* 每次被重新占用 +1:已排队但已过期的作业靠它作废 */
    uint8_t exec;     /* 正在被调用的层数（回调里还可能触发别的回调） */
    uint8_t defer;    /* 执行期间被要求放掉:等调用返回再放 */
};

static app_js_inst_t *s_inst[APP_JS_MAX_INSTANCES];   /* 按实例下标放;停掉的留空,下次起实例时补位 */
static int s_inst_count = 0;                          /* 现在有几个实例（只作日志） */
static bool s_inited = false;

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
    app_js_inst_t *in = opaque;
    int64_t now = esp_timer_get_time();

    (void)rt;
    if (now - in->slice_start_us > (int64_t)JS_MAX_RUN_MS * 1000)
        return 1;
    if (now - in->last_yield_us > 100000) {
        in->last_yield_us = now;
        vTaskDelay(1);
    }
    return 0;
}

/* 打印一个异常值（错误对象带 stack）。exc 是借来的,这里不释放它。
 * 同时把首行记进实例的 last_error:设备管理页的状态接口把它给 AI 看,脚本写错了不用翻串口 */
static void log_error_value(app_js_inst_t *in, JSContext *ctx, JSValueConst exc, const char *what)
{
    JSValue stack = JS_UNDEFINED;
    const char *msg = NULL;
    const char *st = NULL;

    if (JS_IsError(exc))
        stack = JS_GetPropertyStr(ctx, exc, "stack");
    msg = JS_ToCStringLen2(ctx, NULL, exc, 0);
    if (JS_IsString(stack))
        st = JS_ToCStringLen2(ctx, NULL, stack, 0);
    ESP_LOGE(TAG, "[%s] %s: %s%s%s", in->name, what, msg ? msg : "?", st ? "\n" : "", st ? st : "");
    /* 这个 js 任务的栈到此刻为止最少剩过多少（FreeRTOS 的水位,字节数）。"Maximum call stack size exceeded"
     * 时拿它分清:水位很低 = 真有一段递归把 C 栈用到了 64KB 上限;水位还很高 = 不是栈深的事,另有原因
     * （2026-12-26 开机时天气实例 wx2 的取数回调偶发过一次,没查清;PROJECT_MEMORY） */
    ESP_LOGE(TAG, "[%s] js task stack: %u B free at the lowest point (task stack %u B)",
             in->name, (unsigned)uxTaskGetStackHighWaterMark(NULL), (unsigned)JS_TASK_STACK);
    if (msg != NULL) {
        size_t n = strcspn(msg, "\n");   /* 只要第一行 */
        if (n >= sizeof(in->last_error))
            n = sizeof(in->last_error) - 1;
        /* 截断点落在一个多字节字符中间（后面那个字节是续字节 10xxxxxx）:把这个不完整的字整个去掉 */
        if (n > 0 && ((uint8_t)msg[n] & 0xC0) == 0x80) {
            while (n > 0 && ((uint8_t)msg[n - 1] & 0xC0) == 0x80)
                n--;
            if (n > 0)
                n--;
        }
        memcpy(in->last_error, msg, n);
        in->last_error[n] = '\0';
    }
    JS_FreeCString(ctx, st);
    JS_FreeCString(ctx, msg);
    JS_FreeValue(ctx, stack);
}

static void log_exception(app_js_inst_t *in, JSContext *ctx)
{
    JSValue exc = JS_GetException(ctx);

    log_error_value(in, ctx, exc, "script error");
    JS_FreeValue(ctx, exc);
}

/* Promise 被拒绝却没人接（then 里抛了、async 函数的返回值没人 await）:
 * 引擎在一个作业跑完后回调这里。不装这个钩子,这类错误一声不响就没了 */
static void promise_rejection_tracker(JSContext *ctx, JSValueConst promise, JSValueConst reason,
                                      bool is_handled, void *opaque)
{
    (void)promise;
    if (!is_handled)
        log_error_value(opaque, ctx, reason, "unhandled promise rejection");
}

/* ====================== 回调句柄 ====================== */

app_js_inst_t *app_js_inst_of(JSContext *ctx)
{
    return (ctx != NULL) ? JS_GetContextOpaque(ctx) : NULL;
}

static app_js_inst_t *inst_of(JSContext *ctx)
{
    return app_js_inst_of(ctx);
}

static int cb_index(const app_js_inst_t *in, const app_js_cb_t *cb)
{
    return (int)(cb - in->cbs);
}

app_js_cb_t *app_js_cb_hold(JSContext *ctx, JSValueConst v)
{
    app_js_inst_t *in;
    app_js_cb_t *cb = NULL;
    int i;

    if (ctx == NULL || !JS_IsFunction(ctx, v))
        return NULL;
    in = inst_of(ctx);
    if (in == NULL || in->cbs == NULL)
        return NULL;
    for (i = 0; i < APP_JS_CB_SLOTS; i++) {
        if (!in->cbs[i].used) {
            cb = &in->cbs[i];
            cb->fn = JS_DupValue(ctx, v);
            cb->inst = in;
            cb->used = true;
            cb->gen++;
            return cb;
        }
    }
    ESP_LOGW(TAG, "[%s] callback slots full (%d)", in->name, APP_JS_CB_SLOTS);
    return NULL;
}

bool app_js_cb_call(app_js_cb_t *cb, int argc, JSValueConst *argv)
{
    JSContext *ctx;
    JSValue ret;
    bool ok;

    if (cb == NULL || !cb->used || cb->inst == NULL || cb->inst->ctx == NULL)
        return false;
    ctx = cb->inst->ctx;
    cb->exec++;
    ret = JS_Call(ctx, cb->fn, JS_UNDEFINED, argc, argv);
    cb->exec--;
    ok = !JS_IsException(ret);
    if (!ok)
        log_exception(cb->inst, ctx);
    JS_FreeValue(ctx, ret);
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
    JS_FreeValue(cb->inst->ctx, cb->fn);
    cb->used = false;
}

/* ====================== 作业队列 ====================== */

bool app_js_post(app_js_inst_t *in, uint8_t type, uint8_t slot, const void *payload, size_t len)
{
    js_job_t job;

    if (in == NULL || in->job_q == NULL)
        return false;
    memset(&job, 0, sizeof(job));
    job.type = type;
    job.slot = slot;
    job.len = (uint8_t)((len > APP_JS_JOB_MAX_PAYLOAD) ? APP_JS_JOB_MAX_PAYLOAD : len);
    if (payload != NULL && job.len > 0)
        memcpy(job.payload, payload, job.len);
    if (slot < APP_JS_CB_SLOTS && in->cbs != NULL)
        job.gen = in->cbs[slot].gen;
    if (xQueueSend(in->job_q, &job, 0) != pdTRUE) {
        in->dropped++;
        return false;
    }
    return true;
}

/* ====================== 原生接口:console ====================== */

static JSValue js_console_log(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    app_js_inst_t *in = inst_of(ctx);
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
    ESP_LOGI(TAG, "[js:%s] %s", in != NULL ? in->name : "?", line);
    return JS_UNDEFINED;
}

/* ====================== 原生接口:sys 定时器 ====================== */

static void timer_release(app_js_inst_t *in, int idx)
{
    js_timer_t *t = &in->timers[idx];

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

    msg[0] = (uint8_t)(t - t->inst->timers);
    msg[1] = t->gen;
    app_js_post(t->inst, APP_JS_JOB_TIMER, APP_JS_NO_SLOT, msg, sizeof(msg));
}

static JSValue timer_add(JSContext *ctx, int argc, JSValueConst *argv, bool interval)
{
    app_js_inst_t *in = inst_of(ctx);
    esp_timer_create_args_t args = {
        .callback = timer_fire,
        .name = "js_tmr",
    };
    int32_t ms = 0;
    int i;
    esp_err_t err;

    if (in->stopping)
        return JS_ThrowInternalError(ctx, "script is stopping");
    if (argc < 2 || !JS_IsFunction(ctx, argv[0]) || JS_ToInt32(ctx, &ms, argv[1]) != 0 ||
        ms < 10 || ms > 86400000)
        return JS_ThrowTypeError(ctx, "setTimer(cb, ms): cb must be a function, ms in 10..86400000");
    for (i = 0; i < APP_JS_TIMERS; i++) {
        if (!in->timers[i].used)
            break;
    }
    if (i >= APP_JS_TIMERS)
        return JS_ThrowInternalError(ctx, "too many timers (%d)", APP_JS_TIMERS);

    args.arg = &in->timers[i];
    if (esp_timer_create(&args, &in->timers[i].timer) != ESP_OK)
        return JS_ThrowInternalError(ctx, "timer create failed");
    in->timers[i].cb = app_js_cb_hold(ctx, argv[0]);
    if (in->timers[i].cb == NULL) {
        esp_timer_delete(in->timers[i].timer);
        return JS_ThrowInternalError(ctx, "callback slots full");
    }
    in->timers[i].inst = in;
    in->timers[i].used = true;
    in->timers[i].interval = interval ? 1 : 0;
    in->timers[i].gen++;
    if (interval)
        err = esp_timer_start_periodic(in->timers[i].timer, (uint64_t)ms * 1000);
    else
        err = esp_timer_start_once(in->timers[i].timer, (uint64_t)ms * 1000);
    if (err != ESP_OK) {
        timer_release(in, i);   /* 不留占着槽的半成品 */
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
    app_js_inst_t *in = inst_of(ctx);
    int32_t id = 0;

    (void)this_val;
    if (argc < 1 || JS_ToInt32(ctx, &id, argv[0]) != 0 || id < 1 || id > APP_JS_TIMERS ||
        !in->timers[id - 1].used)
        return JS_FALSE;
    timer_release(in, id - 1);
    return JS_TRUE;
}

static JSValue sys_heap_used(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    app_js_inst_t *in = inst_of(ctx);
    JSMemoryUsage mu;

    (void)this_val;
    (void)argc;
    (void)argv;
    JS_ComputeMemoryUsage(in->rt, &mu);
    return JS_NewFloat64(ctx, (double)mu.malloc_size);
}

/* ====================== 原生接口:sys 事件 ====================== */

/* 暴露给脚本的事件:名字 / 总线事件号 / 载荷字节数。
 * 载荷 1/2/4 字节的转成数字给回调;结构体载荷的（对时、电量）暂给 undefined;
 * 本来就没有载荷的（闹钟列表变更 / 停铃 / 天气更新）回调没有参数。
 * 载荷是 C 字符串的（存储里改了的键名）记 EV_PLEN_STR:回调收到一个字符串参数,
 * 最多 APP_JS_JOB_MAX_PAYLOAD - 1 个字符（2026-12-24）。
 * 上下滑手势记 EV_PLEN_SWIPE:载荷是 4 字节 { 方向, 前台页的页面 id, x 低字节, x 高字节 },只投给画在
 * 前台那一页上的实例,回调收到一个对象参数 {dir: 'up' | 'down', scr, x},scr = 这个实例的 ui.slot
 * （2026-12-24 第二步,天气页上的上下滑;发方 = app_ui 的导航层;2026-12-25 起按页面 id 认实例） */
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
    { "swipe",          LL_EV_SWIPE,            EV_PLEN_SWIPE }, /* 对象 {dir, scr, x}:脚本页（天气 / 自定义）上的上下滑（2026-12-24 加,12-25 起所有脚本页） */
};

/* esp_event 的 sys_evt 任务栈很小:只查表、投作业（投给订阅者所在的那个实例） */
static void ev_handler(void *handler_ctx, esp_event_base_t base, int32_t id, void *data)
{
    js_sub_t *s = handler_ctx;
    uint8_t plen = 0;
    uint8_t type = APP_JS_JOB_EVENT;
    uint8_t slot = APP_JS_NO_SLOT;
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
        /* 手势只给画在前台那一页上的实例:别的屏的脚本收不到 */
        if (data == NULL || ((const uint8_t *)data)[1] != s->inst->page)
            return;
        type = APP_JS_JOB_SWIPE;
        plen = 4;
    }
    if (s->cb != NULL)
        slot = (uint8_t)cb_index(s->inst, s->cb);
    app_js_post(s->inst, type, slot, data, plen);
}

static JSValue sys_on(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    app_js_inst_t *in = inst_of(ctx);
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
    if (in->stopping)
        return JS_ThrowInternalError(ctx, "script is stopping");

    /* 同一个实例里每个事件只许订一次（脚本接口的规矩）;别的实例订同一个事件互不影响——
     * 事件总线那边按"处理函数 + 上下文"各算一个订阅（app_event_subscribe_inst,PROJECT_MEMORY #137） */
    for (slot = 0; slot < APP_JS_SUBS; slot++) {
        if (in->subs[slot].used && in->subs[slot].id == s_events[i].id)
            return JS_ThrowTypeError(ctx, "on(%s): already subscribed", s_events[i].name);
    }
    for (slot = 0; slot < APP_JS_SUBS; slot++) {
        if (!in->subs[slot].used)
            break;
    }
    if (slot >= APP_JS_SUBS)
        return JS_ThrowInternalError(ctx, "too many subscriptions (%d)", APP_JS_SUBS);

    in->subs[slot].cb = app_js_cb_hold(ctx, argv[1]);
    if (in->subs[slot].cb == NULL)
        return JS_ThrowInternalError(ctx, "callback slots full");
    in->subs[slot].inst = in;
    in->subs[slot].id = s_events[i].id;   /* 先登记再订阅:回调靠它查载荷长度,订阅那一下事件就可能来 */
    if (app_event_subscribe_inst(s_events[i].id, ev_handler, &in->subs[slot], &in->subs[slot].hdl) != ESP_OK) {
        app_js_cb_release(in->subs[slot].cb);
        in->subs[slot].cb = NULL;
        in->subs[slot].inst = NULL;
        return JS_ThrowInternalError(ctx, "subscribe failed");
    }
    in->subs[slot].used = true;
    return JS_TRUE;
}

/* ====================== 原生接口登记 ====================== */

static void set_fn(JSContext *ctx, JSValueConst obj, const char *name, JSCFunction *fn, int nargs)
{
    JS_SetPropertyStr(ctx, obj, name, JS_NewCFunction(ctx, fn, name, nargs));
}

/* 返回 false = 这个实例起不来（界面状态建不了:没有可画的页或内存不够）,脚本不跑 */
static bool register_natives(JSContext *ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue obj;
    bool ok;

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

    ok = app_js_ui_register(ctx);   /* 先建界面状态:后面 ui.* 的原生函数靠它 */
    if (!ok)
        ESP_LOGE(TAG, "[%s] ui API register failed", app_js_inst_of(ctx)->name);
    if (!app_js_net_register(ctx)) {
        ESP_LOGE(TAG, "[%s] net API register failed", app_js_inst_of(ctx)->name);
        ok = false;
    }
    if (!app_js_store_register(ctx)) {
        ESP_LOGE(TAG, "[%s] store API register failed", app_js_inst_of(ctx)->name);
        ok = false;
    }

    JS_FreeValue(ctx, global);
    return ok;
}

/* ====================== 脚本加载 ====================== */

/* 路径里的文件名（报错信息里用） */
static const char *file_base(const char *path)
{
    const char *slash = strrchr(path, '/');

    return (slash != NULL) ? slash + 1 : path;
}

/* 返回 true = *buf / *len 可用。*buf 指向 PSRAM 缓冲时用完要 heap_caps_free;
 * 指向内嵌脚本（flash 常量）时不用释放。*src = "littlefs" / "embedded"（日志用）。
 * 实例的 path 为 NULL 时只跑内嵌的;没有内嵌的（自定义槽位）板上那份不在就返回 false */
static bool load_script(app_js_inst_t *in, char **buf, size_t *len, const char **src)
{
    size_t size = 0;
    esp_err_t err = ESP_ERR_NOT_FOUND;

    if (in->path != NULL)
        err = app_storage_file_size(in->path, &size);

    *buf = NULL;
    *len = 0;
    if (in->embed_start == NULL && (err != ESP_OK || size == 0 || size > APP_JS_SCRIPT_MAX_BYTES)) {
        ESP_LOGE(TAG, "[%s] script %s missing (%s), instance idle", in->name, in->path ? in->path : "?",
                 esp_err_to_name(err));
        return false;
    }
    if (err == ESP_OK && size > APP_JS_SCRIPT_MAX_BYTES)
        ESP_LOGW(TAG, "[%s] script %s too large (%u B > %u), using embedded",
                 in->name, in->path, (unsigned)size, (unsigned)APP_JS_SCRIPT_MAX_BYTES);
    if (err == ESP_OK && size > 0 && size <= APP_JS_SCRIPT_MAX_BYTES) {
        char *p = heap_caps_malloc(size + 1, MALLOC_CAP_SPIRAM);
        if (p != NULL) {
            size_t got = size;
            if (app_storage_file_read(in->path, p, &got) == ESP_OK && got > 0) {
                p[got] = '\0';
                *buf = p;
                *len = got;
                *src = "littlefs";
                return true;
            }
            heap_caps_free(p);
        }
    }
    *buf = (char *)in->embed_start;
    *len = (size_t)(in->embed_end - in->embed_start);
    /* EMBED_TXTFILES 会在末尾补一个 NUL,它也算在长度里——不去掉引擎会把它当成多余的记号 */
    while (*len > 0 && (*buf)[*len - 1] == '\0')
        (*len)--;
    *src = "embedded";
    return true;
}

/* ====================== JS 任务 ====================== */

/* 事件作业要调的回调:槽位上的回调已放掉、或已被别的回调占用时返回 NULL */
static app_js_cb_t *event_job_cb(app_js_inst_t *in, const js_job_t *job)
{
    app_js_cb_t *cb;

    if (job->slot >= APP_JS_CB_SLOTS)
        return NULL;
    cb = &in->cbs[job->slot];
    return (cb->used && cb->gen == job->gen) ? cb : NULL;
}

static void handle_job(app_js_inst_t *in, const js_job_t *job)
{
    JSContext *ctx = in->ctx;
    JSValue argv[2];
    app_js_cb_t *cb;
    int argc = 0;
    int32_t num = 0;

    switch (job->type) {
    case APP_JS_JOB_EVENT:
        cb = event_job_cb(in, job);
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
            argv[0] = JS_NewInt32(ctx, num);
            argc = 1;
        }
        app_js_cb_call(cb, argc, argv);
        if (argc > 0)
            JS_FreeValue(ctx, argv[0]);
        break;
    case APP_JS_JOB_EVENT_STR: {
        char text[APP_JS_JOB_MAX_PAYLOAD + 1];

        cb = event_job_cb(in, job);
        if (cb == NULL || job->len > APP_JS_JOB_MAX_PAYLOAD)
            break;
        memcpy(text, job->payload, job->len);
        text[job->len] = '\0';
        argv[0] = JS_NewString(ctx, text);
        app_js_cb_call(cb, 1, argv);
        JS_FreeValue(ctx, argv[0]);
        break;
    }
    case APP_JS_JOB_SWIPE: {
        /* 载荷 4 字节 = { 方向 1 上滑 / 2 下滑, 前台页的页面 id, x 低字节, x 高字节 } → 对象 {dir, scr, x};
         * scr 给脚本的是这个实例自己的槽位号（ui.slot）,页面 id 只是投递用的 */
        const uint8_t *p = job->payload;
        int16_t x = 0;

        cb = event_job_cb(in, job);
        if (cb == NULL || job->len < 4)
            break;
        memcpy(&x, &p[2], sizeof(x));
        argv[0] = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, argv[0], "dir", JS_NewString(ctx, p[0] == 1 ? "up" : "down"));
        JS_SetPropertyStr(ctx, argv[0], "scr", JS_NewInt32(ctx, in->slot));
        JS_SetPropertyStr(ctx, argv[0], "x", JS_NewInt32(ctx, x));
        app_js_cb_call(cb, 1, argv);
        JS_FreeValue(ctx, argv[0]);
        break;
    }
    case APP_JS_JOB_TIMER: {
        uint8_t idx = job->payload[0];
        js_timer_t *t;
        app_js_cb_t *tcb;
        bool one_shot;

        if (idx >= APP_JS_TIMERS || job->len < 2 || !in->timers[idx].used ||
            in->timers[idx].gen != job->payload[1])
            break;   /* 已被清掉,或这个下标上已是另一只定时器 */
        t = &in->timers[idx];
        tcb = t->cb;
        one_shot = (t->interval == 0);
        app_js_cb_call(tcb, 0, NULL);
        /* 一次性的到点即放。回调里若 clearTimeout 自己又重挂,这个下标上已经是新的一只——认回调句柄,别误杀 */
        if (one_shot && t->used && t->cb == tcb)
            timer_release(in, idx);
        break;
    }
    case APP_JS_JOB_FETCH:
        app_js_net_fetch_done(in, job->payload[0]);
        break;
    default:
        break;
    }
}

/* 清空排队的微任务:Promise 的 then、async 函数 await 之后的那段靠它跑。
 * 返回 -1 = 这个微任务抛了异常且没人接:异常留在引擎里,不取走既不打日志也一直占着 */
static void drain_promise_jobs(app_js_inst_t *in)
{
    JSContext *ctx1;
    int r;

    if (in->rt == NULL)
        return;
    while ((r = JS_ExecutePendingJob(in->rt, &ctx1)) > 0) {
    }
    if (r < 0 && ctx1 != NULL)
        log_exception(in, ctx1);
}

/* js 任务栈用到过多深:开机后第一次空闲打一行,之后只在比上次记的更深 1KB 以上时再打 */
static void log_stack_hwm(app_js_inst_t *in)
{
    unsigned free_bytes = (unsigned)uxTaskGetStackHighWaterMark(NULL);   /* ESP-IDF 这里返回的是字节数 */

    if (free_bytes + 1024 < in->stack_free_low) {
        in->stack_free_low = free_bytes;
        ESP_LOGI(TAG, "[%s] js stack: %u B used at the deepest point (task stack %u B)",
                 in->name, (unsigned)JS_TASK_STACK - free_bytes, (unsigned)JS_TASK_STACK);
    }
}

/* 自己的顶层代码跑完了:放下一个实例起来（接力启动） */
static void inst_next_go(app_js_inst_t *in)
{
    if (in->next != NULL && in->next->go != NULL)
        xSemaphoreGive(in->next->go);
}

static void inst_stop(app_js_inst_t *in);   /* 定义在 js_task 后面（顺序和道理写在那儿） */

static void js_task(void *arg)
{
    app_js_inst_t *in = arg;
    js_job_t job;
    char *script;
    size_t len = 0;
    const char *src = "?";
    const char *fname;
    JSMemoryUsage mu;
    JSValue ret;

    /* 接力启动:等上一个实例跑完顶层代码 */
    if (in->go != NULL)
        xSemaphoreTake(in->go, portMAX_DELAY);

    in->rt = JS_NewRuntime2(&s_eng_alloc, NULL);
    if (in->rt == NULL) {
        ESP_LOGE(TAG, "[%s] engine init failed, script disabled; idling until stopped", in->name);
        inst_next_go(in);
        goto idle;   /* 不删自己:实例还登记在表里,任务进循环等 STOP——否则之后停不掉、也换不了脚本（2026-12-25 上板踩过） */
    }
    /* 引擎默认上限远大于任务栈——深递归、套得深的表达式会在越界检查生效前冲破栈,必须压到任务栈以内（#113） */
    JS_SetMaxStackSize(in->rt, JS_ENGINE_STACK_BYTES);
    JS_SetMemoryLimit(in->rt, JS_HEAP_LIMIT_BYTES);
    JS_SetInterruptHandler(in->rt, js_interrupt, in);
    JS_SetHostPromiseRejectionTracker(in->rt, promise_rejection_tracker, in);
    in->ctx = JS_NewContext(in->rt);
    if (in->ctx == NULL) {
        ESP_LOGE(TAG, "[%s] context init failed, script disabled; idling until stopped", in->name);
        JS_FreeRuntime(in->rt);
        in->rt = NULL;
        inst_next_go(in);
        goto idle;
    }
    JS_SetContextOpaque(in->ctx, in);
    if (!register_natives(in->ctx)) {
        ESP_LOGE(TAG, "[%s] natives not registered, script disabled; idling until stopped", in->name);
        JS_FreeContext(in->ctx);
        in->ctx = NULL;
        JS_FreeRuntime(in->rt);
        in->rt = NULL;
        inst_next_go(in);
        goto idle;
    }

    if (!load_script(in, &script, &len, &src)) {
        app_js_ui_notice(in, "脚本文件不在");   /* 板上那份没了（开机查过、这之间被删了）:这一页留一行提示,实例空转 */
        inst_next_go(in);
        goto idle;
    }
    in->slice_start_us = esp_timer_get_time();
    /* 报错信息里的文件名跟着真实来源走:内嵌的用它自己的名字,板上的用路径里的文件名 */
    fname = (in->embed_name != NULL && script == in->embed_start) ? in->embed_name : file_base(in->path);
    ret = JS_Eval(in->ctx, script, len, fname, JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(ret)) {
        ESP_LOGE(TAG, "[%s] script (%s) failed to run", in->name, src);
        log_exception(in, in->ctx);
        app_js_ui_notice(in, "脚本出错，详细原因看开机日志");   /* 否则这一页一片空白,看不出是哪一环没起来 */
    } else {
        in->last_error[0] = '\0';
        JS_ComputeMemoryUsage(in->rt, &mu);
        ESP_LOGI(TAG, "[%s] ready: script %s (%u B), engine heap %d B in %d blocks",
                 in->name, src, (unsigned)len, (int)mu.malloc_size, (int)mu.malloc_count);
    }
    JS_FreeValue(in->ctx, ret);
    drain_promise_jobs(in);
    if (script != NULL && script != in->embed_start)
        heap_caps_free(script);

    inst_next_go(in);   /* 顶层代码跑完:放下一个实例起来 */

idle:
    /* 上面几种"没起来"的情形也到这儿:没有引擎,作业一律丢,只等 STOP（上传 / 关开关 / 删除都走它） */
    for (;;) {
        if (xQueueReceive(in->job_q, &job, pdMS_TO_TICKS(JS_IDLE_GC_MS)) != pdTRUE) {
            if (in->rt != NULL)
                JS_RunGC(in->rt);   /* 空闲:收一遍循环引用 */
            log_stack_hwm(in);
            if (in->dropped != in->dropped_logged) {
                ESP_LOGW(TAG, "[%s] %u jobs dropped (queue full) so far", in->name, (unsigned)in->dropped);
                in->dropped_logged = in->dropped;
            }
            continue;
        }
        in->slice_start_us = esp_timer_get_time();
        if (job.type == APP_JS_JOB_STOP) {
            inst_stop(in);   /* 不回来了:这个任务收干净后挂起自己,等请求方收尸 */
            return;
        }
        if (in->ctx != NULL)
            handle_job(in, &job);
        drain_promise_jobs(in);
    }
}

/* ====================== 实例的停止 ====================== */

/* 停实例要收的东西:事件订阅、定时器、回调句柄、在途的取网页、引擎、这一页上的控件、任务自己。
 * 顺序定死——先让它不再接新活,再收在途的,最后释放引擎和控件:
 *   1. stopping 置位:脚本回调里再 setTimeout / on / fetch 都抛异常（回调还会跑,但重挂不上了）;
 *   2. 退订全部事件、放掉订阅的回调句柄（此后系统事件不再投进来）;
 *   3. 停掉全部定时器（排队中的到期作业靠代次作废,处理时自己丢）;
 *   4. 等在途的取网页回来:它们回来要调脚本的回调,引擎还在才调得了;等的期间照常处理队列。
 *      最多等 JS_STOP_WAIT_MS,超时的那些 detach——结果不再回传,取网页任务自己收尾;
 *   5. 清队列里剩下的作业（取网页结果那种按孤儿收回槽位）、放掉全部回调句柄,再释放引擎;
 *   6. 清这一页的控件、注销界面状态;
 *   7. 放接力链上的下一个,给 dead 信号,挂起自己——栈和 TCB 要等请求方用 vTaskDeleteWithCaps 回收
 *      （自己不能释放自己正跑着的栈）。 */
#define JS_STOP_WAIT_MS   20000

static void inst_stop(app_js_inst_t *in)
{
    js_job_t job;
    int64_t deadline;
    int i;

    in->stopping = true;
    for (i = 0; i < APP_JS_SUBS; i++) {
        if (in->subs[i].used) {
            app_event_unsubscribe_inst(in->subs[i].id, in->subs[i].hdl);
            app_js_cb_release(in->subs[i].cb);
            in->subs[i].cb = NULL;
            in->subs[i].used = false;
        }
    }
    for (i = 0; i < APP_JS_TIMERS; i++)
        timer_release(in, i);

    deadline = esp_timer_get_time() + (int64_t)JS_STOP_WAIT_MS * 1000;
    while (app_js_net_inflight(in) > 0 && esp_timer_get_time() < deadline) {
        if (xQueueReceive(in->job_q, &job, pdMS_TO_TICKS(50)) != pdTRUE)
            continue;
        in->slice_start_us = esp_timer_get_time();
        if (in->ctx != NULL)
            handle_job(in, &job);
        drain_promise_jobs(in);
    }
    app_js_net_detach(in);

    /* 清队列:取网页结果那一种不能直接丢——detach 之后才投出来的结果,槽位、正文和挂起的取网页任务还占着,
     * 交给 app_js_net_fetch_done 按孤儿收回去（2026-12-26 以前这里一律丢,漏一个槽 + 8KB 正文 + 12KB 栈） */
    while (xQueueReceive(in->job_q, &job, 0) == pdTRUE) {
        if (job.type == APP_JS_JOB_FETCH)
            app_js_net_fetch_done(in, job.payload[0]);
    }
    for (i = 0; i < APP_JS_CB_SLOTS; i++) {
        if (in->cbs[i].used)
            app_js_cb_release(&in->cbs[i]);
    }
    if (in->ctx != NULL) {
        JS_FreeContext(in->ctx);
        in->ctx = NULL;
    }
    if (in->rt != NULL) {       /* 没起来的实例（引擎 / 上下文 / 原生接口没成）这两样本来就是空的 */
        JS_FreeRuntime(in->rt);
        in->rt = NULL;
    }
    app_js_ui_stop(in);
    ESP_LOGI(TAG, "[%s] stopped", in->name);
    inst_next_go(in);
    if (in->dead != NULL)
        xSemaphoreGive(in->dead);
    for (;;) {
        vTaskSuspend(NULL);   /* 等收尸;请求方删任务时若已在挂起态就直接删 */
    }
}

/* ====================== 实例的建立 ====================== */

static void inst_free(app_js_inst_t *in)
{
    if (in->job_q != NULL)
        vQueueDelete(in->job_q);
    if (in->go != NULL)
        vSemaphoreDelete(in->go);
    if (in->dead != NULL)
        vSemaphoreDelete(in->dead);
    heap_caps_free(in->cbs);
    heap_caps_free(in->timers);
    heap_caps_free(in->subs);
    heap_caps_free(in->task_mem);
    heap_caps_free(in);
}

/* 表里第一个空位 */
static int inst_free_idx(void)
{
    for (int i = 0; i < APP_JS_MAX_INSTANCES; i++) {
        if (s_inst[i] == NULL)
            return i;
    }
    return -1;
}

/* 建一个实例。chained = true:任务起来后先阻塞在接力信号量上,等上一个实例放（开机用,第一个由 app_js_init 放）;
 * chained = false:建好就跑（运行中起自定义槽位用）。失败返回 NULL,里面分配过的都已放掉 */
static app_js_inst_t *inst_create(const app_js_src_t *cfg, bool chained)
{
    app_js_inst_t *in = heap_caps_calloc(1, sizeof(*in), MALLOC_CAP_SPIRAM);
    esp_err_t err;
    int idx = inst_free_idx();

    if (in == NULL)
        return NULL;
    if (idx < 0) {
        heap_caps_free(in);
        return NULL;
    }
    in->name = cfg->name;
    in->idx = (uint8_t)idx;
    in->slot = cfg->slot;
    in->page = cfg->page;
    snprintf(in->dir, sizeof(in->dir), "%s/%s", APP_JS_STORE_ROOT, cfg->name);   /* /store/js/<实例名> */
    in->embed_start = cfg->embed_start;
    in->embed_end = cfg->embed_end;
    in->embed_name = cfg->embed_name;
    in->path = cfg->path;
    in->stack_free_low = UINT32_MAX;
    in->slice_start_us = esp_timer_get_time();
    in->last_yield_us = in->slice_start_us;
    in->job_q = xQueueCreate(JS_JOB_QUEUE_LEN, sizeof(js_job_t));
    in->cbs = heap_caps_calloc(APP_JS_CB_SLOTS, sizeof(*in->cbs), MALLOC_CAP_SPIRAM);
    in->timers = heap_caps_calloc(APP_JS_TIMERS, sizeof(*in->timers), MALLOC_CAP_SPIRAM);
    in->subs = heap_caps_calloc(APP_JS_SUBS, sizeof(*in->subs), MALLOC_CAP_SPIRAM);
    in->go = xSemaphoreCreateBinary();
    /* 任务内存块放内部 RAM:里面的 TCB（StaticTask_t）FreeRTOS 要求在内部 RAM */
    in->task_mem = heap_caps_calloc(1, sizeof(*in->task_mem), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (in->job_q == NULL || in->cbs == NULL || in->timers == NULL || in->subs == NULL ||
        in->go == NULL || in->task_mem == NULL) {
        inst_free(in);
        return NULL;
    }
    /* 这个实例的键值存储目录要在:store.set 写文件不会自动建父目录 */
    err = app_storage_dir_create(in->dir);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "[%s] store dir %s unusable: %s", in->name, in->dir, esp_err_to_name(err));
        inst_free(in);
        return NULL;
    }
    if (bsp_task_create_psram_stack(js_task, in->name, JS_TASK_STACK, in, JS_TASK_PRIO, in->task_mem) != pdPASS) {
        inst_free(in);
        return NULL;
    }
    in->task = xTaskGetHandle(in->name);   /* 收尸用;bsp 的建任务函数不回句柄,按任务名找（名字唯一） */
    s_inst[idx] = in;
    s_inst_count++;
    if (!chained)
        xSemaphoreGive(in->go);
    return in;
}

static uint8_t custom_mask_read(void);
static void custom_pages_update(void);

esp_err_t app_js_init(void)
{
    /* 开哪些实例:天气 4 个（第 0~3 屏,ui.slot 0~3,画在页面 id UI_PAGE_ID_WEATHER+0..3 上）,开机一律建满——
     * 没分到地点的空转（脚本按 ui.slot 在地点库里找地点,找不到就不取数）,这样运行中增减地点只是重排页面,
     * 不用现场新建或销毁引擎。都跑内嵌的 weather.js */
    static const app_js_src_t k_sources[] = {
        { .name = "wx0", .slot = 0, .page = UI_PAGE_ID_WEATHER + 0,
          .embed_start = js_embed_script_start, .embed_end = js_embed_script_end,
          .embed_name = "weather.js", .path = NULL },
        { .name = "wx1", .slot = 1, .page = UI_PAGE_ID_WEATHER + 1,
          .embed_start = js_embed_script_start, .embed_end = js_embed_script_end,
          .embed_name = "weather.js", .path = NULL },
        { .name = "wx2", .slot = 2, .page = UI_PAGE_ID_WEATHER + 2,
          .embed_start = js_embed_script_start, .embed_end = js_embed_script_end,
          .embed_name = "weather.js", .path = NULL },
        { .name = "wx3", .slot = 3, .page = UI_PAGE_ID_WEATHER + 3,
          .embed_start = js_embed_script_start, .embed_end = js_embed_script_end,
          .embed_name = "weather.js", .path = NULL },
    };
    app_js_inst_t *prev = NULL;
    esp_err_t err;

    if (s_inited)
        return ESP_OK;

    /* 脚本目录要在:file_write 不会自动建父目录,目录不存在谁都放不进脚本。
     * LittleFS 没挂上时返回 INVALID_STATE,app_storage 那边已经报过,这里不重复 */
    err = app_storage_dir_create(APP_JS_SCRIPT_DIR);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
        ESP_LOGW(TAG, "script dir %s unusable: %s", APP_JS_SCRIPT_DIR, esp_err_to_name(err));
    /* 键值存储搬文件之后的搬迁（老的天气缓存在 NVS 里）:文件系统没挂上就跳过,下次开机再搬 */
    if (err == ESP_OK || err == ESP_ERR_INVALID_STATE)
        app_js_store_migrate();

    /* 界面这边要先在显示任务里备好"按帧应用"的队列与定时器 */
    err = app_js_ui_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ui init failed: %s", esp_err_to_name(err));
        return err;
    }

    s_inst_count = 0;
    for (size_t i = 0; i < sizeof(k_sources) / sizeof(k_sources[0]) && i < APP_JS_MAX_INSTANCES; i++) {
        app_js_inst_t *in = inst_create(&k_sources[i], true);

        if (in == NULL) {
            ESP_LOGE(TAG, "init failed: instance '%s' not created, scripts disabled", k_sources[i].name);
            break;
        }
        if (prev != NULL)
            prev->next = in;
        prev = in;
    }
    if (prev == NULL)
        return ESP_ERR_NO_MEM;

    /* 自定义槽位:开关开着、板上脚本在的各起一个实例（排在天气后面接力） */
    s_custom_mask = custom_mask_read();
    for (int k = 0; k < APP_JS_CUSTOM_SLOTS; k++) {
        if (!(s_custom_mask & (1u << k)))
            continue;
        char path[40];
        size_t size = 0;
        if (app_js_custom_path(path, sizeof(path), k) != ESP_OK)
            continue;
        if (app_storage_file_size(path, &size) != ESP_OK || size == 0 || size > APP_JS_SCRIPT_MAX_BYTES) {
            ESP_LOGI(TAG, "custom slot %d: switch on but no usable script, skipped", k);
            continue;
        }
        const app_js_src_t cfg = {
            .name = k_custom_names[k], .slot = (uint8_t)k, .page = (uint8_t)(UI_PAGE_ID_CUSTOM + k),
            .embed_start = NULL, .embed_end = NULL, .embed_name = NULL, .path = NULL,
        };
        app_js_inst_t *in = inst_create(&cfg, true);
        if (in == NULL) {
            ESP_LOGE(TAG, "custom slot %d: instance not created", k);
            break;
        }
        snprintf(in->path_buf, sizeof(in->path_buf), "%s", path);
        in->path = in->path_buf;
        prev->next = in;
        prev = in;
    }
    custom_pages_update();   /* 起来了的槽位,它们的页面进导航 */

    xSemaphoreGive(s_inst[0]->go);   /* 第一个实例不用等谁 */
    ESP_LOGI(TAG, "%d script instance(s), custom slots 0x%x", s_inst_count, app_js_custom_pages());
    s_inited = true;
    return ESP_OK;
}

/* ---- 自定义槽位的运行中起 / 停（2026-12-25,设备管理页拨开关 / 传脚本 / 删脚本时调）---- */

/* 槽位 k 现在在跑的实例;没在跑 NULL */
static app_js_inst_t *custom_inst(int slot)
{
    for (int i = 0; i < APP_JS_MAX_INSTANCES; i++) {
        app_js_inst_t *in = s_inst[i];
        if (in != NULL && in->name != NULL && in->name[0] == 'c' && in->slot == slot)
            return in;
    }
    return NULL;
}

/* 在跑的自定义槽位位图（第 X 位 = 槽位 X 有页面） */
uint8_t app_js_custom_pages(void)
{
    uint8_t mask = 0;

    for (int k = 0; k < APP_JS_CUSTOM_SLOTS; k++) {
        if (custom_inst(k) != NULL)
            mask |= (uint8_t)(1u << k);
    }
    return mask;
}

static void custom_pages_update(void)
{
    app_ui_set_custom_pages(app_js_custom_pages());
}

bool app_js_custom_running(int slot)
{
    return custom_inst(slot) != NULL;
}

bool app_js_custom_error(int slot, char *out, size_t cap)
{
    const app_js_inst_t *in = custom_inst(slot);

    if (in == NULL || in->last_error[0] == '\0' || out == NULL || cap == 0)
        return false;
    strlcpy(out, in->last_error, cap);
    return true;
}

/* 起一个槽位:板上脚本在才起。起来后它的页面进导航 */
esp_err_t app_js_custom_start(int slot)
{
    char path[40];
    size_t size = 0;
    esp_err_t err;

    if (slot < 0 || slot >= APP_JS_CUSTOM_SLOTS)
        return ESP_ERR_INVALID_ARG;
    if (custom_inst(slot) != NULL)
        return ESP_OK;                    /* 已经在跑 */
    err = app_js_custom_path(path, sizeof(path), slot);
    if (err != ESP_OK)
        return err;
    if (app_storage_file_size(path, &size) != ESP_OK || size == 0 || size > APP_JS_SCRIPT_MAX_BYTES)
        return ESP_ERR_NOT_FOUND;
    const app_js_src_t cfg = {
        .name = k_custom_names[slot], .slot = (uint8_t)slot, .page = (uint8_t)(UI_PAGE_ID_CUSTOM + slot),
        .embed_start = NULL, .embed_end = NULL, .embed_name = NULL, .path = NULL,
    };
    app_js_inst_t *in = inst_create(&cfg, false);
    if (in == NULL)
        return ESP_ERR_NO_MEM;
    snprintf(in->path_buf, sizeof(in->path_buf), "%s", path);
    in->path = in->path_buf;
    custom_pages_update();
    ESP_LOGI(TAG, "[%s] starting (%u B)", in->name, (unsigned)size);
    return ESP_OK;
}

/* 停一个槽位:投一条 STOP 作业,等它的任务收干净（最多 JS_STOP_WAIT_MS + 5 秒）,然后收尸。
 * 没在跑直接成功。等不到（不该发生）返回 TIMEOUT、实例留着,别再碰它 */
esp_err_t app_js_custom_stop(int slot)
{
    app_js_inst_t *in;
    esp_err_t err = ESP_OK;

    if (slot < 0 || slot >= APP_JS_CUSTOM_SLOTS)
        return ESP_ERR_INVALID_ARG;
    in = custom_inst(slot);
    if (in == NULL)
        return ESP_OK;
    if (in->dead == NULL) {                       /* 上一次停超时留下的就接着用,别再建一个（漏） */
        in->dead = xSemaphoreCreateBinary();
        if (in->dead == NULL)
            return ESP_ERR_NO_MEM;
    }
    /* 作业队列满不能丢:它的任务一直在消化,等一等再投（最多 4 秒） */
    bool posted = false;
    for (int tries = 0; tries < 200 && !posted; tries++) {
        posted = app_js_post(in, APP_JS_JOB_STOP, APP_JS_NO_SLOT, NULL, 0);
        if (!posted)
            vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (!posted || xSemaphoreTake(in->dead, pdMS_TO_TICKS(JS_STOP_WAIT_MS + 5000)) != pdTRUE) {
        ESP_LOGE(TAG, "[%s] stop timed out, instance left alone", in->name);
        return ESP_ERR_TIMEOUT;
    }
    /* 收尸:先摘掉表里的登记,再删任务（栈和 TCB 由 vTaskDeleteWithCaps 当场回收——它把 xTaskCreateStatic
     * 用的那两块内存都 free 掉了,TCB 那块就是 task_mem,后面不能再放一遍,2026-12-25 上板踩过:tlsf 双重释放）,
     * 最后释放实例 */
    s_inst[in->idx] = NULL;
    s_inst_count--;
    /* 接力链上把它摘掉:开机时各实例 next 串成一条,别的实例的 next 若还指着它,以后 inst_next_go()
     * 会摸到已释放的内存、把野指针当信号量 give（2026-12-25 真机:连着关两个槽位板子就崩——
     * xQueueGenericSend 的断言;链条只在开机接力时有用,摘掉不影响别的） */
    for (int i = 0; i < APP_JS_MAX_INSTANCES; i++) {
        if (s_inst[i] != NULL && s_inst[i] != in && s_inst[i]->next == in)
            s_inst[i]->next = in->next;
    }
    custom_pages_update();
    vTaskDeleteWithCaps(in->task);
    in->task_mem = NULL;
    inst_free(in);
    return err;
}

/* 换脚本:停了再起 */
esp_err_t app_js_custom_restart(int slot)
{
    esp_err_t err = app_js_custom_stop(slot);

    return (err == ESP_OK) ? app_js_custom_start(slot) : err;
}

esp_err_t app_js_custom_path(char *out, size_t cap, int slot)
{
    int n;

    if (out == NULL || cap == 0 || slot < 0 || slot >= APP_JS_CUSTOM_SLOTS)
        return ESP_ERR_INVALID_ARG;
    n = snprintf(out, cap, "%s/custom%d.js", APP_JS_SCRIPT_DIR, slot);
    return (n > 0 && (size_t)n < cap) ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

uint8_t app_js_custom_mask(void)
{
    return s_custom_mask;
}

esp_err_t app_js_custom_set_switch(int slot, bool on)
{
    uint8_t mask;
    esp_err_t err;

    if (slot < 0 || slot >= APP_JS_CUSTOM_SLOTS)
        return ESP_ERR_INVALID_ARG;
    mask = on ? (uint8_t)(s_custom_mask | (1u << slot)) : (uint8_t)(s_custom_mask & ~(1u << slot));
    err = app_storage_nvs_set_blob_async(APP_JS_CUSTOM_NS, APP_JS_CUSTOM_KEY, &mask, 1);   /* 设置类存储:异步写 */
    if (err == ESP_OK)
        s_custom_mask = mask;
    return err;
}

esp_err_t app_js_custom_delete(int slot)
{
    char path[40];
    esp_err_t err;

    err = app_js_custom_path(path, sizeof(path), slot);
    if (err != ESP_OK)
        return err;
    err = app_storage_file_delete(path);
    return (err == ESP_ERR_NOT_FOUND) ? ESP_OK : err;
}

/* 开关位图从 NVS 读;没有（第一次开机）/ 坏了 = 全关 */
static uint8_t custom_mask_read(void)
{
    uint8_t mask = 0;
    size_t len = 1;

    if (app_storage_nvs_get_blob(APP_JS_CUSTOM_NS, APP_JS_CUSTOM_KEY, &mask, &len) == ESP_OK && len == 1)
        return mask & 0x0F;
    return 0;
}
