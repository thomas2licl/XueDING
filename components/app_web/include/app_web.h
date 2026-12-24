/* app_web — 板上网页服务"设备管理页"（2026-12-24 起;设计见 设计/设备管理页设计.md）
 *
 * 分工:板上"看和快调",网页"管和输入"——同一个服务提供页面和 /api/ 下的各接口,两个入口共用同一套存储和设置接口。
 * 入口:板上不做;服务开机即起、常开（不跟网络状态启停）,连上网后用主页 WiFi 卡上的 IP 访问。
 * 鉴权:页面本身不设防（只是空壳）,所有 /api/ 开头的接口必须带管理密码（请求头）。
 * 线程:处理函数全跑在 httpd 任务里（优先级 1,栈在 PSRAM）——不直接调 flash 驱动 / NVS / 文件系统（读写一律经 app_storage）,
 *      碰 LVGL 的只有设置面板刷新（持 LVGL 锁调 ui_settings_external_change）;一个任务串行服务所有连接——
 *      一般不做长活,例外是脚本上传（逐块同步写文件）和带 5 秒上限的同步读。 */

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 起服务并登记路由（开机调一次;起不来只打日志,不影响其它功能）。
 * 常开不停:监听在任意地址,没联网时不会有连接进来。 */
esp_err_t app_web_init(void);

#ifdef __cplusplus
}
#endif
