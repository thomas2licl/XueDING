#ifndef UI_HOME_CARDS_H
#define UI_HOME_CARDS_H

#include "lvgl.h"
#include "app_power.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 主页三槽卡片系统（U3b,2026-11-21 架构先行——卡片视觉随各任务填充,现只剩提醒卡是占位,
 * 框架接口稳定:卡片=插件（create / refresh / destroy + ctx）,样式随意换框架不动）
 *
 * 槽: 屏幕三等分(206px),每槽独立上下滑**循环**切换卡片,滑动切换 160ms;
 *     三槽默认显示 时钟/WiFi/天气#0（2026-12-26 晚用户定;此前槽2 是倒计时,倒计时 / 提醒 / 其余天气卡滑出）,
 *     同一卡片列表,索引独立=自由组合。
 * 手势: nav 层上下方向转发(app_ui_nav_set_vertical_cb),按起点 x 判槽;
 *       左右滑切页不受影响。主页 on_show 注册/on_hide 注销。
 * 数据: 卡片自带 refresh(1s 轮询当前显示卡);电池经 set_battery 推送快照;
 *       闹钟列表变更经 set_alarm_dirty 置脏（LL_EV_ALARM_CHANGED 回调）,refresh 据此重算。
 *
 * 2026-12-26（U17）:天气卡从占位变成真卡,而且**一个显示的地点一张**（最多 4 张,张数 = 天气页数）。
 *   同一种卡多张 → create / refresh / destroy 多带一个 ctx（那张卡自己的状态）;固定卡 ctx = NULL。
 *   数据不自己取:天气页的脚本 weather.js 每次拿到数据调 ui.homeCard,运行时转给 home_cards_set_wx。
 *   设计与实况见 设计/主页天气卡设计.md。 */

typedef struct {
    const char *name;                              /* 卡名（日志/调试） */
    void *ctx;                                     /* 这张卡自己的状态:同一种卡有多张时靠它区分（天气卡）;固定卡 NULL */
    lv_obj_t *(*create)(lv_obj_t *parent, void *ctx);   /* 构建卡片内容（往槽容器填控件） */
    void (*refresh)(void *ctx);                    /* 刷新数据（1s 轮询当前显示的卡） */
    void (*destroy)(lv_obj_t *card, void *ctx);    /* 卡片层销毁前收尾,可 NULL（清零本卡持有的控件句柄,防悬空） */
} home_card_t;

/* ---- 天气卡的摘要（2026-12-26）:天气脚本经 ui.homeCard 交来,一项文字一格 ---- */
#define UI_WX_CARDS_MAX   4      /* 最多 4 张 = 天气页最多 4 屏 */
#define UI_WX_TEXT_MAX    32     /* 每项文字的字节数上限（含结尾 0）;超出的按字截掉 */
typedef struct {
    char name[UI_WX_TEXT_MAX];      /* 地名 */
    char temp[8];                   /* 当前温度的数字串（"23" / "-12"）;空 = 还没有数据 */
    char icon[8];                   /* 图标字形（图标字库里那个字的 UTF-8 串,3 字节）;空 = 不显示 */
    uint32_t icon_color;            /* 图标颜色 0xRRGGBB */
    char text[UI_WX_TEXT_MAX];      /* 天气现象 */
    char rain[UI_WX_TEXT_MAX];      /* 降水量一行,如"降水 0.0mm" */
    char hum[UI_WX_TEXT_MAX];       /* 湿度一行,如"湿度 45%" */
    char uv[UI_WX_TEXT_MAX];        /* 紫外线一行,如"紫外线 弱"（2026-12-26 第二版加） */
    char status[UI_WX_TEXT_MAX];    /* 还没有数据时的状态文字,如"获取中…"（这时只画地名、"--" 和这一句） */
} home_wx_t;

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

/* 天气卡几张（2026-12-26）:显示的地点数,1~4,和天气页数一致——app_ui 排页面顺序时调。
 * 变了:多出来的卡进滑动顺序,少掉的卡从槽里撤下来（那个槽回到初始卡）,摘掉的卡的数据清掉。
 * 须持 LVGL 锁 */
void home_cards_set_wx_count(int n);

/* 天气脚本交来第 slot 张卡的摘要（slot = 那个天气实例的 ui.slot,0~3）。任意任务可调（js 任务里调）:
 * 只存进表里,卡片由主页 1 秒一次的刷新照它画 */
void home_cards_set_wx(int slot, const home_wx_t *card);

#ifdef __cplusplus
}
#endif

#endif /* UI_HOME_CARDS_H */
