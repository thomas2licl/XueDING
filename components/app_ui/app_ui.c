/* app_ui — UI 主页 v1（S2.4,首个正式界面;U1 起挂入横滑导航第 1 页）
 *
 * 布局（640×172 横条,深色夜间友好）——**夜间模式基准样式,勿删（需求 V0.8）**：
 *   左：时间大数字 HH:MM（48px,冒号每秒闪烁示活）
 *   中：日期 + 星期 + 闹钟数
 *   右：电池（图标档位+百分比,充电⚡标注）
 *   顶：响铃横幅（闹钟触发时弹出,STOP 停铃;30s 无操作自灭）——2026-12-03 起挂 top layer,
 *       全页面可见可停（原为主页 screen 子对象,离页看不到）
 * 中文字体未引入（U2 规划中）,日期星期暂用数字/英文。
 * 页面级布局/配色在 U3 主页 v2（设计稿三栏）时拆日间/夜间两套,本文件保留为夜间版。 */

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "lvgl.h"

#include "bsp_lcd.h"
#include "app_event.h"
#include "app_net.h"
#include "app_power.h"
#include "app_clock.h"
#include "app_alarm.h"
#include "app_ui.h"
#include "app_ui_nav.h"
#include "ui_home_cards.h"
#include "ui_page_hourglass.h"
#include "ui_page_settings.h"

/* ============ 开机图（2026-11-19 素材已接入）============
 * 素材 2048×768 PNG → 640×172 RGB565 小端（转换脚本处理,见 boot_logo.c 注释）,
 * 开机显示 3s 后自动进入主界面;BOOT_LOGO_ENABLE 置 0 可跳过（调试/产测） */
extern const lv_image_dsc_t boot_logo_dsc;
#define BOOT_LOGO_ENABLE    1
#define BOOT_LOGO_IMG       (&boot_logo_dsc)
#define BOOT_LOGO_SHOW_MS   3000

/* ---- 中文字体（U2,fonts/ 目录,lv_font_conv 生成,再生成方法见 tools/fonts/）----
 * noto_sans_sc_16/24：GB2312 一级 3755 字+UI 符号（覆盖天气描述/语音识别任意中文）
 * noto_num_64：64px 数字等宽（adv_w 全 568,时间跳动不抖;仅 0-9 : % - +） */
LV_FONT_DECLARE(noto_sans_sc_16);
LV_FONT_DECLARE(noto_sans_sc_24);
LV_FONT_DECLARE(noto_num_64);

static const char *TAG = "app_ui";

/* ---- 主页控件 ---- */
static lv_obj_t *s_time_label;     /* HH:MM 大数字 */
static lv_obj_t *s_date_label;     /* 2026-11-18 */
static lv_obj_t *s_wday_label;     /* WED  🔔n */
static lv_obj_t *s_batt_label;     /* 电池 */
static lv_obj_t *s_alarm_banner;   /* 响铃横幅（top layer,全页面可见;默认隐藏） */
static lv_obj_t *s_nightlight;     /* 小夜灯整屏白层（top layer,默认隐藏;U6 按键触发） */
static lv_timer_t *s_home_timer;   /* 1s 刷新（导航 on_hide 挂起/on_show 恢复） */

static uint8_t s_last_sec = 0xFF;
static uint8_t s_v1_last_min = 0xFF;   /* v1 分钟门控;闹钟列表变更事件复位,不等下一分钟 */

/* ---- 配色 ---- */
#define COL_BG      0x101418
#define COL_FG      0xE8EAED
#define COL_DIM     0x9AA0A6
#define COL_ACCENT  0x8AB4F8

static const char *const k_weekday[7] = { "日", "一", "二", "三", "四", "五", "六" };

