#ifndef APP_POWER_H
#define APP_POWER_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* app_power — 电源管理服务（S1.6 实体化：电量采集与事件;U12a.2 起含亮度/夜间模式）
 * 每秒采集 VBAT/USB 在线态 → 百分比查表 → LL_EV_BATTERY_STATE 上总线 +
 * 串口日志（原设计的 5s 分频从未生效,2026-12-11 按实际行为定稿为 1s,见 .c 文件头）。KEY1 长按 2s 软件关机;KEY1 短按（<800ms）立即进入夜间模式（2026-12-08 用户定,见下）。
 * 夜间模式（U12a.2,需求 §7 V1.1;V1.4 落地夜间页）两种进入方式:
 *  - 自动:开关启用且处于时段内、无操作 30s → 进入（应用夜间亮度;空闲计时从开机起算,开机也先正常页面）;
 *    触摸（app_power_notify_activity）或时段外或关开关 → 退出;再次无操作 30s 重新进入。
 *  - 手动:电源键短按 → 立即进入,不看开关与时段;只有触摸能退（短按不退、时段/开关都不踢）;
 *    触摸退出后重新计 30s（时段内且开关启用则照常自动进入;2026-12-14 去掉原本次时段静音规则）。
 *  短按与长按分界:按住满 2s 关机（不等松手）,800ms~2s 之间松手不动作;开机 3s 后才监听按键。
 * 进入/退出发 LL_EV_NIGHT_MODE（bool）:app_ui 订阅挂/收夜间覆盖层（U12,2026-12-07）;场景联动待 S6。
 * 显示配置存 NVS `ll/display`（经 app_storage,异步写、值没变不写）。IMU 震动退出待 app_motion 扩展。
 * 小夜灯（U6,2026-12-03 用户定）:BOOT 键长按 2s 开/关（key_task 内检测）,任意页面生效;
 * 灯亮=背光 PWM 极限（bsp_lcd_set_brightness_max,duty 0,非 100% 档）,夜间模式冻结,关灯恢复原档;开/关广播 LL_EV_NIGHTLIGHT_STATE（bool）,
 * UI 订阅挂/收整屏白层;重启不恢复;低电强制关机前先关灯。 */

/* LL_EV_BATTERY_STATE 事件载荷 */
typedef struct {
    uint16_t vbat_mv;    /* 电池电压 mV */
    uint8_t percent;     /* 电量百分比 0-100（查表估算） */
    bool charging;       /* USB 在线（电池电压沿检测判定;原 STAT 飞线方案已弃用） */
} ll_battery_state_t;

/* 显示/夜间配置（NVS blob 本体;新增字段须放末尾,len 不符即回落默认） */
typedef struct {
    uint8_t normal_pct;      /* 正常亮度 10~100 */
    uint8_t night_pct;       /* 夜间亮度 10~100 */
    bool    night_en;        /* 夜间模式开关 */
    uint8_t night_start_h;   /* 起始小时 0~23 */
    uint8_t night_end_h;     /* 结束小时 0~23（与起始相同=全天） */
} ll_display_cfg_t;

esp_err_t app_power_init(void);
void app_power_tick(void);       /* 1s tick（slow_tick 调度:夜间判断与电压采集都是每秒） */

/* ---- 显示/夜间（U12a.2;调用方:设置页显示面板、导航层 touch_cb 的活动上报、UI 查询夜间态）---- */
const ll_display_cfg_t *app_power_display_cfg(void);
bool app_power_is_night(void);

/* 任何用户触摸 → 夜间模式（不论自动/手动）立即退出 + 重计 30s（nav 层 touch_cb 调,LVGL 上下文免锁）。
 * 小夜灯亮着时不退（夜间冻结）,只刷新活动时间 */
void app_power_notify_activity(void);

/* 松手:写入配置并落 NVS——异步写、界面任务不等待;与上次已提交落盘的值相同就不写（只点没拖不产生 flash 写）;
 * 预览值再保持 2s,之后按当前模式恢复到对应档的亮度
 * （两根滑条拖动都实时预览,不管当前是否处于该档——2026-12-03 用户定） */
void app_power_set_brightness(uint8_t pct, bool night_slot);
/* 拖动预览:只改背光不落盘,2s 内 tick 不覆盖 */
void app_power_preview_brightness(uint8_t pct);
void app_power_set_night_enabled(bool en);
void app_power_set_night_window(uint8_t start_h, uint8_t end_h);

/* 小夜灯状态查询 / 切换（切换由 key_task 的 BOOT 长按触发;UI 只读状态+订阅事件） */
bool app_power_is_nightlight(void);
void app_power_nightlight_toggle(void);

#ifdef __cplusplus
}
#endif

#endif /* APP_POWER_H */
