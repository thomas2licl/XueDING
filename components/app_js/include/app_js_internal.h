/* app_js_internal — app_js 各模块之间的内部接口（app_js.c 核心 / app_js_ui.c / app_js_net.c / app_js_store.c）
 *
 * 2026-12-25 起运行时是多实例的:一个脚本一个实例（app_js_inst_t）——自己的 js 任务、引擎、作业队列、
 * 回调 / 定时器 / 订阅表。原生函数拿到 JSContext 后先 app_js_inst_of(ctx) 找回自己的实例;
 * 每个实例的引擎只在自己的 js 任务里跑。 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_timer.h"

#include "quickjs.h"
#include "bsp_task.h"
#include "app_event.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_JS_MAX_INSTANCES    8     /* 最多 4 个天气 + 4 个自定义（设计/自定义界面与脚本槽位设计.md §4.1） */
#define APP_JS_CB_SLOTS         32    /* 回调句柄槽:事件订阅 + 定时器 + 取网页共用（每个实例一份） */
#define APP_JS_TIMERS           12
#define APP_JS_SUBS             12
#define APP_JS_ERR_MAX          160   /* 实例记的"最近一次出错"首行,设备管理页的状态接口给 AI 看 */
#define APP_JS_DIR_MAX          24    /* "/store/js/wx0" 这种实例目录的长度上限 */

/* ---- 回调句柄:C 侧长期持有的 JS 函数值 ----
 * 只能在持有它的那个实例的 js 任务里拿、调、放;模块不自己保存 JSValue。 */
typedef struct app_js_cb app_js_cb_t;

typedef struct app_js_inst app_js_inst_t;
struct js_ui;                                 /* app_js_ui.c 的每实例界面状态（操作队列 / 控件表 / 根容器） */

typedef struct {
    esp_timer_handle_t timer;
    app_js_cb_t *cb;
    app_js_inst_t *inst;        /* 到点时要把作业投回谁的队列 */
    uint8_t used;
    uint8_t interval;
    uint8_t gen;    /* 下标每被新定时器占用一次就 +1:排队中的旧到期作业凭它作废 */
} js_timer_t;

typedef struct {
    ll_event_id_t id;
    app_js_cb_t *cb;
    app_js_inst_t *inst;
    esp_event_handler_instance_t hdl;   /* 事件总线按实例登记拿到的句柄,注销用 */
    uint8_t used;
} js_sub_t;

struct app_js_inst {
    const char *name;            /* 实例名:日志前缀、任务名（"wx0" / "c2"） */
    uint8_t idx;                 /* 实例下标 0~7:app_js_ui 的每实例表按它放 */
    uint8_t slot;                /* 脚本看到的 ui.slot（0~3）;swipe 事件里的 scr 也是它 */
    uint8_t page;                /* 画在哪一页上（UI_PAGE_ID_*）;上下滑只投给画在前台那一页上的实例 */
    struct js_ui *ui;            /* 界面状态（app_js_ui.c 建,PSRAM）;ui.* 的原生函数用 */
    char dir[APP_JS_DIR_MAX];    /* 这个实例的键值存储目录 /store/js/<实例名>（app_js_store.c 用） */
    const char *embed_start;     /* 这个实例的内嵌脚本（flash 常量） */
    const char *embed_end;
    const char *embed_name;      /* 内嵌脚本的文件名,报错信息里用 */
    const char *path;            /* 板上脚本的路径:存在就跑它;NULL = 只跑内嵌的 */
    char path_buf[40];           /* 路径要现场拼的时候（自定义槽位）放这儿,path 指过来 */
    char last_error[APP_JS_ERR_MAX];    /* 最近一次出错的首行;脚本正常跑起来时清空。只有 js 任务写 */

    JSRuntime *rt;               /* 以下都只在 js 任务里碰 */
    JSContext *ctx;
    QueueHandle_t job_q;
    app_js_cb_t *cbs;
    js_timer_t *timers;
    js_sub_t *subs;
    int64_t slice_start_us;
    int64_t last_yield_us;
    uint32_t dropped;
    uint32_t dropped_logged;
    unsigned stack_free_low;     /* js 任务栈"最少剩多少"的最低纪录,只往下走 */

    SemaphoreHandle_t go;        /* 接力启动:上一个实例跑完顶层代码才放自己起来 */
    app_js_inst_t *next;         /* 自己跑完顶层代码后放谁起来 */
    bsp_task_psram_mem_t *task_mem;   /* 内部 RAM:里面的 TCB 必须在内部 RAM */
    volatile bool stopping;      /* 正在停:natives 不再接新活（定时器 / 订阅 / 取网页） */
    SemaphoreHandle_t dead;      /* 停完了给一下,请求方来收尸（删任务、释放实例）;NULL = 没人等 */
    TaskHandle_t task;           /* 自己的任务句柄,收尸用 */
};