/* ------------------------------------------------------------------ */
/* 主页 v2（U3,2026-11-21）:三槽卡片系统（ui_home_cards）
 *   三等分槽,每槽独立上下滑循环切换摘要卡片(滑动切换 160ms),左右滑切页不受影响
 *   卡片=插件(create/refresh)——当前 5 张:时钟2(时间/日期/闹钟+状态行:电池/WiFi/蓝牙)、
 *   WiFi(U8:热点名/五态/信号/IP)、倒计时 为定稿样式;天气(占位)、提醒(占位)待接入
 * v1 原样保留为夜间模式样式（U12 切换,PROJECT_MEMORY 关键约束） */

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
/* 主页 1s 刷新（lv_timer 回调跑在 LVGL 任务=锁内）                     */
/* ------------------------------------------------------------------ */
static void home_timer_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    const bsp_rtc_datetime_t *now = app_clock_get_time();
    if (now == NULL) {
        lv_label_set_text(s_time_label, "--:--");
        return;
    }

    if (now->second != s_last_sec) {          /* 每秒一次（冒号闪烁+秒变化） */
        s_last_sec = now->second;
        lv_label_set_text_fmt(s_time_label, "%02u%c%02u",
                              now->hour, (now->second & 1) ? ':' : ' ', now->minute);

        /* 日期/星期/闹钟数只在分钟跳变时更新（避免每秒无谓重绘 2 个区域）;
         * 闹钟列表变更事件（on_alarm_changed）会复位 s_v1_last_min,下次秒跳变即重算 */
        if (now->minute != s_v1_last_min) {
            s_v1_last_min = now->minute;
            lv_label_set_text_fmt(s_date_label, "%u月%02u日",
                                  now->month, now->day);
            ll_alarm_t alarms[APP_ALARM_MAX];
            const int n = app_alarm_get_all(alarms, APP_ALARM_MAX);
            int enabled = 0;
            for (int i = 0; i < n; i++) {
                if (alarms[i].enabled) enabled++;
            }
            lv_label_set_text_fmt(s_wday_label, "星期%s  " LV_SYMBOL_BELL " %u",
                                  k_weekday[now->weekday % 7], enabled);
        }
    }
}

/* ------------------------------------------------------------------ */
/* 响铃横幅（2026-12-03 起挂 top layer,所有页面可见可停——原为主页 screen 子对象,
 * 滑到别的页既看不到也停不了,只能等 30s 自停;用户要求全页面显示。
 * 显示=LL_EV_ALARM_FIRED 事件持锁立即弹;隐藏=常驻 1s timer 轮询 is_ringing
 * （自停/停铃后收起）,timer 不随页面暂停。S3 音频接入后升级为全屏响铃页（U13） */
/* ------------------------------------------------------------------ */
static lv_timer_t *s_banner_timer;
static void alarm_stop_btn_cb(lv_event_t *e);      /* 前向(定义在事件回调区) */

static void banner_poll(void)
{
    if (s_alarm_banner == NULL) return;
    const bool ringing = app_alarm_is_ringing();
    const bool shown = !lv_obj_has_flag(s_alarm_banner, LV_OBJ_FLAG_HIDDEN);
    if (ringing != shown) {
        (ringing ? lv_obj_clear_flag : lv_obj_add_flag)(s_alarm_banner, LV_OBJ_FLAG_HIDDEN);
    }
}

static void banner_timer_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    banner_poll();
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
    if (!bsp_lcd_lock(200)) return;

    home_cards_set_battery(st);        /* v2:推送快照,时钟卡状态行 1s 内刷 */
    if (s_batt_label == NULL) { bsp_lcd_unlock(); return; }   /* v1 未创建(夜间未启用) */

    const char *icon = LV_SYMBOL_BATTERY_FULL;
    if (st->percent < 20)      icon = LV_SYMBOL_BATTERY_1;
    else if (st->percent < 50) icon = LV_SYMBOL_BATTERY_2;
    else if (st->percent < 90) icon = LV_SYMBOL_BATTERY_3;
    lv_label_set_text_fmt(s_batt_label, "%s%s %u%%",
                          st->charging ? LV_SYMBOL_CHARGE : "",
                          icon, (unsigned)st->percent);
    lv_obj_set_style_text_color(s_batt_label,
        lv_color_hex(st->vbat_mv <= 3300 ? 0xF06464 : COL_FG), 0);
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

/* 网络状态（app_net 发,载荷 uint8_t = app_net_state_t,U8 起五态）→ 时钟卡状态行图标。
 * 时钟卡逻辑不变仍是二值:"有网"口径 = NET_CONNECTED（拿到 IP 且对上时,互联网可用）,
 * 其余四态（连接中/找不到/无网络/密码错）都显示叹号;五态明细放 WiFi 卡（U8） */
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

