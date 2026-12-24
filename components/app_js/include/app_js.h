/* app_js — JS 脚本运行时底座（2026-12-22 起;接口契约见 设计/JS运行时与脚本接口.md,选型见进度 §6.9 十九）
 *
 * 分工:C 负责取网页、落盘、把界面改动应用到屏幕;JS 负责其间的解析、规则和"显示什么"。
 * 线程:所有 JS 都跑在一个最低优先级、栈在 PSRAM 的任务里（只用别的任务让出来的 CPU 时间）;
 *      C 侧只经作业队列叫醒它;JS 不直接碰 LVGL / 文件系统 / 网络驱动。
 * 脚本:/store/js/main.js 优先,没有就用固件内嵌的 components/app_js/scripts/main.js。 */

#pragma once

#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 起运行时（建作业队列、界面应用定时器、JS 任务并加载脚本）。
 * 脚本缺失或出错只打日志、不影响开机;须在 app_storage / app_event / app_net / 界面起来之后调。 */
esp_err_t app_js_init(void);

/* 当前脚本的来源与大小:src = "embedded"（固件内嵌）/ "littlefs"（板上 /store/js/main.js）/ "none"（还没加载）,
 * len = 字节数。js 任务加载脚本时记下,别的任务随时可读（2026-12-24,给板上网页服务"设备管理页"的状态接口用）。 */
void app_js_script_info(const char **src, size_t *len);

/* 板上脚本的位置与大小上限——加载时用的就是这一组常量。设备管理页上传 / 退回脚本（app_web）也按它写:
 * 上传的文件超过 APP_JS_SCRIPT_MAX_BYTES 时加载那头会弃用、改跑固件内嵌的,所以上传接口先按这个上限拦。
 * 生效时机:脚本只在开机加载一次,传完 / 退回后要重启板子才换（2026-12-24 第一版;不重启的重载待补）。 */
#define APP_JS_SCRIPT_DIR         "/store/js"
#define APP_JS_SCRIPT_PATH        "/store/js/main.js"
#define APP_JS_SCRIPT_MAX_BYTES   (32 * 1024)

#ifdef __cplusplus
}
#endif
