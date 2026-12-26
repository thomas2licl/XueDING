/* app_ui — UI 总装：主页 v2（三槽卡片）+ 脚本页（天气 ×N / 自定义 ×M,整页交给 JS 脚本）+ 其余一级页
 *          + 页面顺序（页数可变）+ 夜间模式整屏层 + 全局叠加层 + 事件订阅
 *
 * 夜间模式（U12,2026-12-07 用户定稿）= 一个盖在当前界面上的深色页,不是给每页换配色:
 *   不管底下停在哪一页,进入夜间（app_power:时段内 30s 无触摸自动进入,开机起算;或电源键短按手动
 *   进入——U12b,2026-12-08,规则都在 app_power）就整屏盖住、亮度同时切
 *   夜间档;触摸任意位置 → 这一下被层吃掉（不误操作底下页面）、层拿开、底下原来那页原样露出、
 *   亮度同时回正常档。日间主题 = 现有各页,不动。夜间页 = 只有一个居中的 160px 时间（版式经用户
 *   多轮真机定稿,见 night_layer_create）;电量显示当晚试了三版后用户定"不协调"停用,代码保留在
 *   NT_BATT_BARS 开关后（见下）;
 *   原主页 v1（S2.4）的层与 1s timer 骨架沿用,其日期/星期/闹钟行已按用户意见去掉。层挂 top layer,建在
 *   小夜灯白层与响铃横幅之前 → 灯亮/响铃时仍在其上。
 *   顶：响铃横幅（闹钟触发时弹出,STOP 停铃;30s 无操作自灭）——2026-12-03 起挂 top layer,全页面可见可停。 */

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "lvgl.h"
#include "cJSON.h"

#include "bsp_lcd.h"
#include "app_event.h"
#include "app_net.h"
#include "app_power.h"
#include "app_clock.h"
#include "app_alarm.h"
#include "app_storage.h"
#include "app_ui.h"
#include "app_ui_nav.h"
#include "ui_home_cards.h"
#include "ui_page_hourglass.h"
#include "ui_page_settings.h"
#include "ui_style.h"

/* ============ 开机图（2026-11-19 素材已接入）============
 * 素材 2048×768 PNG → 640×172 RGB565 小端（转换脚本处理,见 boot_logo.c 注释）,
 * 开机显示 3s 后自动进入主界面;BOOT_LOGO_ENABLE 置 0 可跳过（调试/产测） */
extern const lv_image_dsc_t boot_logo_dsc;
#define BOOT_LOGO_ENABLE    1
#define BOOT_LOGO_IMG       (&boot_logo_dsc)
#define BOOT_LOGO_SHOW_MS   3000

/* ---- 中文字体（U2,fonts/ 目录,lv_font_conv 生成,再生成方法见 tools/fonts/）----
 * noto_sans_sc_16/24：GB2312 全集 6763 字（一级 3755 + 二级 3008,2026-12-26 扩;之前只有一级）+UI 符号
 *   （GB2312 以外的生僻字、繁体字没有;脚本 / 界面里写中文文案前先核字库,核法见 tools/fonts/README.md;
 *   语音识别结果里的生僻字同理会画成方框。24 号字库的位图超过 1MB,靠 sdkconfig 的 LV_FONT_FMT_TXT_LARGE）
 * noto_num_64：64px 数字等宽（adv_w 全 568,时间跳动不抖;仅 0-9 : % - +）
 * noto_num_160：夜间层时间用（U12,2026-12-07）——行高 122,数字墨迹 ~75×120,居中占 172 屏高的 70%;
 *   仅 0-9 : 空格;冒号(adv 44.5)与空格(adv 35.8)宽度不同,所以时/冒号/分拆三个定宽标签各自对齐,秒闪烁不抖。
 *   （先试过 192px,用户看真机"太大不协调"改 160;见 tools/fonts/README.md） */
LV_FONT_DECLARE(noto_sans_sc_16);
LV_FONT_DECLARE(noto_sans_sc_24);
LV_FONT_DECLARE(noto_num_64);
LV_FONT_DECLARE(noto_num_160);

static const char *TAG = "app_ui";

/* ---- 夜间层控件（2026-12-07 用户定:只显示一个居中时间,日期/星期/闹钟/电量都不要）---- */
static lv_obj_t *s_night_layer;    /* 夜间模式整屏层（top layer,默认隐藏;U12） */
static lv_obj_t *s_hh_label;       /* 时（定宽盒右对齐） */
static lv_obj_t *s_colon_label;    /* 冒号（定宽盒居中,每秒闪烁） */
static lv_obj_t *s_mm_label;       /* 分（定宽盒左对齐） */
static lv_obj_t *s_alarm_banner;   /* 响铃横幅（top layer,全页面可见;默认隐藏） */
static lv_obj_t *s_nightlight;     /* 小夜灯整屏白层（top layer,默认隐藏;U6 按键触发） */
static lv_timer_t *s_home_timer;   /* 夜间层 1s 刷新（显示时跑,隐藏时挂起） */

static uint8_t s_last_sec = 0xFF;
static uint8_t s_v1_last_min = 0xFF;   /* 分钟门控:时/分只在分钟跳变时重绘 */

/* ---- 夜间页电量柱开关（2026-12-07 晚用户定,默认关）----
 * 夜间页回到"只显示时间"。电量显示当晚试了三版:左下角小字（夜间 10% 亮度下看不见）→
 * 左右两列中心对称的电量柱 → 从下往上点亮的白色线性柱;用户看真机都觉得"不协调",最终定:
 * 夜间页不显示电量,要充电看白天主页时钟卡的电池状态。
 * **代码全部保留,由本开关包住（控件/快照/刷新函数/建柱/两处调用）——改成 1 重新编译烧录
 * 即恢复,不需要其他改动。**柱子的几何与刻度定稿值见下方 NT_BATT_* 注释;
 * 来龙去脉见 PROJECT_MEMORY #79、交互规范 7.5。 */
#define NT_BATT_BARS 0

#if NT_BATT_BARS
static lv_obj_t *s_batt_bars[2][8];/* 电量柱:[0]=左列 [1]=右列（镜像同步）,下标 0=最上 */
static ll_battery_state_t s_batt_snap; /* 最新电池快照:on_battery 每秒存一份（拿不到锁也存）,夜间层显示时才重绘 */
static bool s_batt_valid = false;
#endif

/* ---- 夜间层配色（U12,2026-12-07 用户定底色跟全局统一;文字沿用 v1）---- */
#define COL_BG      0x080A0E     /* = UI_COL_BG,与其他页一致 */
#define COL_FG      0xE8EAED     /* 时间数字色（电量柱启用时同色） */

/* ------------------------------------------------------------------ */
/* 主页 v2（U3,2026-11-21）:三槽卡片系统（ui_home_cards）
 *   三等分槽,每槽独立上下滑循环切换摘要卡片(滑动切换 160ms),左右滑切页不受影响
 *   卡片=插件(create/refresh)——固定 4 张:时钟2(时间/日期/闹钟+状态行:电池/WiFi/蓝牙)、
 *   WiFi(U8:热点名/六态/信号/IP)、倒计时 为定稿样式,提醒为占位;另有天气卡（2026-12-26,U17）:
 *   一个显示的地点一张、跟着天气页数增减,数据由 weather.js 经 ui.homeCard 交来（设计/主页天气卡设计.md）
 * 主页不因夜间模式换版式:夜间是整屏盖住的独立覆盖层（U12,2026-12-07 落地,见文件头与 night_layer_*） */

