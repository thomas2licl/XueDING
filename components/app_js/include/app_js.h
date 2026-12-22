/* app_js — JS 脚本运行时底座（2026-12-22 起;接口契约见 设计/JS运行时与脚本接口.md,选型见进度 §6.9 十九）
 *
 * 分工:C 负责取网页、落盘、把界面改动应用到屏幕;JS 负责其间的解析、规则和"显示什么"。
 * 线程:所有 JS 都跑在一个最低优先级、栈在 PSRAM 的任务里（只用别的任务让出来的 CPU 时间）;
 *      C 侧只经作业队列叫醒它;JS 不直接碰 LVGL / 文件系统 / 网络驱动。
 * 脚本:/store/js/main.js 优先,没有就用固件内嵌的 components/app_js/scripts/main.js。 */

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 起运行时（建作业队列、界面应用定时器、JS 任务并加载脚本）。
 * 脚本缺失或出错只打日志、不影响开机;须在 app_storage / app_event / app_net / 界面起来之后调。 */
esp_err_t app_js_init(void);

#ifdef __cplusplus
}
#endif
