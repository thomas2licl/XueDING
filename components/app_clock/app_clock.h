#ifndef APP_CLOCK_H
#define APP_CLOCK_H

#include "esp_err.h"
#include "bsp_rtc.h"

#ifdef __cplusplus
extern "C" {
#endif

/* app_clock — 时间服务（S2.2 实体化）
 * 1s 周期读 PCF85063 → 内存缓存供 UI/其他服务取用（走时由 main 的 slow_tick 每秒调
 * app_clock_tick 驱动,无独立走时任务）。
 * 校时源：①SNTP（2026-11-21 上线）——订阅 LL_EV_TIME_SYNCED 写 RTC,正式校时源;
 * ②开机 RTC 无效时以【编译时刻】自动校时（__DATE__/__TIME__）——无网络时的降级兜底,
 * 保留不退役（RTC 断电且 WiFi 不在时仍有近似时间,比 --:-- 好）;
 * ③运行时外部校时调 app_clock_sync_time()（SNTP/UI 设时统一入口）。 */

/* 初始化：RTC 驱动 +（必要时）编译时刻校时 + 订阅 SNTP 对时事件 + 先读一次 RTC 填缓存。
 * RTC 硬件失败不阻塞整机（时间功能降级） */
esp_err_t app_clock_init(void);
void app_clock_tick(void);       /* 1s tick（slow_tick 调度,2026-11-21 任务合并） */

/* 取当前时间缓存（1s 刷新;直接读单写多读缓存,S2.4 UI 使用） */
const bsp_rtc_datetime_t *app_clock_get_time(void);

/* 运行时校时（SNTP/UI 设时的统一入口）：写 RTC 并刷新缓存 */
esp_err_t app_clock_sync_time(const bsp_rtc_datetime_t *dt);

#ifdef __cplusplus
}
#endif

#endif /* APP_CLOCK_H */