static lv_timer_t *v2_home_timer;

static void v2_timer_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    home_cards_tick();      /* 各槽当前卡数据刷新 */
}

static lv_obj_t *home_v2_create(void)
{
    lv_obj_t *screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x080A0E), 0);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    home_cards_build(screen);          /* 三槽+初始卡片 */

    v2_home_timer = lv_timer_create(v2_timer_cb, 1000, NULL);
    lv_timer_pause(v2_home_timer);
    return screen;
}

static void home_v2_on_hide(void)
{
    if (v2_home_timer) lv_timer_pause(v2_home_timer);
    app_ui_nav_set_vertical_cb(NULL);  /* 注销竖向手势 */
}

static void home_v2_on_show(void)
{
    if (v2_home_timer) lv_timer_resume(v2_home_timer);
    app_ui_nav_set_vertical_cb(home_cards_on_gesture);   /* 主页接管上下滑 */
}

/* ------------------------------------------------------------------ */
/* 开机图（须持 LVGL 锁调用）：立绘一帧 → 让锁延时 → 重新持锁返回 */
/* ------------------------------------------------------------------ */
static void show_boot_logo(void)
{
#if BOOT_LOGO_ENABLE
    lv_obj_t *im = lv_image_create(lv_screen_active());
    lv_image_set_src(im, BOOT_LOGO_IMG);
    lv_obj_center(im);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    lv_refr_now(NULL);                       /* 立即渲染一帧显示开机图 */

    bsp_lcd_unlock();
    vTaskDelay(pdMS_TO_TICKS(BOOT_LOGO_SHOW_MS));
    bsp_lcd_lock(-1);
    /* 结束后不删图：app_ui_nav_init 直接切到主页 screen,boot 屏整体退场无残影 */
#endif
}

/* ------------------------------------------------------------------ */
/* 夜间层 1s 刷新（lv_timer 回调跑在 LVGL 任务=锁内）                    */
/* ------------------------------------------------------------------ */
static void night_time_refresh(void)
{
    const bsp_rtc_datetime_t *now = app_clock_get_time();
    if (now == NULL) {
        lv_label_set_text(s_hh_label, "--");
        lv_label_set_text(s_colon_label, ":");
        lv_label_set_text(s_mm_label, "--");
        return;
    }

    if (now->second != s_last_sec) {          /* 每秒只动冒号 */
        s_last_sec = now->second;
        lv_label_set_text(s_colon_label, (now->second & 1) ? ":" : " ");

        /* 时/分只在分钟跳变时重绘（160px 数字每秒重绘太费;冒号是定宽盒,闪成空格时时/分不位移） */
        if (now->minute != s_v1_last_min) {
            s_v1_last_min = now->minute;
            lv_label_set_text_fmt(s_hh_label, "%02u", now->hour);
            lv_label_set_text_fmt(s_mm_label, "%02u", now->minute);
        }
    }
}

static void home_timer_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    night_time_refresh();
}

/* ------------------------------------------------------------------ */
/* 响铃横幅（2026-12-03 起挂 top layer,所有页面可见可停——原为主页 screen 子对象,
 * 滑到别的页既看不到也停不了,只能等 30s 自停;用户要求全页面显示。
 * 显示=LL_EV_ALARM_FIRED 事件持锁立即弹;隐藏=常驻 1s timer 轮询 is_ringing
 * （自停/停铃后收起）,timer 不随页面暂停。响铃提示音由 app_audio 订阅 ALARM_FIRED/ALARM_STOPPED
 * 起停（2026-12-10）,横幅只管显示;全屏响铃页（U13）是否升级待定 */
/* ------------------------------------------------------------------ */
static lv_timer_t *s_banner_timer;
static void alarm_stop_btn_cb(lv_event_t *e);      /* 前向(定义在事件回调区) */
static void night_layer_show(void);                /* 前向（定义在夜间层段） */
static void night_layer_hide(void);
static bool night_layer_visible(void);
static void night_batt_refresh(void);              /* on_battery（定义在前）要用（仅 NT_BATT_BARS 时有定义） */

#if !NT_BATT_BARS
/* 开关关闭时留空实现:on_battery / night_layer_show 两处调用点不用包 #if;
 * 开关打开时本段自动失效、下方真函数生效,恢复不需要改这里 */
static void night_batt_refresh(void) { }
#endif

static void banner_poll(void)
{
    if (s_alarm_banner == NULL) return;
    const bool ringing = app_alarm_is_ringing();
    const bool shown = !lv_obj_has_flag(s_alarm_banner, LV_OBJ_FLAG_HIDDEN);
    if (ringing != shown) {
        (ringing ? lv_obj_clear_flag : lv_obj_add_flag)(s_alarm_banner, LV_OBJ_FLAG_HIDDEN);
    }
}

/* 夜间层 1s 自愈:NIGHT_MODE 事件回调拿锁超时会被丢弃（#34/#72）,这里按 app_power 的真实夜间态
 * 对齐层的显隐——丢事件最多滞后 1s（与 WiFi 图标/网络面板同一套路） */
static void night_poll(void);                 /* 夜间层 1s 自愈（定义在响铃横幅段） */
static bool s_shot_busy;                      /* 截图进行中:自愈这期间不动夜间层（定义在截图段,这里先声明） */

static void night_poll(void)
{
    if (s_night_layer == NULL) return;
    if (s_shot_busy) return;                 /* 截图中间（2026-12-25）:层是故意藏的,别"自愈"回去 */
    const bool want = app_power_is_night();
    if (want == night_layer_visible()) return;
    ESP_LOGW(TAG, "night layer self-heal: app_power night=%d (event dropped?)", (int)want);
    (want ? night_layer_show : night_layer_hide)();
}

static void banner_timer_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    banner_poll();
    night_poll();     /* 常驻 1s:与响铃横幅共用一个 timer */
}

/* 小夜灯整屏白层（U6,2026-12-03 用户定:BOOT 键长按 2s 开关,取消夜灯页）。
 * 挂 top layer 且建在响铃横幅之前——横幅在其上,响铃时仍可见可停;页点在其下,被盖住无妨。
 * 白层可点击（无回调）:吃掉触摸,底下页面不会被盲操作;关灯只靠按键。
 * 提示跟着 BOOT 键的物理位置走:USB 朝右（ROTATION_270）时键在屏右上方 → 提示右上角、"长按关闭 ︿"
 * （箭头在右,向上）;掉头后键在左下方 → 提示左下角、"﹀ 长按关闭"（箭头在左,向下）（2026-12-03 用户定）。
 * 深色字压白底。 */
static lv_obj_t *s_nightlight_hint;

static void nightlight_hint_place(void)
{
    if (s_nightlight_hint == NULL) return;
    const bool usb_right = (bsp_lcd_get_rotation() == LV_DISPLAY_ROTATION_270);
    lv_label_set_text(s_nightlight_hint, usb_right ? "长按关闭 " LV_SYMBOL_UP
                                                    : LV_SYMBOL_DOWN " 长按关闭");
    lv_obj_align(s_nightlight_hint, usb_right ? LV_ALIGN_TOP_RIGHT : LV_ALIGN_BOTTOM_LEFT,
                 usb_right ? -16 : 16, usb_right ? 10 : -10);
}

