/* LocalLife — 应用装配入口（架构 §3：main 只做初始化装配） */

#include <stdio.h>

#include "esp_log.h"

/* BSP 层 */
#include "i2c_bsp.h"
#include "bsp_exio.h"
#include "bsp_lcd.h"
#include "bsp_task.h"

/* 平台服务层 */
#include "app_event.h"
#include "app_storage.h"
#include "app_net.h"
#include "app_power.h"

/* 功能服务层 */
#include "app_clock.h"
#include "app_alarm.h"
#include "app_reminder.h"
#include "app_audio.h"
#include "app_voice.h"
#include "app_weather.h"
#include "app_album.h"
#include "app_scene.h"
#include "app_motion.h"
#include "app_timer.h"
#include "app_ui.h"
#include "app_js.h"
#include "app_web.h"

#include "snapshot.h"

static const char *TAG = "main";

/* ---- slow_tick 调度任务（2026-11-21 任务合并:clock/alarm/hourglass/power 四个
 * 1s/5s 轮询任务并为一个,省 ~9KB 任务栈给 WiFi esf 池;用户建议。
 * 2026-12-02 栈搬 PSRAM（省内部 RAM 3KB,进度 §6.9）:本任务及其调用的各 tick
 * 不得直接调 flash 驱动 API,存储一律经 app_storage）---- */
static bsp_task_psram_mem_t s_slow_tick_mem;

static void slow_tick_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1000));   /* 让各 init 完成 */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        app_clock_tick();
        app_alarm_tick();
        app_timer_tick();
        app_power_tick();
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "LocalLife boot");

    /* app_storage 必须是 app 层第一个创建的任务:storage_task 用 4KB 静态内部
     * RAM 栈,app_storage_init() 阻塞等待 NVS 与 LittleFS 初始化完成才返回
     * （2026-12-03 起含 FS 挂载,挂载失败仅 FS 接口降级,NVS 照常）;它不依赖
     * I2C/LCD/事件总线,可安全提前。#27 的 WiFi 抢内存约束复核见进度 §6.9 八。 */
    ESP_ERROR_CHECK(app_storage_init());
    /* 板级层：I2C 总线 → IO 扩展 → 显示（横屏 640×172 + 局部刷新） */
    touch_i2c_master_Init();
    ESP_ERROR_CHECK(bsp_exio_init());
    ESP_ERROR_CHECK(bsp_lcd_init());

    /* 平台服务层。app_net 仍须在堆碎裂前抢占 esp_wifi_init 的大块连续静态
     * 池（2026-11-21 内存挤压终版,见 PROJECT_MEMORY #27）。 */
    ESP_ERROR_CHECK(app_event_init());
    if (app_net_init() != ESP_OK) {
        ESP_LOGE(TAG, "app_net init failed, network degraded");
    }
    ESP_ERROR_CHECK(app_power_init());

    /* 功能服务层（app_weather/app_reminder/app_scene/app_album 为空壳;app_voice 仅配置持久化,识别待 S4） */
    ESP_ERROR_CHECK(app_clock_init());
    ESP_ERROR_CHECK(app_alarm_init());
    ESP_ERROR_CHECK(app_reminder_init());
    ESP_ERROR_CHECK(app_audio_init());
    ESP_ERROR_CHECK(app_voice_init());
    ESP_ERROR_CHECK(app_weather_init());
    ESP_ERROR_CHECK(app_album_init());
    ESP_ERROR_CHECK(app_scene_init());
    ESP_ERROR_CHECK(app_motion_init());
    ESP_ERROR_CHECK(app_timer_init());

    /* UI（持锁建整套界面：一级页 6~13 页——随地点库和自定义槽位变,2026-12-25 起 + 夜间层 / 小夜灯白层 / 响铃横幅） */
    if (bsp_lcd_lock(-1)) {
        app_ui_init();
        bsp_lcd_unlock();
    }

    bsp_task_create_psram_stack(slow_tick_task, "slow_tick", 3 * 1024, NULL, 2, &s_slow_tick_mem);

    /* JS 脚本运行时（接口见 设计/JS运行时与脚本接口.md;脚本缺失或出错只降级,不阻塞开机） */
    if (app_js_init() != ESP_OK) {
        ESP_LOGE(TAG, "app_js init failed, scripts disabled");
    }

    /* 板上网页服务"设备管理页":开机即起、常开,连上网后用主页 WiFi 卡上的 IP 访问
     * （设计见 设计/设备管理页设计.md）。起不来只打日志,不影响其它功能 */
    if (app_web_init() != ESP_OK) {
        ESP_LOGE(TAG, "app_web init failed, web admin disabled");
    }

    /* 开发工具:截图固件（默认关,开关在 snapshot.c 的 SNAP_PAGE） */
    app_snapshot_start();

    ESP_LOGI(TAG, "LocalLife running");
}
