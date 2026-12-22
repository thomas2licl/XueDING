/* app_js — JS 底座（验证期,2026-12-22 起;进度 §6.9 十九）
 *
 * 现状:只含验证探针 app_js_spike_start()。引擎已定 QuickJS-NG（espressif/quickjs-ng,
 * 2026-12-22 两个候选三步验证后用户拍板）;探针定稿后删除,本组件改成正式的脚本运行时。 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* 验证探针开关:1 = 开机跑探针;0 = 不编入 */
#define APP_JS_SPIKE       1

#if APP_JS_SPIKE
/* 起验证探针任务（PSRAM 栈、最低优先级,开机约 15s 后开始测量）。日志标签 "js_spike"。 */
void app_js_spike_start(void);
#endif

#ifdef __cplusplus
}
#endif