static void nightlight_layer_create(void)
{
    s_nightlight = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_nightlight, 640, 172);
    lv_obj_set_pos(s_nightlight, 0, 0);
    lv_obj_set_style_bg_color(s_nightlight, lv_color_white(), 0);
    lv_obj_set_style_border_width(s_nightlight, 0, 0);
    lv_obj_set_style_radius(s_nightlight, 0, 0);
    lv_obj_clear_flag(s_nightlight, LV_OBJ_FLAG_SCROLLABLE);
    /* 打拖动归属标:白层上横滑不走 indev 级手势翻页（否则页面在白层底下悄悄翻,关灯后已换页）——
     * 对象级触摸靠"可点击+无回调"被吃掉,indev 级 GESTURE 不经对象查找,须单独挡 */
    ui_gesture_owner_mark(s_nightlight);

    s_nightlight_hint = lv_label_create(s_nightlight);
    lv_obj_set_style_text_font(s_nightlight_hint, &noto_sans_sc_24, 0);
    lv_obj_set_style_text_color(s_nightlight_hint, lv_color_hex(0x626D7B), 0);
    nightlight_hint_place();

    lv_obj_add_flag(s_nightlight, LV_OBJ_FLAG_HIDDEN);
}

static void banner_create_top(void)
{
    s_alarm_banner = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_alarm_banner, 640, 40);
    lv_obj_align(s_alarm_banner, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(s_alarm_banner, lv_color_hex(0xB3261E), 0);
    lv_obj_set_style_border_width(s_alarm_banner, 0, 0);
    lv_obj_set_style_radius(s_alarm_banner, 0, 0);
    lv_obj_clear_flag(s_alarm_banner, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *banner_text = lv_label_create(s_alarm_banner);
    lv_obj_set_style_text_font(banner_text, &noto_sans_sc_24, 0);
    lv_obj_set_style_text_color(banner_text, lv_color_white(), 0);
    lv_label_set_text(banner_text, LV_SYMBOL_BELL " 闹钟响了");
    lv_obj_align(banner_text, LV_ALIGN_LEFT_MID, 16, 0);

    lv_obj_t *btn_stop = lv_button_create(s_alarm_banner);
    lv_obj_set_size(btn_stop, 100, 30);
    lv_obj_align(btn_stop, LV_ALIGN_RIGHT_MID, -8, 0);
    lv_obj_add_event_cb(btn_stop, alarm_stop_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *btn_lab = lv_label_create(btn_stop);
    lv_obj_set_style_text_font(btn_lab, &noto_sans_sc_24, 0);
    lv_label_set_text(btn_lab, "停止");
    lv_obj_center(btn_lab);

    lv_obj_add_flag(s_alarm_banner, LV_OBJ_FLAG_HIDDEN);

    s_banner_timer = lv_timer_create(banner_timer_cb, 1000, NULL);   /* 常驻,不随页面暂停 */
}

/* ------------------------------------------------------------------ */
/* 事件回调（app_power/app_alarm 任务上下文,操作 LVGL 须持锁）           */
/* ------------------------------------------------------------------ */
static void on_battery(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    LV_UNUSED(arg); LV_UNUSED(base); LV_UNUSED(id);
    const ll_battery_state_t *st = (const ll_battery_state_t *)data;
    if (st == NULL) return;
#if NT_BATT_BARS
    s_batt_snap = *st;                   /* 夜间层电量快照先存下:下面拿不到锁也不丢,下次显示即最新 */
    s_batt_valid = true;
#endif
    if (!bsp_lcd_lock(200)) return;

    home_cards_set_battery(st);          /* 推送快照,时钟卡状态行 1s 内刷 */
    if (night_layer_visible()) night_batt_refresh();   /* 夜间层显示时才动它的电量柱（开关关=空函数） */
    bsp_lcd_unlock();
}

static void on_orientation(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    LV_UNUSED(arg); LV_UNUSED(base); LV_UNUSED(id);
    ESP_LOGI(TAG, "event bus OK: ORIENTATION -> %d", *(int *)data);
    /* 小夜灯提示跟着 BOOT 键物理位置换边（旋 180° 后键从右上变左下） */
    if (bsp_lcd_lock(200)) {
        nightlight_hint_place();
        bsp_lcd_unlock();
    }
}

/* 网络状态（app_net 发,载荷 uint8_t = app_net_state_t,U8 起六态）→ 时钟卡状态行图标。
 * 时钟卡逻辑不变仍是二值:"有网"口径 = NET_CONNECTED（拿到 IP 且对上时,互联网可用）,
 * 其余五态（未配置/连接中/找不到/无网络/密码错）都显示叹号;六态明细放 WiFi 卡（U8） */
static void on_net_state(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    LV_UNUSED(arg); LV_UNUSED(base); LV_UNUSED(id);
    const app_net_state_t st = (app_net_state_t)*(const uint8_t *)data;
    const bool connected = (st == NET_CONNECTED);
    if (!bsp_lcd_lock(200)) {
        /* 拿不到锁=本次更新被丢弃（界面状态滞后到下次事件）,必须留痕 */
        ESP_LOGW(TAG, "net state -> %s DROPPED (lvgl lock timeout)", app_net_state_name(st));
        return;
    }
    home_cards_set_net(connected, false);
    bsp_lcd_unlock();
    ESP_LOGI(TAG, "net state -> %s", app_net_state_name(st));
}

static void on_alarm_fired(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    LV_UNUSED(arg); LV_UNUSED(base); LV_UNUSED(id);
    ESP_LOGI(TAG, "event bus OK: ALARM_FIRED, id=%d", *(int *)data);
    /* 2026-12-03 起横幅在 top layer、全页面可见:事件到达即持锁弹出（不等 1s 轮询）;
     * 收起由常驻 banner timer 轮询 is_ringing（自停/停铃后） */
    if (s_alarm_banner != NULL && bsp_lcd_lock(200)) {
        lv_obj_clear_flag(s_alarm_banner, LV_OBJ_FLAG_HIDDEN);
        bsp_lcd_unlock();
    }
}

/* 小夜灯开/关（app_power NIGHTLIGHT_STATE,bool）:持锁挂/收白层;背光由 app_power 自己切 */
static void on_nightlight(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    LV_UNUSED(arg); LV_UNUSED(base); LV_UNUSED(id);
    const bool on = *(const bool *)data;
    if (s_nightlight != NULL && bsp_lcd_lock(200)) {
        (on ? lv_obj_clear_flag : lv_obj_add_flag)(s_nightlight, LV_OBJ_FLAG_HIDDEN);
        bsp_lcd_unlock();
    }
    ESP_LOGI(TAG, "nightlight layer %s", on ? "shown" : "hidden");
}

/* 夜间模式进入/退出（app_power NIGHT_MODE,bool,U12）:与亮度切换是同一事件、同一瞬间——
 * app_power 那边先切背光再广播,这里持锁挂/收夜间层。拿不到锁就丢给 1s 自愈 */
static void on_night_mode(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    LV_UNUSED(arg); LV_UNUSED(base); LV_UNUSED(id);
    const bool in_night = *(const bool *)data;
    if (s_night_layer == NULL) return;    /* 开机 init 期间（层未建）:app_ui_init 末尾按状态同步,不算丢 */
    if (bsp_lcd_lock(200)) {
        (in_night ? night_layer_show : night_layer_hide)();
        bsp_lcd_unlock();
        ESP_LOGI(TAG, "night layer %s", in_night ? "shown" : "hidden");
        return;
    }
    ESP_LOGW(TAG, "night layer -> %s DROPPED (lvgl lock timeout)", in_night ? "shown" : "hidden");
}

/* 闹钟列表变更（app_alarm 增删改/单次触发自删时发）:只置脏标志——v2 时钟卡经钩子;
 * 真正的重读在其 1s timer（LVGL 任务锁内）做。回调在 sys_evt 任务上下文（栈余量仅 ~660B）,
 * 不持锁不碰 LVGL（#36:锁不可重入;同 on_alarm_fired 思路）。
 * 背景:时钟卡的闹钟行按"分钟跳变才重算"省重绘,没有此通知增删后最长滞后 59s
 * （夜间层 2026-12-07 起只显示时间,不再有闹钟行,无需通知） */
static void on_alarm_changed(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    LV_UNUSED(arg); LV_UNUSED(base); LV_UNUSED(id); LV_UNUSED(data);
    home_cards_set_alarm_dirty();
    ESP_LOGI(TAG, "alarm list changed");
}

/* 响铃横幅 STOP 按钮 */
static void alarm_stop_btn_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    app_alarm_stop();
    lv_obj_add_flag(s_alarm_banner, LV_OBJ_FLAG_HIDDEN);
}

/* ------------------------------------------------------------------ */
/* 夜间模式整屏层（U12,2026-12-07 用户定;同日多轮真机调整后定稿:
 *   一个居中的 160px 时间,日期/星期/闹钟去掉;电量柱当晚设计又停用,见 NT_BATT_BARS）
 *   盖在当前界面上的一整页,底下页面不动;触摸一下=层吃掉+拿开。日间主题=现有各页,不动。 */
/* ------------------------------------------------------------------ */

/* ================= 以下电量柱:NT_BATT_BARS=1 时才编译（2026-12-07 晚停用,代码保留） ================= */
#if NT_BATT_BARS
/* 电量柱几何:左右各一列 8 根竖直叠放,整列与数字墨迹同高:每根 24×10、间隔 6 → 10×8+6×7=122（y=9~131）;
 * 左列 x=52..76、右列 x=564..588,各自居中在数字两侧的空白带（离屏边 52、离数字墨迹 51）。 */
#define NT_BATT_N       8
#define NT_BATT_W       24
#define NT_BATT_H       10
#define NT_BATT_GAP     6
#define NT_BATT_TOP     9     /* = 数字墨迹顶 */
#define NT_BATT_LX      52
#define NT_BATT_RX      564
#define NT_BATT_OPA_OFF 30    /* 未点亮:白 12%,留底看得出总共 8 根 */
#define NT_BATT_HOLD_S 3      /* 防抖:亮根数要连续 3 秒不同才切换 */

/* 电量柱刻度（用户定,线性,从下往上点亮）:亮根数 = 电量百分比 ÷ 12.5 向上取整——
 *   ≥90% → 8 根全亮;80% → 7;70% → 6;60% → 5;50/40% → 4;30% → 3;20% → 2;≤10% → 1 根（该充电了）。
 * 两态:亮的 = 与时间同色（COL_FG）,不变色不调光;灭的 = 12% 白底。不看充电状态（用户定）。
 * 防抖:电池电压在档位边界每秒抖动时（实测插电 CV 期 4179↔4188mV,满电线 4180）电量百分比会来回翻,
 * 亮根数要连续 NT_BATT_HOLD_S 秒不同才切换,柱子不闪;第一份数据直接落位。
 * 亮根数没变就不重绘（电池事件每秒来一次） */
static void night_batt_refresh(void)
{
    if (s_batt_bars[0][0] == NULL) return;

    static int shown = 0;                 /* 当前亮根数（跨显隐保持）;0 = 没有电池数据,全暗 */
    static int cand = 0, cand_cnt = 0;    /* 防抖候选值及其已连续的秒数 */
    if (!s_batt_valid) {
        shown = cand = cand_cnt = 0;
    } else {
        int want = (s_batt_snap.percent * 2 + 24) / 25;   /* ceil(percent / 12.5) */
        if (want < 1) want = 1;
        if (want > NT_BATT_N) want = NT_BATT_N;
        if (shown == 0)         { shown = want; cand_cnt = 0; }           /* 第一份数据直接落位 */
        else if (want == shown) { cand_cnt = 0; }
        else if (want == cand)  { if (++cand_cnt >= NT_BATT_HOLD_S) { shown = want; cand_cnt = 0; } }
        else                    { cand = want; cand_cnt = 1; }
    }

    const uint8_t key = (uint8_t)(s_batt_valid ? shown : 0);
    static uint8_t s_batt_key = 0xFF;
    if (key == s_batt_key) return;
    s_batt_key = key;

    /* 柱子底色建对象时就是 COL_FG,这里只动透明度:亮=不透明,灭=12% */
    for (int side = 0; side < 2; side++) {
        for (int i = 0; i < NT_BATT_N; i++) {
            const bool lit = (NT_BATT_N - 1 - i) < shown;   /* 从下往上:下标 7 = 最下面一根 */
            lv_obj_set_style_bg_opa(s_batt_bars[side][i], lit ? LV_OPA_MAX : NT_BATT_OPA_OFF, 0);
        }
    }
}
#endif /* NT_BATT_BARS */
/* ================= 电量柱代码结束 ================= */

static void night_layer_press_cb(lv_event_t *e)
{
    /* 退出夜间模式由 indev 级 touch_cb 在 PRESSED 即刻触发;本回调挂在 s_night_layer 自身,做两件事:
     *  - PRESSED:lv_indev_wait_release() 拦住本次按压直到松手——此后不再派发 PRESSING/手势/长按,
     *    层收起后也不会重新搜到底下页面,松手不发 RELEASED/CLICKED。属预防性加固（按 LVGL 源码推断,
     *    未在真机观察到穿透）:本板触摸芯片报点间隔大于去抖窗,手指稍停再抬,后续报点可能落到刚露出的页面上。
     *  - PRESS_LOST:wait_release 之后的松手以 PRESS_LOST 送达本层,而 indev 级 RELEASED 不再派发
     *    （lv_indev.c indev_proc_release 的 wait_until_release 分支）——补记一次活动时间,
     *    空闲计时才与其他触摸一致从"松手"起算,而不是从"按下"起算。
     * 其上的响铃横幅"停止"按钮按下目标不是本层,不受影响 */
    if (lv_event_get_code(e) == LV_EVENT_PRESS_LOST) {
        app_power_notify_activity();       /* 此时夜间已在 PRESSED 退出,这里只刷新活动时间 */
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (indev != NULL) lv_indev_wait_release(indev);
}

static void night_layer_show(void)
{
    if (s_night_layer == NULL) return;
    s_last_sec = 0xFF;
    s_v1_last_min = 0xFF;                                /* 复位分钟门控:避免同分钟不同小时卡住 1 分钟 */
    night_time_refresh();                                /* 盖上瞬间就是当前时间,不再闪头 1 秒旧时间 */
    night_batt_refresh();                                /* 电量柱（NT_BATT_BARS=0 时是空函数）;启用时=盖上即最新电量 */
    lv_obj_clear_flag(s_night_layer, LV_OBJ_FLAG_HIDDEN);
    if (s_home_timer) lv_timer_resume(s_home_timer);     /* 显示时每秒刷新时间 */
}

static void night_layer_hide(void)
{
    if (s_night_layer == NULL) return;
    lv_obj_add_flag(s_night_layer, LV_OBJ_FLAG_HIDDEN);
    if (s_home_timer) lv_timer_pause(s_home_timer);      /* 隐藏时零刷新开销 */
}

static bool night_layer_visible(void)
{
    return s_night_layer != NULL && !lv_obj_has_flag(s_night_layer, LV_OBJ_FLAG_HIDDEN);
}

/* ---- 截图接口的配合（2026-12-25;顺序和道理见 app_ui.h）----
 * s_shot_busy（begin 到 end 之间为真）在前面 night_poll 处声明 */
static bool s_shot_night;      /* 截图前夜间层露着没有 */
static bool s_shot_light;      /* 小夜灯白层露着没有 */
static bool s_shot_switched;   /* 这次有没有切页 */
static int s_shot_prev_id;     /* 切之前停在哪一页 */

void app_ui_shot_begin(int page_id)
{
    s_shot_busy = true;
    s_shot_switched = false;
    /* 先切页再藏页点:切页（nav_load）会把页点点亮,顺序反了图里就带着页点（2026-12-25 真机） */
    if (page_id >= 0 && page_id != app_ui_nav_current_id() && !app_ui_nav_is_secondary() &&
        app_ui_nav_pos_of(page_id) >= 0) {
        s_shot_prev_id = app_ui_nav_current_id();
        app_ui_nav_goto_id(page_id, false);          /* 无动画切过去（正有切页动画在跑时它不动,那就拍当前页） */
        s_shot_switched = (app_ui_nav_current_id() == page_id);
    }
    s_shot_night = night_layer_visible();
    s_shot_light = (s_nightlight != NULL && !lv_obj_has_flag(s_nightlight, LV_OBJ_FLAG_HIDDEN));
    if (s_shot_night) night_layer_hide();
    if (s_shot_light) lv_obj_add_flag(s_nightlight, LV_OBJ_FLAG_HIDDEN);
    app_ui_nav_dots_hide_now();
}

size_t app_ui_shot_capture(void *out, size_t cap)
{
    lv_display_t *disp = lv_display_get_default();
    lv_draw_buf_t *db;
    size_t total;

    lv_refr_now(NULL);                               /* 整帧重画一遍,缓冲里就是当前画面 */
    db = lv_display_get_buf_active(disp);
    if (db == NULL || db->data == NULL) return 0;
    total = (size_t)db->header.stride * db->header.h;
    if (total == 0 || total > cap) return 0;
    memcpy(out, db->data, total);
    return total;
}

void app_ui_shot_end(void)
{
    if (s_shot_switched)
        app_ui_nav_goto_id(s_shot_prev_id, false);
    if (s_shot_night) night_layer_show();
    if (s_shot_light) lv_obj_clear_flag(s_nightlight, LV_OBJ_FLAG_HIDDEN);
    app_ui_nav_dots_restore();
    lv_refr_now(NULL);
    s_shot_busy = false;
}

/* 夜间层布局（640×172,屏幕正中只有时间;电量柱已停用,NT_BATT_BARS=1 才有）。
 * 时间 = 160px 数字,行高 122;数字墨迹 ~75×120 占屏高 70%（192px 那版用户嫌太大不协调）。
 * 垂直位置:几何居中是 y=25,用户看真机两次都说"再高一点",每次 7px → 现在是 y=11（label 盒 11~133,数字墨迹 9~131）。
 * 拆 "HH" ":" "MM" 三个定宽盒（宽 186/48/186）,盒关于屏幕中线 x=320 对称:时右对齐、冒号居中、分左对齐;
 * 冒号闪成空格（空格 adv 35.8 < 冒号 44.5）只在自家盒内居中,时/分不抖。
 * 冒号单独抬高 NT_COLON_RISE:Noto 的冒号按正文排（下点贴基线,墨迹 -2..85）,数字墨迹 -2..120,
 * 冒号墨迹中心比数字中心低 18px,大数字时钟里显得"有点低"（2026-12-07 用户真机）→ 抬到两者中心齐平。
 * 电量柱（已停用）:几何与刻度定稿值见上方 NT_BATT_* 注释——左右各一列 8 根、整列与数字同高、
 *   从下往上点亮、灭的留底;不看充电状态（用户定）。 */
#define NT_TIME_Y     11      /* 几何居中为 25;用户要再高一点,两次各 7px（2026-12-07 真机） */
#define NT_COLON_RISE (-18)
#define NT_HH_X       110    /* 110..296 右对齐 */
#define NT_COLON_X    296    /* 296..344 居中 */
#define NT_MM_X       344    /* 344..530 左对齐 */
#define NT_BOX_W      186
#define NT_COLON_W    48     /* ≥ 冒号 adv 44.5,窄了会换行/裁字 */

static lv_obj_t *night_time_label(int32_t x, int32_t w, lv_text_align_t align, const char *txt)
{
    lv_obj_t *lb = lv_label_create(s_night_layer);
    lv_obj_set_style_text_font(lb, &noto_num_160, 0);
    lv_obj_set_style_text_color(lb, lv_color_hex(COL_FG), 0);
    lv_obj_set_pos(lb, x, NT_TIME_Y);
    lv_obj_set_width(lb, w);
    lv_obj_set_style_text_align(lb, align, 0);
    lv_label_set_text(lb, txt);
    return lb;
}

static void night_layer_create(void)
{
    /* 挂 top layer、整屏 640×172:建在小夜灯白层/响铃横幅之前 → 它俩在其上（z 序=创建序） */
    s_night_layer = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_night_layer, 640, 172);
    lv_obj_set_pos(s_night_layer, 0, 0);
    lv_obj_set_style_bg_color(s_night_layer, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_border_width(s_night_layer, 0, 0);
    lv_obj_set_style_radius(s_night_layer, 0, 0);
    lv_obj_clear_flag(s_night_layer, LV_OBJ_FLAG_SCROLLABLE);
    /* 可点击+按压回调 wait_release:吃掉"退出夜间"的那一下触摸,底下页面不会被盲操作;
     * 拖动归属标:层上横滑不走 indev 级手势翻页（同小夜灯白层的教训,#64） */
    ui_gesture_owner_mark(s_night_layer);
    lv_obj_add_event_cb(s_night_layer, night_layer_press_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_night_layer, night_layer_press_cb, LV_EVENT_PRESS_LOST, NULL);

    /* 时间大数字——160px 自定义等宽数字,三段定宽盒（见上）。
     * 注意:勿用 transform_scale 放大文本——变换对象走图层渲染路径
     * （每帧 malloc 大缓冲+重绘,LVGL 任务占满 core0 饿死 IDLE 触发看门狗,
     * 2026-11-18 实测） */
    s_hh_label    = night_time_label(NT_HH_X, NT_BOX_W, LV_TEXT_ALIGN_RIGHT, "--");
    s_colon_label = night_time_label(NT_COLON_X, NT_COLON_W, LV_TEXT_ALIGN_CENTER, ":");
    s_mm_label    = night_time_label(NT_MM_X, NT_BOX_W, LV_TEXT_ALIGN_LEFT, "--");
    /* 冒号盒单独抬高（见 NT_COLON_RISE）;盒顶会越到层外 y<0,但墨迹在 y=28..115,层按父区裁剪不影响 */
    lv_obj_set_y(s_colon_label, NT_TIME_Y + NT_COLON_RISE);

#if NT_BATT_BARS
    /* 左右两列电量柱（用户设计,几何见 NT_BATT_*）;亮暗由 night_batt_refresh 按电池事件更新。
     * 纯色块对象:关掉默认主题的边框/圆角,清 SCROLLABLE/CLICKABLE——触摸仍归夜间层自己吃 */
    for (int i = 0; i < NT_BATT_N; i++) {
        const int32_t y = NT_BATT_TOP + i * (NT_BATT_H + NT_BATT_GAP);
        for (int side = 0; side < 2; side++) {
            lv_obj_t *bar = lv_obj_create(s_night_layer);
            lv_obj_set_pos(bar, side ? NT_BATT_RX : NT_BATT_LX, y);
            lv_obj_set_size(bar, NT_BATT_W, NT_BATT_H);
            lv_obj_set_style_bg_color(bar, lv_color_hex(COL_FG), 0);
            lv_obj_set_style_bg_opa(bar, NT_BATT_OPA_OFF, 0);
            lv_obj_set_style_border_width(bar, 0, 0);
            lv_obj_set_style_radius(bar, 0, 0);
            lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
            s_batt_bars[side][i] = bar;
        }
    }
#endif

    /* 1s 刷新（冒号闪烁;时/分按分钟）;层默认隐藏 → timer 建好即挂起 */
    s_home_timer = lv_timer_create(home_timer_cb, 1000, NULL);
    lv_timer_pause(s_home_timer);
    lv_obj_add_flag(s_night_layer, LV_OBJ_FLAG_HIDDEN);
}

/* ------------------------------------------------------------------ */
/* 脚本页（U8,2026-12-23;2026-12-25 起一页一个脚本实例）:整页交给 JS 脚本
 *   第一版是"C 画左上'天气'标题 + 标题下面 640×138 的内容区";同日第三版用户看实物后嫌标题多余、
 *   要整页放开 → 标题去掉,内容区放大到整页 640×172（版式全由脚本画;第三版是用户从草图 A / B 里挑的 A）;
 *   同日第四版用户看真机嫌左下太挤 → 只改脚本简化版式（地名 / 当前温度 + 图标 / 湿度,旁边竖着 最高 /
 *   天气现象 / 最低,右 = 未来 5 个小时 48px 图标）,C 这边没再动。
 *   2026-12-25 起天气最多 4 页（页面 id 1~4,一个地点一页）、自定义最多 4 页（id 5~8,一个槽位一页）,
 *   每页一个宿主容器（app_ui_js_host,按页面 id 取）;页面开机全建好,排进导航几页看设置（下面"页面顺序"）。
 *   内容区是 app_js 的地盘——脚本运行时开机时把根容器挂进来;脚本顶层抛异常时这块是空的,运行时会在
 *   里面放一行提示;运行时根本没起来（app_js_init 失败）时也是空的,只有开机日志。
 *   没有页名的一级页:页表里的 name 只作标识;横滑导航、页点仍归 app_ui_nav。 */
/* ------------------------------------------------------------------ */
_Static_assert(APP_UI_JS_HOST_W == 640 && APP_UI_JS_HOST_H == 172, "content area must fill the whole page");

static lv_obj_t *s_js_host[UI_PAGE_ID_COUNT];   /* 每个脚本页一个宿主（= 整页）,按页面 id 存 */

static lv_obj_t *js_page_create(uint8_t page_id)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(UI_COL_BG), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *host = lv_obj_create(scr);
    lv_obj_set_size(host, APP_UI_JS_HOST_W, APP_UI_JS_HOST_H);
    lv_obj_set_pos(host, 0, 0);
    lv_obj_set_style_bg_opa(host, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(host, 0, 0);
    lv_obj_set_style_radius(host, 0, 0);
    lv_obj_set_style_pad_all(host, 0, 0);
    /* 不可点、不可滚:停在本页时横滑翻页照常,内容区不截触摸（脚本放的控件也都不响应点击） */
    lv_obj_clear_flag(host, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    s_js_host[page_id] = host;
    return scr;
}

/* 页表里的 create 不带参数:8 个脚本页各包一层,把自己的页面 id 传进去 */
static lv_obj_t *js_create_w0(void) { return js_page_create(UI_PAGE_ID_WEATHER + 0); }
static lv_obj_t *js_create_w1(void) { return js_page_create(UI_PAGE_ID_WEATHER + 1); }
static lv_obj_t *js_create_w2(void) { return js_page_create(UI_PAGE_ID_WEATHER + 2); }
static lv_obj_t *js_create_w3(void) { return js_page_create(UI_PAGE_ID_WEATHER + 3); }
static lv_obj_t *js_create_c0(void) { return js_page_create(UI_PAGE_ID_CUSTOM + 0); }
static lv_obj_t *js_create_c1(void) { return js_page_create(UI_PAGE_ID_CUSTOM + 1); }
static lv_obj_t *js_create_c2(void) { return js_page_create(UI_PAGE_ID_CUSTOM + 2); }
static lv_obj_t *js_create_c3(void) { return js_page_create(UI_PAGE_ID_CUSTOM + 3); }

lv_obj_t *app_ui_js_host(int page_id)
{
    return (page_id >= 0 && page_id < UI_PAGE_ID_COUNT) ? s_js_host[page_id] : NULL;
}

/* ---- 脚本页的上下滑 → 脚本（2026-12-24 第二步;2026-12-25 起所有脚本页共用这一套）----
 * 导航层把一级页上的上下滑交给"当前页注册的回调"（app_ui_nav_set_vertical_cb,主页卡片走的是同一条路）。
 * 这里不直接碰脚本运行时（依赖方向是 app_js → app_ui,反过来调要加钩子）,只往事件总线发一条
 * LL_EV_SWIPE:app_js 订阅它,只把这一条投给画在前台这一页上的那个脚本实例（按页面 id 认）,
 * 在 js 任务里变成脚本的 swipe 事件,参数 {dir: 'up' | 'down', x, scr}。
 * 左右滑仍归导航层翻页;二级页期间导航层不转发（现状）。
 * 回调在 LVGL 任务里跑;on_show / on_hide 也可能从事件任务里被调（程序切页）,所以里面只登记函数指针。 */
typedef struct {
    uint8_t dir;      /* 1 = 上滑（手指向上,LV_DIR_TOP）/ 2 = 下滑 */
    uint8_t page;     /* 前台这一页的页面 id（UI_PAGE_ID_*）:app_js 据此只投给画在这一页上的实例 */
    int16_t x;        /* 按下起点的 x */
} swipe_msg_t;
_Static_assert(sizeof(swipe_msg_t) == 4, "swipe payload must be 4 bytes (app_event.h)");

static void js_page_on_gesture(lv_dir_t dir, int32_t start_x)
{
    swipe_msg_t msg = {
        .dir = (uint8_t)((dir == LV_DIR_TOP) ? 1 : 2),
        .page = (uint8_t)app_ui_nav_current_id(),
        .x = (int16_t)start_x,
    };
    app_event_post(LL_EV_SWIPE, &msg, sizeof(msg), 0);
}

static void js_page_on_hide(void)
{
    app_ui_nav_set_vertical_cb(NULL);                /* 注销:别的页的上下滑不进脚本 */
}

static void js_page_on_show(void)
{
    app_ui_nav_set_vertical_cb(js_page_on_gesture);  /* 脚本页接管上下滑 */
}

/* ------------------------------------------------------------------ */
/* 页面顺序（2026-12-25 起,页数可变;设计/自定义界面与脚本槽位设计.md §4.1）
 *   主页 → 天气 ×N → 自定义 ×M → 沙漏 → 相册 → 提醒 → 设置。
 *   N = 地点库里开着显示的地点数（1~4;一个都没开、读不到、解析不了 = 1,和原先一样一屏）,
 *   M = 自定义槽位里有页面的个数（app_js 按"开关开着 + 板上脚本在"定了告诉这里,app_ui_set_custom_pages）。
 *   地点库 = 脚本键值存储 js/locs（设备管理页写;格式 [{n, la, lo, s}],s 为真 = 显示）,这里经 app_storage
 *   同步读（几毫秒）自己数 s 的个数;weather.js 取地点用的也是这份（第 5 小步起按 ui.slot 对号）。
 *   地点库变了（LL_EV_STORE_CHANGED,键 locs）:事件任务里只置脏标志,由 LVGL 任务里的 1 秒定时器重排——
 *   重排要拿 LVGL 锁、读存储,事件任务的栈小,不在那儿做。 */
/* ------------------------------------------------------------------ */
#define UI_LOCS_NS         "js"
#define UI_LOCS_KEY        "locs"
#define UI_LOCS_DEPTH_MAX  4      /* 这份 JSON 最深两层;超过的不解析（cJSON 递归,LVGL 任务栈只有 8KB,PROJECT_MEMORY #136） */
#define UI_WX_PAGES_MAX    4

static volatile bool s_order_dirty = false;
static uint8_t s_order[UI_PAGE_ID_COUNT];
static uint8_t s_custom_mask = 0;       /* 自定义槽位里有页面的位图（app_ui_set_custom_pages） */

/* 嵌套深度检查:字符串里的括号不算（地名里带个括号是常事） */
static bool json_depth_ok(const char *s)
{
    int depth = 0;
    bool in_str = false;

    for (; *s != '\0'; s++) {
        if (in_str) {
            if (*s == '\\' && s[1] != '\0') s++;
            else if (*s == '"') in_str = false;
            continue;
        }
        if (*s == '"') in_str = true;
        else if (*s == '{' || *s == '[') {
            if (++depth > UI_LOCS_DEPTH_MAX) return false;
        } else if (*s == '}' || *s == ']') {
            depth--;
        }
    }
    return true;
}

/* 地点库里开着显示的地点数,1~4;读不到 / 坏了 = 1 */
static int locs_shown_count(void)
{
    char *buf = heap_caps_malloc(APP_STORAGE_NVS_MAX_BLOB + 1, MALLOC_CAP_SPIRAM);
    size_t len = APP_STORAGE_NVS_MAX_BLOB;
    cJSON *locs = NULL;
    int shown = 0;

    if (buf == NULL)
        return 1;
    if (app_storage_nvs_get_blob(UI_LOCS_NS, UI_LOCS_KEY, buf, &len) == ESP_OK &&
        len > 0 && len <= APP_STORAGE_NVS_MAX_BLOB) {
        buf[len] = '\0';
        if (json_depth_ok(buf))
            locs = cJSON_Parse(buf);   /* 存储里的东西也过一道深度（脚本也写得进来,不一定是设备管理页拼的） */
    }
    heap_caps_free(buf);
    if (cJSON_IsArray(locs)) {
        const int n = cJSON_GetArraySize(locs);
        for (int i = 0; i < n; i++) {
            const cJSON *s = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(locs, i), "s");
            /* 设备管理页写的是数字 0/1（web_get_int 校验过）,脚本写的可能是 true / false:两种都认 */
            if ((cJSON_IsBool(s) && cJSON_IsTrue(s)) || (cJSON_IsNumber(s) && s->valuedouble != 0.0))
                shown++;
        }
    }
    cJSON_Delete(locs);
    return (shown >= 1) ? ((shown > UI_WX_PAGES_MAX) ? UI_WX_PAGES_MAX : shown) : 1;
}

/* 按设置拼出页面顺序,返回页数。天气页几页,主页的天气卡就是几张（2026-12-26）——同一份数 */
static int order_build(uint8_t *out)
{
    int n = 0;

    out[n++] = UI_PAGE_ID_HOME;
    const int wx = locs_shown_count();
    home_cards_set_wx_count(wx);
    for (int i = 0; i < wx; i++)
        out[n++] = (uint8_t)(UI_PAGE_ID_WEATHER + i);
    for (int i = 0; i < 4; i++)              /* 自定义槽位,按槽位号 */
        if (s_custom_mask & (1u << i))
            out[n++] = (uint8_t)(UI_PAGE_ID_CUSTOM + i);
    out[n++] = UI_PAGE_ID_HOURGLASS;
    out[n++] = UI_PAGE_ID_PHOTOS;
    out[n++] = UI_PAGE_ID_REMINDERS;
    out[n++] = UI_PAGE_ID_SETTINGS;
    return n;
}

/* 按设置重排一遍（须持 LVGL 锁） */
static void order_rebuild_now(void)
{
    uint8_t order[UI_PAGE_ID_COUNT];
    app_ui_nav_rebuild(order, order_build(order));
}

/* LVGL 任务里:地点库变了就重排（最多晚 1 秒） */
static void order_tick_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    if (!s_order_dirty)
        return;
    s_order_dirty = false;
    order_rebuild_now();
}

void app_ui_set_custom_pages(uint8_t mask)
{
    mask &= 0x0F;
    if (mask == s_custom_mask)
        return;
    s_custom_mask = mask;
    if (bsp_lcd_lock(200)) {              /* 调用方多半没拿锁（app_js 的开机 / 接口） */
        order_rebuild_now();
        bsp_lcd_unlock();
    } else {
        s_order_dirty = true;             /* 拿不到锁:1 秒内由定时器排 */
    }
}

static void on_store_changed(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    LV_UNUSED(arg); LV_UNUSED(base); LV_UNUSED(id);
    /* 载荷是改了的键名（C 字符串）:只认地点库;事件任务栈小,这里只置标志 */
    if (data == NULL || strcmp((const char *)data, UI_LOCS_KEY) != 0)
        return;
    s_order_dirty = true;
}

/* ------------------------------------------------------------------ */
/* 一级页面表（2026-12-25 起按页面 id 排,开机全建好,显示顺序另给——见上面"页面顺序"）
 * 页面 id 是稳定标识,和排在第几位无关（UI_PAGE_ID_*,app_ui_nav.h）;屏幕按 id 存,所以下标 = id。
 * 历史:UI 跟踪 §1 的页数几经变化（闹钟迁入设置页 U7 → 8 页,取消夜灯页 U6 → 7 页,声音迁入设置 → 6 页）;
 * 2026-12-23 天气页换成真页面（整页交给 JS 脚本,页面上没有标题）;其余占位页随对应任务逐页替换。 */
/* ------------------------------------------------------------------ */
static lv_obj_t *ph_reminders(void){ return app_ui_nav_placeholder("提醒",   LV_SYMBOL_LIST); }
static lv_obj_t *ph_photos(void)   { return app_ui_nav_placeholder("相册",   LV_SYMBOL_IMAGE); }

static const ui_page_def_t k_pages[UI_PAGE_ID_COUNT] = {
    [UI_PAGE_ID_HOME]      = { .id = UI_PAGE_ID_HOME, .name = "主页",  .create = home_v2_create, .on_show = home_v2_on_show, .on_hide = home_v2_on_hide },
    /* 天气 ×4:一个地点一页,整页交给 JS 脚本;name 只作标识、不画出来;上下滑转给脚本（12-24） */
    [UI_PAGE_ID_WEATHER + 0] = { .id = UI_PAGE_ID_WEATHER + 0, .name = "天气", .create = js_create_w0, .on_show = js_page_on_show, .on_hide = js_page_on_hide },
    [UI_PAGE_ID_WEATHER + 1] = { .id = UI_PAGE_ID_WEATHER + 1, .name = "天气", .create = js_create_w1, .on_show = js_page_on_show, .on_hide = js_page_on_hide },
    [UI_PAGE_ID_WEATHER + 2] = { .id = UI_PAGE_ID_WEATHER + 2, .name = "天气", .create = js_create_w2, .on_show = js_page_on_show, .on_hide = js_page_on_hide },
    [UI_PAGE_ID_WEATHER + 3] = { .id = UI_PAGE_ID_WEATHER + 3, .name = "天气", .create = js_create_w3, .on_show = js_page_on_show, .on_hide = js_page_on_hide },
    /* 自定义 ×4:一个槽位一页（第 6 小步起按开关排进去） */
    [UI_PAGE_ID_CUSTOM + 0] = { .id = UI_PAGE_ID_CUSTOM + 0, .name = "自定义", .create = js_create_c0, .on_show = js_page_on_show, .on_hide = js_page_on_hide },
    [UI_PAGE_ID_CUSTOM + 1] = { .id = UI_PAGE_ID_CUSTOM + 1, .name = "自定义", .create = js_create_c1, .on_show = js_page_on_show, .on_hide = js_page_on_hide },
    [UI_PAGE_ID_CUSTOM + 2] = { .id = UI_PAGE_ID_CUSTOM + 2, .name = "自定义", .create = js_create_c2, .on_show = js_page_on_show, .on_hide = js_page_on_hide },
    [UI_PAGE_ID_CUSTOM + 3] = { .id = UI_PAGE_ID_CUSTOM + 3, .name = "自定义", .create = js_create_c3, .on_show = js_page_on_show, .on_hide = js_page_on_hide },
    [UI_PAGE_ID_HOURGLASS] = { .id = UI_PAGE_ID_HOURGLASS, .name = "沙漏",  .create = ui_hourglass_create, .on_show = ui_hourglass_on_show, .on_hide = ui_hourglass_on_hide },
    [UI_PAGE_ID_PHOTOS]    = { .id = UI_PAGE_ID_PHOTOS, .name = "相册",  .create = ph_photos },
    [UI_PAGE_ID_REMINDERS] = { .id = UI_PAGE_ID_REMINDERS, .name = "提醒",  .create = ph_reminders },
    [UI_PAGE_ID_SETTINGS]  = { .id = UI_PAGE_ID_SETTINGS, .name = "设置",  .create = ui_settings_create, .on_show = ui_settings_on_show },   /* U7:显示/闹钟/网络/声音面板在内,新建闹钟与 WiFi 键盘为二级页 */
};

esp_err_t app_ui_init(void)
{
    show_boot_logo();
    /* 开机一律先进正常页面,夜间模式开着也要 30s 无操作才进（2026-12-07 用户定,不从 app_power 抢先判定）。
     * 页面全建好（13 页）,显示顺序按地点库排:1 个地点 = 6 页,和以前一样 */
    const int n = order_build(s_order);
    app_ui_nav_init(k_pages, UI_PAGE_ID_COUNT, s_order, n);
    lv_timer_create(order_tick_cb, 1000, NULL);   /* 地点库变了的重排（最多晚 1 秒） */
    night_layer_create();                       /* 夜间模式整屏层:最先建,白层/横幅在其上 */
    nightlight_layer_create();                  /* 小夜灯白层:先于横幅建,横幅在其上 */
    banner_create_top();                        /* 响铃横幅挂 top layer + 常驻 1s 轮询 timer */

    app_event_subscribe(LL_EV_BATTERY_STATE, on_battery, NULL);
    app_event_subscribe(LL_EV_ORIENTATION, on_orientation, NULL);
    app_event_subscribe(LL_EV_ALARM_FIRED, on_alarm_fired, NULL);
    app_event_subscribe(LL_EV_ALARM_CHANGED, on_alarm_changed, NULL);
    app_event_subscribe(LL_EV_NET_STATE, on_net_state, NULL);
    app_event_subscribe(LL_EV_NIGHTLIGHT_STATE, on_nightlight, NULL);
    app_event_subscribe(LL_EV_NIGHT_MODE, on_night_mode, NULL);
    app_event_subscribe(LL_EV_STORE_CHANGED, on_store_changed, NULL);   /* 地点库变了 → 重排页面 */

    /* 初值同步（2026-11-26 真机踩坑）:WiFi 可能在界面建好前就已连上（开机日志
     * got ip 3.3s / UI ready 5.3s——某次开机的样例值,随环境变化）,那次 NET_STATE
     * 无人订阅即丢失,s_wifi_ok 永远停在 false——时钟卡叹号滑走再滑回也不消失。
     * 订阅后立即查一次当前状态补上。 */
    /* 本函数由 main 持 LVGL 锁调用（main.c: bsp_lcd_lock(-1) → app_ui_init）,不可再拿
     * 同一把锁——bsp_lcd_lock 不可重入,自己等自己 200ms 超时后静默跳过
     * （2026-11-26 首版修复栽在此处:日志打了 connected,初值却没写进去） */
    const bool net0 = app_net_is_connected();
    home_cards_set_net(net0, false);
    ESP_LOGI(TAG, "net state init -> %s", net0 ? "connected" : "disconnected");
    /* 夜间层初值:app_power 的夜间态在 UI 建好前就可能为真（开机 30s 内不会,但规则如此） */
    if (app_power_is_night()) night_layer_show();
    ESP_LOGI(TAG, "night layer init -> %s", night_layer_visible() ? "shown" : "hidden");

    /* LVGL 内存水位（2026-12-04 起 lv_malloc 走 PSRAM,见 bsp_lcd/lv_mem_psram.c;此处是 PSRAM 堆整体:
     * 含绘制缓冲/LVGL 任务栈等,不是 LVGL 独占） */
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    ESP_LOGI(TAG, "UI ready: home v2(3-col) + swipe nav (%d pages) + night layer; lvgl pool free %u/%u, max block %u",
             app_ui_nav_count(), (unsigned)mon.free_size, (unsigned)mon.total_size,
             (unsigned)mon.free_biggest_size);
    return ESP_OK;
}