/* 原生函数第一步:上下文 → 自己的实例 */
app_js_inst_t *app_js_inst_of(JSContext *ctx);

app_js_cb_t *app_js_cb_hold(JSContext *ctx, JSValueConst v);       /* 不是函数返回 NULL */
bool app_js_cb_call(app_js_cb_t *cb, int argc, JSValueConst *argv); /* 异常只记日志 */
void app_js_cb_release(app_js_cb_t *cb);

/* ---- 作业:别的任务 / 回调上下文用它叫醒某个实例的 js 任务 ----
 * 任意任务可调;载荷被拷贝;队列满则丢弃并计数,返回 false。
 * "丢了只是漏一次"的消息（定时器、事件）可以直接走这里;带了资源要收回的回传消息
 * （取网页结果）必须自己重投,否则资源永远收不回（PROJECT_MEMORY #109）。回调类作业须在 JS 任务里处理。 */
#define APP_JS_JOB_MAX_PAYLOAD  12
#define APP_JS_NO_SLOT          0xFF
#define APP_JS_JOB_EVENT        2   /* 系统事件:调 slot 槽的回调,载荷转成数字参数 */
#define APP_JS_JOB_TIMER        3   /* 定时器:载荷 = { 定时器下标, 代次 } */
#define APP_JS_JOB_FETCH        4   /* 取网页结束:载荷 = 请求槽下标 */
#define APP_JS_JOB_EVENT_STR    5   /* 系统事件、载荷是字符串（如存储里改了的键名）:调 slot 槽的回调,载荷转成一个字符串参数 */
#define APP_JS_JOB_SWIPE        6   /* 页面上下滑手势（LL_EV_SWIPE 的 4 字节载荷,只投给画在前台那一页上的实例）:调 slot 槽的回调,载荷转成一个对象 {dir, scr, x},scr = 这个实例的 slot */
#define APP_JS_JOB_STOP         7   /* 停掉这个实例（运行中关开关 / 删脚本）:js 任务里走 inst_stop,跑完这个任务就没了 */

typedef struct {
    uint8_t type;
    uint8_t slot;
    uint8_t gen;
    uint8_t len;
    uint8_t payload[APP_JS_JOB_MAX_PAYLOAD];
} js_job_t;

bool app_js_post(app_js_inst_t *in, uint8_t type, uint8_t slot, const void *payload, size_t len);

/* ---- 各模块向全局对象登记原生接口（核心在建好上下文后调,只在该实例的 js 任务里）----
 * app_js_ui_register 顺手给这个实例建界面状态:操作队列、控件表、挂在它那一页上的根容器 */
bool app_js_ui_register(JSContext *ctx);
bool app_js_net_register(JSContext *ctx);
bool app_js_store_register(JSContext *ctx);

/* 键值存储搬文件之后的搬迁（app_js_init 在建实例之前调一次,幂等）:老的 NVS js/wx、wxd、wxloc
 * 是天气缓存的三个键 → 搬到 /store/js/wx0/ 下的同名文件,再清掉 NVS 里的。返回错误只影响这次搬迁 */
esp_err_t app_js_store_migrate(void);

/* 界面这边要在显示任务里按帧应用:核心在起实例前调它建那个 LVGL 定时器（须在 app_ui_init 之后） */
esp_err_t app_js_ui_start(void);

/* 脚本没跑起来时在这个实例那一页的中间放一行提示（js 任务里调） */
void app_js_ui_notice(app_js_inst_t *in, const char *text);

/* 停实例的第二步（js 任务里调,引擎已经放掉之后）:注销界面状态、删掉这一页上脚本的控件、释放。
 * 拿不到 LVGL 锁时只注销、不释放（漏一份队列,记日志） */
void app_js_ui_stop(app_js_inst_t *in);

/* 取网页结束的收尾（js 任务里调,由核心在处理 APP_JS_JOB_FETCH 时转过来）。
 * 这个槽已经被 detach（孤儿）时,在这里把取网页任务、正文、槽位收回去 */
void app_js_net_fetch_done(app_js_inst_t *in, int idx);

/* 停实例时用（js 任务里调）:这个实例还有几个取网页在途;等不及了就 app_js_net_detach——
 * 在途的那些结果不再回传,取网页任务自己收尾并等收尸（结果已经投出来的由 fetch_done 收）。
 * 两个都在 app_js_net.c 的槽位自旋锁里扫 */
int app_js_net_inflight(const app_js_inst_t *in);
void app_js_net_detach(app_js_inst_t *in);

#ifdef __cplusplus
}
#endif
