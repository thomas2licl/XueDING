#ifndef APP_ALARM_H
#define APP_ALARM_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "app_clock.h"      /* bsp_rtc_datetime_t（app_alarm_next 入参） */

#ifdef __cplusplus
extern "C" {
#endif

/* app_alarm — 闹钟引擎（S2.3 实体化）
 * 1s 周期比对 app_clock 缓存时间,命中 → LL_EV_ALARM_FIRED（载荷 int32 闹钟 id）
 * → 进入响铃状态（屏幕横幅 + 音频响铃——app_audio 订阅事件播,S3 2026-12-10 接入）。
 * 增删改/单次触发自删 → LL_EV_ALARM_CHANGED（无载荷,UI 重读列表,2026-12-02）。
 * 闹钟存 NVS（经 storage_task 统一读写,app 层不直接调用 nvs_*）,断电/重启不丢。 */

#define APP_ALARM_MAX      8       /* 最多闹钟条数 */
#define APP_ALARM_RING_S   30      /* 无操作自动停铃秒数（UI 横幅"停止"已接入;贪睡未做） */

typedef enum {
    LL_ALARM_ONCE = 0,      /* 单次:触发后自动删除 */
    LL_ALARM_DAILY = 1,     /* 每日 */
    LL_ALARM_WORKWEEK = 2,  /* 周一~周五（2026-11-19 U4 需求细化） */
    LL_ALARM_MON_SAT = 3,   /* 周一~周六 */
    /* 预留:任意星期组合（weekdays_mask 位掩码,需求明确后扩展） */
} ll_alarm_repeat_t;

typedef struct {
    bool enabled;
    uint8_t hour;          /* 0~23 */
    uint8_t minute;        /* 0~59 */
    uint8_t repeat_mode;   /* ll_alarm_repeat_t */
} ll_alarm_t;

esp_err_t app_alarm_init(void);
void app_alarm_tick(void);        /* 1s tick（slow_tick 调度） */

/* 增删改查（id = 数组下标;-1 无空闲;改 enabled 也走 update 落 NVS） */
int      app_alarm_add(const ll_alarm_t *alarm);
esp_err_t app_alarm_remove(int id);
esp_err_t app_alarm_update(int id, const ll_alarm_t *alarm);
int      app_alarm_get_all(ll_alarm_t *out, int max);
/* 有效闹钟+槽位 id 一起取出（UI 列表用:get_all 压缩空槽,序号≠槽位,
 * update/remove 需要真实槽位 id,否则空洞时改错条目） */
int      app_alarm_get_with_ids(ll_alarm_t *out, int *ids, int max);
/* 整份覆盖（2026-12-24,板上网页服务"设备管理页"用）:清掉现有列表,按给定顺序放进前 n 个槽位,
 * 一次落盘、一次 LL_EV_ALARM_CHANGED。n 可为 0（全删）;参数不合法（n > APP_ALARM_MAX、
 * 时 / 分 / 重复档越界）返回 -1 且不动现有列表;成功返回 n。
 * 列表并发:以上接口内部都有一把列表锁,LVGL 任务 / httpd 任务 / slow_tick 可以同时调 */
int      app_alarm_replace_all(const ll_alarm_t *list, int n);
/* 下一条会响的闹钟（按 repeat_mode 的周几规则算,今天起 7 天内;返回槽位 id,-1 无）。
 * 主页时钟卡 🔔 行用（2026-12-07）;此前时钟卡自己只比时刻不看周几,周末会显示工作日闹钟 */
int      app_alarm_next(const bsp_rtc_datetime_t *now, uint8_t *out_hour, uint8_t *out_minute);

/* 响铃状态（UI 查询;触发后 APP_ALARM_RING_S 秒无操作自动停）。
 * 停铃（手动或超时）时广播 LL_EV_ALARM_STOPPED——app_audio 据此停提示音（2026-12-10 S3） */
bool app_alarm_is_ringing(void);
esp_err_t app_alarm_stop(void);       /* 停铃（UI 按钮/语音入口） */

#ifdef __cplusplus
}
#endif

#endif /* APP_ALARM_H */
