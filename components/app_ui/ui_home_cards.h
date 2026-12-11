#ifndef UI_HOME_CARDS_H
#define UI_HOME_CARDS_H

#include "lvgl.h"
#include "app_power.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 主页三槽卡片系统（U3b,2026-11-21 架构先行——卡片视觉待用户设计后填充,
 * 框架接口稳定:卡片=插件,只实现 create/refresh,样式随意换框架不动）
 *
 * 槽: 屏幕三等分(206px),每槽独立上下滑**循环**切换卡片,滑动切换 160ms;
 *     三槽默认显示 时钟/WiFi/倒计时（U8 起 WiFi 卡替换天气占位,天气仍可滑出）,
 *     同一卡片列表,索引独立=自由组合。
 * 手势: nav 层上下方向转发(app_ui_nav_set_vertical_cb),按起点 x 判槽;
 *       左右滑切页不受影响。主页 on_show 注册/on_hide 注销。
 * 数据: 卡片自带 refresh(1s 轮询当前显示卡);电池经 set_battery 推送快照;
 *       闹钟列表变更经 set_alarm_dirty 置脏（LL_EV_ALARM_CHANGED 回调）,refresh 据此重算。 */

typedef struct {
    const char *name;                              /* 卡名（日志/调试） */
    lv_obj_t *(*create)(lv_obj_t *parent);         /* 构建卡片内容（往槽容器填控件） */
    void (*refresh)(void);                         /* 刷新数据（1s 轮询当前显示的卡） */
    void (*destroy)(lv_obj_t *card);               /* 卡片层销毁前收尾,可 NULL（清零本卡持有的控件句柄,防悬空） */
} home_card_t;

/* 在主页 screen 上构建三槽+初始卡片（须持 LVGL 锁） */
void home_cards_build(lv_obj_t *screen);

/* 竖向手势入口（注册给 nav）：dir=TOP/BOTTOM,start_x=按下起点 → 判槽切换 */
void home_cards_on_gesture(lv_dir_t dir, int32_t start_x);

/* 1s 数据刷新（主页 timer 调;只刷新各槽当前显示的卡） */
void home_cards_tick(void);

/* 电池快照推送（app_ui 的 on_battery 事件回调转发;更新时钟卡状态行） */
void home_cards_set_battery(const ll_battery_state_t *st);

/* 闹钟列表变更钩子（app_ui 订阅 LL_EV_ALARM_CHANGED 后在事件回调里调用,sys_evt 上下文）:
 * 只置脏标志、不持锁不碰 LVGL——时钟卡下一次 1s refresh 据此复位分钟门控,立即重算下一条闹钟 */
void home_cards_set_alarm_dirty(void);

/* 网络状态钩子（U8 WiFi 已接入:app_ui 在 NET_STATE 回调/初值同步时调用;须持 LVGL 锁;蓝牙未接入,bt_ok 暂恒 false）
 * wifi_ok 口径 = app_net_is_connected()（NET_CONNECTED:拿到 IP 且对上时,互联网可用）,
 * 其余五态都算 false——时钟卡图标保持二值,六态明细看 WiFi 卡/设置网络面板。
 * wifi_ok=false: WiFi 图标右下橙色小叹号;bt_ok=false: 蓝牙图标整体隐藏 */
void home_cards_set_net(bool wifi_ok, bool bt_ok);

#ifdef __cplusplus
}
#endif

#endif /* UI_HOME_CARDS_H */
