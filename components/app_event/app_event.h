#ifndef APP_EVENT_H
#define APP_EVENT_H

#include <stddef.h>
#include "esp_err.h"
#include "esp_event.h"

#ifdef __cplusplus
extern "C" {
#endif

/* LocalLife 事件总线（架构 §4）
 * 所有功能服务之间通过本事件解耦，禁止直接互调。
 * 载荷结构体由各事件的发布者定义在各自头文件中，此处只管路由。 */

typedef enum {
    /* 时间/网络 */
    LL_EV_TIME_SYNCED,        /* SNTP 对时完成 */
    LL_EV_NET_STATE,          /* 网络状态变化（载荷 uint8_t = app_net_state_t,U8 起六态;原 bool） */
    LL_EV_WIFI_SCAN_DONE,     /* WiFi 扫描完成（载荷 uint16_t AP 数量,读结果用 app_net_scan_*） */

    /* 闹钟/提醒/倒计时 */
    LL_EV_ALARM_FIRED,        /* 闹钟触发（载荷: 闹钟 id） */
    LL_EV_ALARM_SNOOZE,       /* 贪睡 */
    LL_EV_ALARM_CHANGED,      /* 闹钟列表变更（增删改/单次触发自删;无载荷,订阅者重读列表） */
    LL_EV_ALARM_STOPPED,      /* 闹钟停铃（无载荷;手动停/30s 超时自停都发,与 ALARM_FIRED 成对;2026-12-10 S3:app_audio 据此停提示音） */
    LL_EV_REMINDER_FIRED,     /* 提醒触发 */
    LL_EV_TIMER_FIRED,        /* 沙漏倒计时结束 */
    LL_EV_TIMER_STATE,        /* 倒计时状态变化（运行/取消） */

    /* 语音/音频 */
    LL_EV_VOICE_CMD,          /* 语音命令（载荷: 命令 id + 参数） */
    LL_EV_PLAY_REQUEST,       /* 播放请求（源类型 + 资源 id） */
    LL_EV_PLAY_STATE,         /* 播放状态变化 */

    /* 天气/场景 */
    LL_EV_WEATHER_UPDATED,    /* 天气数据更新 */
    LL_EV_SCENE_ENTER,        /* 进入场景 */
    LL_EV_SCENE_EXIT,         /* 退出场景 */

    /* 电源/显示/姿态 */
    LL_EV_BRIGHTNESS,         /* 亮度变化请求 */
    LL_EV_NIGHT_MODE,         /* 夜间模式进入/退出（载荷 bool in_night;app_power 发,UI/场景订阅） */
    LL_EV_BATTERY_STATE,      /* 电量/充电/供电来源变化 */
    LL_EV_SCREEN_STATE,       /* 亮屏/息屏 */
    LL_EV_NIGHTLIGHT_STATE,   /* 小夜灯开/关 */
    LL_EV_ORIENTATION,        /* 左横/右横方向变化 */
    LL_EV_GESTURE_STANDUP,    /* 竖放手势（仅沙漏页待机时发布） */
    LL_EV_GESTURE_SHAKE,      /* 晃动手势（事件保留,当前无发布者——原定的夜灯独立页已取消,手势识别为后续阶段） */
    LL_EV_SWIPE,              /* 一级页上的上下滑手势（app_ui 导航层发,2026-12-24;订阅者 = app_js → 脚本的 swipe 事件）。
                               * 载荷 4 字节 = { 方向 uint8（1 上滑 / 2 下滑）, 前台页的页面 id uint8（UI_PAGE_ID_*,
                               * 2026-12-25 起;app_js 只投给画在这一页上的实例）, 按下起点 x int16 }。
                               * 只有注册了竖向手势的页面（天气页）在前台时才发;左右滑是翻页,不发 */

    /* 存储 */
    LL_EV_STORE_CHANGED,      /* 脚本键值存储（NVS 命名空间 js）里一个键被别的模块改了:载荷 = 键名的 C 字符串,
                               * 长度要带上结尾的 0（strlen(key) + 1;订阅方按字符串读,漏了 0 会读进后面的垃圾字节——
                               * 2026-12-24 踩过）。到脚本回调里最多剩 11 个字符。2026-12-24 板上网页服务写完地点库
                               * js/locs 后发,订阅者（app_js → 脚本的 storeChanged）收到时这次写已经排在自己那次读前面 */

    LL_EV_MAX
} ll_event_id_t;

/* 初始化事件总线（内部创建/获取事件循环） */
esp_err_t app_event_init(void);

/* 发布事件（esp_event_post 异步投递到默认循环任务 sys_evt,回调不在调用者上下文;
 * timeout 仅用于队列满时,0=一直等） */
esp_err_t app_event_post(ll_event_id_t id, const void *data, size_t len, uint32_t timeout_ms);

/* 订阅事件 */
esp_err_t app_event_subscribe(ll_event_id_t id, esp_event_handler_t handler, void *ctx);

/* 取消订阅 */
esp_err_t app_event_unsubscribe(ll_event_id_t id, esp_event_handler_t handler);

/* 按实例订阅 / 取消（2026-12-25,给 app_js 的多实例用）:同一个处理函数可以被多个订阅者各登记一次,靠 ctx 区分;
 * 登记成功时 *inst 拿到句柄,取消时带上它。
 * 上面两个走的是 esp_event 的 legacy 接口——同一事件、同一个处理函数再登记一次会把上一个的 ctx 覆盖掉、
 * 还返回成功（PROJECT_MEMORY #137）,所以"一个处理函数、多份上下文"的订阅只能用这一对。 */
esp_err_t app_event_subscribe_inst(ll_event_id_t id, esp_event_handler_t handler, void *ctx,
                                   esp_event_handler_instance_t *inst);
esp_err_t app_event_unsubscribe_inst(ll_event_id_t id, esp_event_handler_instance_t inst);

/* 取事件 id 的可读名（日志用） */
const char *app_event_name(ll_event_id_t id);

#ifdef __cplusplus
}
#endif

#endif /* APP_EVENT_H */