/* 闹钟列表变更（app_alarm 增删改/单次触发自删时发）:只置脏标志——v2 时钟卡经钩子、
 * v1 复位分钟门控;真正的重读在各自 1s timer（LVGL 任务锁内）做。回调在 sys_evt 任务
 * 上下文（栈余量仅 ~660B）,不持锁不碰 LVGL（#36:锁不可重入;同 on_alarm_fired 思路）。
 * 背景:时钟卡/v1 的闹钟行都按"分钟跳变才重算"省重绘,没有此通知增删后最长滞后 59s */
static void on_alarm_changed(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    LV_UNUSED(arg); LV_UNUSED(base); LV_UNUSED(id); LV_UNUSED(data);
    home_cards_set_alarm_dirty();
    s_v1_last_min = 0xFF;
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
/* 主页 v1 构建（独立 screen;夜间模式基准样式,U12 接入切换——勿删勿改布局） */
/* ------------------------------------------------------------------ */
static lv_obj_t *home_create(void)
{
    lv_obj_t *screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    /* 时间大数字（中偏左,垂直居中）——64px 自定义等宽数字（U2）。
     * 注意:勿用 transform_scale 放大文本——变换对象走图层渲染路径
     * （每帧 malloc 大缓冲+重绘,LVGL 任务占满 core0 饿死 IDLE 触发看门狗,
     * 2026-11-18 实测） */
    s_time_label = lv_label_create(screen);
    lv_obj_set_style_text_font(s_time_label, &noto_num_64, 0);
    lv_obj_set_style_text_color(s_time_label, lv_color_hex(COL_FG), 0);
    lv_label_set_text(s_time_label, "--:--");
    lv_obj_align(s_time_label, LV_ALIGN_CENTER, -150, 0);

    /* 日期（中,中文 24px） */
    s_date_label = lv_label_create(screen);
    lv_obj_set_style_text_font(s_date_label, &noto_sans_sc_24, 0);
    lv_obj_set_style_text_color(s_date_label, lv_color_hex(COL_DIM), 0);
    lv_label_set_text(s_date_label, "--月--日");
    lv_obj_align(s_date_label, LV_ALIGN_CENTER, 40, -32);

    /* 星期 + 闹钟数（中,日期下方,中文 24px） */
    s_wday_label = lv_label_create(screen);
    lv_obj_set_style_text_font(s_wday_label, &noto_sans_sc_24, 0);
    lv_obj_set_style_text_color(s_wday_label, lv_color_hex(COL_ACCENT), 0);
    lv_label_set_text(s_wday_label, "星期-");
    lv_obj_align(s_wday_label, LV_ALIGN_CENTER, 40, 6);

    /* 电池（右） */
    s_batt_label = lv_label_create(screen);
    lv_obj_set_style_text_font(s_batt_label, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_batt_label, lv_color_hex(COL_FG), 0);
    lv_label_set_text(s_batt_label, LV_SYMBOL_BATTERY_FULL " --%");
    lv_obj_align(s_batt_label, LV_ALIGN_RIGHT_MID, -30, 0);

    /* 1s 刷新（时间/秒闪烁） */
    s_home_timer = lv_timer_create(home_timer_cb, 1000, NULL);
    return screen;
}

/* 导航生命周期：离开主页挂起刷新,回主页恢复（LVGL 任务上下文,免锁） */
static void home_on_hide(void)
{
    if (s_home_timer) lv_timer_pause(s_home_timer);
}

static void home_on_show(void)
{
    if (s_home_timer) lv_timer_resume(s_home_timer);
}

/* ------------------------------------------------------------------ */
/* 一级页面表（UI 跟踪 §1 顺序;2026-12-03 两改:闹钟迁入设置页 U7 → 8 页;
 * 同日 U6 取消夜灯页（改 BOOT 键长按触发小夜灯）→ 7 页。占位页随 U8~U11 逐页替换） */
/* ------------------------------------------------------------------ */
static lv_obj_t *ph_weather(void)  { return app_ui_nav_placeholder("天气",  LV_SYMBOL_GPS); }
static lv_obj_t *ph_reminders(void){ return app_ui_nav_placeholder("提醒",   LV_SYMBOL_LIST); }
static lv_obj_t *ph_sound(void)    { return app_ui_nav_placeholder("声音",   LV_SYMBOL_AUDIO); }
static lv_obj_t *ph_photos(void)   { return app_ui_nav_placeholder("相册",   LV_SYMBOL_IMAGE); }

/* 主页样式三件套表（U12 夜间模式整套切换;当前挂日间 v2,v1 保持编译引用不删） */
#define HOME_STYLE_DAY     0
#define HOME_STYLE_NIGHT   1   /* v1 深色版（S2.4） */
typedef struct {
    lv_obj_t *(*create)(void);
    void (*on_show)(void);
    void (*on_hide)(void);
} home_style_t;
static const home_style_t k_home_styles[] = {
    [HOME_STYLE_DAY]   = { home_v2_create, home_v2_on_show, home_v2_on_hide },
    [HOME_STYLE_NIGHT] = { home_create, home_on_show, home_on_hide },
};

static const ui_page_def_t k_pages[UI_PAGE_COUNT] = {
    { .name = "主页",  .create = k_home_styles[HOME_STYLE_DAY].create,
      .on_show = k_home_styles[HOME_STYLE_DAY].on_show,
      .on_hide = k_home_styles[HOME_STYLE_DAY].on_hide },
    { .name = "天气",  .create = ph_weather },
    { .name = "沙漏",  .create = ui_hourglass_create, .on_show = ui_hourglass_on_show, .on_hide = ui_hourglass_on_hide },   /* 2026-12-03 闹钟迁入设置后升为第 3 页,UI_PAGE_IDX_HOURGLASS 同步 */
    { .name = "声音",  .create = ph_sound },
    { .name = "相册",  .create = ph_photos },
    { .name = "提醒",  .create = ph_reminders },
    { .name = "设置",  .create = ui_settings_create, .on_show = ui_settings_on_show },   /* U7:闹钟面板在内,新建闹钟为二级页;夜灯页已取消（U6 按键触发） */
};

esp_err_t app_ui_init(void)
{
    show_boot_logo();
    app_ui_nav_init(k_pages, UI_PAGE_COUNT);   /* 建 7 页+页点+手势,瞬时进主页 */
    nightlight_layer_create();                  /* 小夜灯白层:先于横幅建,横幅在其上 */
    banner_create_top();                        /* 响铃横幅挂 top layer + 常驻 1s 轮询 timer */

    app_event_subscribe(LL_EV_BATTERY_STATE, on_battery, NULL);
    app_event_subscribe(LL_EV_ORIENTATION, on_orientation, NULL);
    app_event_subscribe(LL_EV_ALARM_FIRED, on_alarm_fired, NULL);
    app_event_subscribe(LL_EV_ALARM_CHANGED, on_alarm_changed, NULL);
    app_event_subscribe(LL_EV_NET_STATE, on_net_state, NULL);
    app_event_subscribe(LL_EV_NIGHTLIGHT_STATE, on_nightlight, NULL);

    /* 初值同步（2026-11-26 真机踩坑）:WiFi 可能在界面建好前就已连上（开机日志
     * got ip 3.3s / UI ready 5.3s）,那次 NET_STATE 无人订阅即丢失,s_wifi_ok 永远
     * 停在 false——时钟卡叹号滑走再滑回也不消失。订阅后立即查一次当前状态补上。 */
    /* 本函数由 main 持 LVGL 锁调用（main.c: bsp_lcd_lock(-1) → app_ui_init）,不可再拿
     * 同一把锁——bsp_lcd_lock 不可重入,自己等自己 200ms 超时后静默跳过
     * （2026-11-26 首版修复栽在此处:日志打了 connected,初值却没写进去） */
    const bool net0 = app_net_is_connected();
    home_cards_set_net(net0, false);
    ESP_LOGI(TAG, "net state init -> %s", net0 ? "connected" : "disconnected");

    /* LVGL 内存水位（2026-12-04 起 lv_malloc 走 PSRAM,见 bsp_lcd/lv_mem_psram.c;此处是 PSRAM 堆整体:
     * 含绘制缓冲/LVGL 任务栈等,不是 LVGL 独占） */
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    ESP_LOGI(TAG, "UI ready: home v2(3-col) + swipe nav (%d pages); lvgl pool free %u/%u, max block %u",
             UI_PAGE_COUNT, (unsigned)mon.free_size, (unsigned)mon.total_size,
             (unsigned)mon.free_biggest_size);
    return ESP_OK;
}
