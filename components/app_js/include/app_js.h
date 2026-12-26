/* app_js — JS 脚本运行时底座（2026-12-22 起;接口契约见 设计/JS运行时与脚本接口.md,选型见进度 §6.9 十九）
 *
 * 分工:C 负责取网页、落盘、把界面改动应用到屏幕;JS 负责其间的解析、规则和"显示什么"。
 * 线程:每个脚本实例（app_js_inst_t,一个脚本一个实例——2026-12-25 起运行时是多实例的:开机固定起天气 4 个
 *      wx0~wx3,开关开着的自定义槽位再各起一个,最多 8 个）
 *      跑在一个最低优先级、栈在 PSRAM 的任务里（只用别的任务让出来的 CPU 时间）;
 *      C 侧只经该实例的作业队列叫醒它;JS 不直接碰 LVGL / 文件系统 / 网络驱动。
 * 脚本:天气 4 个实例只跑固件内嵌的 components/app_js/scripts/weather.js（板上的文件压不住它）;
 *      自定义槽位跑板上的 /store/js/custom<X>.js（2026-12-25 起取消 /store/js/main.js 那条路）。 */

#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 起运行时（建实例:作业队列 / 回调表、界面应用定时器、JS 任务,然后加载脚本）。
 * 脚本缺失或出错只打日志、不影响开机;须在 app_storage / app_event / app_net / 界面起来之后调。 */
esp_err_t app_js_init(void);

/* （原 app_js_script_info（）——整份脚本的来源 / 大小,给状态接口的 script 字段用;2026-12-25 按槽位上传后
 * 连那个字段一起取消,状态里换成 custom[]（见下面 app_js_custom_*）） */

/* 脚本目录与单个脚本的大小上限——加载时用的就是这一组常量,上传接口（app_web）也按它拦。
 * （2026-12-25 之前还有一条"板上 /store/js/main.js 压过内嵌 weather.js"的上传路,按槽位上传后去掉了） */
#define APP_JS_SCRIPT_DIR         "/store/js"
#define APP_JS_SCRIPT_MAX_BYTES   (32 * 1024)

/* ---- 自定义界面槽位（2026-12-25,设计/自定义界面与脚本槽位设计.md §4.1 / §4.4）----
 * 4 个槽位,每个 = 板上一个脚本 /store/js/custom<X>.js（≤ APP_JS_SCRIPT_MAX_BYTES）+ 一个"显示运行"开关
 * （NVS ll/custom 的 1 个字节,第 X 位 = 槽位 X 开着;归设置类存储,异步写）。
 * 开关开着、脚本在 → 一个脚本实例（名字 c<X>,ui.slot = X,画在页面 UI_PAGE_ID_CUSTOM + X 上）,开机按这个起;
 * 开关开着但脚本不在 = 空槽位,什么都不起（设备管理页上这种槽位的开关置灰）。
 * 页面进不进导航由 app_ui 排（app_ui_set_custom_pages）。 */
#define APP_JS_CUSTOM_SLOTS       4
#define APP_JS_CUSTOM_NS          "ll"
#define APP_JS_CUSTOM_KEY         "custom"
/* 槽位 X 的脚本路径,放进 out（cap ≥ 32）;X 不合法返回错误 */
esp_err_t app_js_custom_path(char *out, size_t cap, int slot);
/* 自定义槽位的开关位图（第 X 位 = 槽位 X 开着）:开机从 NVS 读的,运行中改了跟着变 */
uint8_t app_js_custom_mask(void);
/* 在跑的自定义槽位位图（第 X 位 = 槽位 X 有页面）,app_ui 按它排页面 */
uint8_t app_js_custom_pages(void);
bool app_js_custom_running(int slot);
/* 这个槽位的实例最近一次出错的首行（脚本正常跑起来时为空）,拷进 out;没有出错 / 没在跑返回 false。
 * 给设备管理页的状态接口用:脚本写错了不用翻串口。首行是 js 任务写的,这里从别的任务读,顶多读到半句 */
bool app_js_custom_error(int slot, char *out, size_t cap);
/* 运行中起 / 停一个槽位（2026-12-25,当场生效,页面和页点跟着进出导航）:
 *   start:板上脚本在才起（没有返回 NOT_FOUND）;已经在跑直接成功
 *   stop:让它的任务按顺序收干净（最多等 25 秒——在途的取网页最多等 20 秒）,再回收任务栈、释放实例;
 *        没在跑直接成功
 *   restart:换了脚本之后用 = stop + start
 * 调用方（设备管理页的接口）先把文件 / 开关弄好再调。 */
esp_err_t app_js_custom_start(int slot);
esp_err_t app_js_custom_stop(int slot);
esp_err_t app_js_custom_restart(int slot);
/* 拨一个槽位的"显示运行"开关:改内存里的位图 + 异步写 NVS ll/custom。只管开关,起 / 停实例由调用方调上面的 */
esp_err_t app_js_custom_set_switch(int slot, bool on);
/* 删掉一个槽位的脚本文件（本来就没有也算成功）;在跑的实例由调用方先 app_js_custom_stop */
esp_err_t app_js_custom_delete(int slot);

/* ---- 脚本的键值存储（2026-12-25 起搬 LittleFS 文件;设计/自定义界面与脚本槽位设计.md §4.3）----
 * 每个脚本实例一个目录 /store/js/<实例名>（wx0~wx3 天气、c0~c3 自定义）,键 = 文件名、值 = 文件内容
 * （≤ APP_JS_STORE_VAL_MAX 字节）;各实例互相看不见。locs（地点库）是共享的只读键,仍在 NVS js/locs。 */
#define APP_JS_STORE_ROOT         "/store/js"
#define APP_JS_STORE_KEY_MAX      15
#define APP_JS_STORE_VAL_MAX      4000
#define APP_JS_STORE_NS           "js"      /* locs 所在的 NVS 命名空间（设备管理页写的就是它） */
/* 某个实例的某个键对应的文件路径:别的模块要直接读脚本存的东西时用（设备管理页的状态接口读天气缓存 wx0/wx）。
 * 实例名 / 键不合法或放不下返回错误 */
esp_err_t app_js_store_path(char *out, size_t cap, const char *inst_name, const char *key);

#ifdef __cplusplus
}
#endif
