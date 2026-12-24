/* app_js_internal — app_js 各模块之间的内部接口（app_js.c 核心 / app_js_ui.c / app_js_net.c / app_js_store.c） */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "quickjs.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 回调句柄:C 侧长期持有的 JS 函数值 ----
 * 只能在 JS 任务里拿、调、放;模块不自己保存 JSValue。 */
typedef struct app_js_cb app_js_cb_t;

app_js_cb_t *app_js_cb_hold(JSValueConst v);                        /* 不是函数返回 NULL */
bool app_js_cb_call(app_js_cb_t *cb, int argc, JSValueConst *argv); /* 异常只记日志 */
void app_js_cb_release(app_js_cb_t *cb);

/* ---- 作业:别的任务 / 回调上下文用它叫醒 JS 任务 ----
 * 任意任务可调;载荷被拷贝;队列满则丢弃并计数,返回 false。
 * "丢了只是漏一次"的消息（定时器、事件）可以直接走这里;带了资源要收回的回传消息
 * （取网页结果）必须自己重投,否则资源永远收不回（PROJECT_MEMORY #109）。回调类作业须在 JS 任务里处理。 */
#define APP_JS_JOB_MAX_PAYLOAD  12
#define APP_JS_NO_SLOT          0xFF
#define APP_JS_JOB_EVENT        2   /* 系统事件:调 slot 槽的回调,载荷转成数字参数 */
#define APP_JS_JOB_TIMER        3   /* 定时器:载荷 = { 定时器下标, 代次 } */
#define APP_JS_JOB_FETCH        4   /* 取网页结束:载荷 = 请求槽下标 */
#define APP_JS_JOB_EVENT_STR    5   /* 系统事件、载荷是字符串（如存储里改了的键名）:调 slot 槽的回调,载荷转成一个字符串参数 */
#define APP_JS_JOB_SWIPE        6   /* 页面上下滑手势（LL_EV_SWIPE 的 4 字节载荷）:调 slot 槽的回调,载荷转成一个对象 {dir, scr, x} */

typedef struct {
    uint8_t type;
    uint8_t slot;
    uint8_t gen;
    uint8_t len;
    uint8_t payload[APP_JS_JOB_MAX_PAYLOAD];
} js_job_t;

bool app_js_post(uint8_t type, uint8_t slot, const void *payload, size_t len);

/* 当前上下文（仅 JS 任务里有效;引擎没起来时为 NULL） */
JSContext *app_js_ctx(void);

/* ---- 各模块向全局对象登记原生接口（核心在建好上下文后调,只在 JS 任务里）---- */
bool app_js_ui_register(JSContext *ctx);
bool app_js_net_register(JSContext *ctx);
bool app_js_store_register(JSContext *ctx);

/* 界面这边要在显示任务里按帧应用:核心在起任务前调它建队列 / 容器 / 定时器
 * （根容器挂在天气页上,app_ui_js_host——整页 640×172） */
esp_err_t app_js_ui_start(void);

/* 脚本没跑起来时在内容区中间放一行提示（js 任务里调） */
void app_js_ui_notice(const char *text);

/* 取网页结束的收尾（JS 任务里调,由核心在处理 APP_JS_JOB_FETCH 时转过来） */
void app_js_net_fetch_done(int idx);

#ifdef __cplusplus
}
#endif
