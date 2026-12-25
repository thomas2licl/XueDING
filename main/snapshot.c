/* snapshot — 开发工具:把屏幕当前这一帧经串口吐出来,电脑上转成 PNG 看（2026-12-23）
 *
 * 为什么要有它:调界面版式时,"真机上看一眼"原先只能靠人描述;有了这个,改完自己截一张图就能核。
 * 拿到的是 LVGL 画完的整帧（显示缓冲里的内容,含 top layer 的页点 / 横幅）,和面板上显示的一致。
 *
 * 用法:
 *   1) 把下面 SNAP_PAGE 改成要截的页的页面 id（UI_PAGE_ID_*:主页 0 / 天气第 k 屏 1+k / 自定义槽位 k 5+k /
 *      沙漏 9 / 相册 10 / 提醒 11 / 设置 12;2026-12-25 起页数可变,按 id 不按序号;没排进去的页截不到）;
 *   2) 编译、烧录,开机 SNAP_DELAY_S 秒后自动切到那一页,再等 4 秒（让页点淡出）开始截;
 *   3) 截图期间持有 LVGL 锁、界面冻结,整帧 RGB565 按每行 90 字节 base64 写到串口,
 *      一帧约 219KB → 串口上实测约 28 秒;
 *   4) 电脑上抓日志,`python tools/snapshot/decode.py <抓到的txt> <out.png>` 转成图片。
 * 截完把 SNAP_PAGE 改回 -1 再提交——开着它会每次开机都切页、卡 28 秒。 */

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "bsp_lcd.h"
#include "app_ui_nav.h"

#include "snapshot.h"

/* ---- 截图固件开关:平时 -1（不编进去）;要截图时改成页面 id（UI_PAGE_ID_*）,截完改回 ---- */
#define SNAP_PAGE       (-1)
#define SNAP_DELAY_S    20              /* 开机多久后开始:留给联网和脚本取数 */
#define SNAP_SETTLE_MS  4000            /* 切页后等这么久再截:页点 3 秒淡出 */
#define SNAP_CHUNK      90              /* 每行 90 字节 → base64 正好 120 字符 */

#if SNAP_PAGE >= 0

static const char *TAG = "snapshot";

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void b64_enc(const uint8_t *src, size_t n, char *dst)
{
    size_t i, o = 0;

    for (i = 0; i < n; i += 3) {
        const uint32_t v = ((uint32_t)src[i] << 16) | ((i + 1 < n) ? ((uint32_t)src[i + 1] << 8) : 0) |
                           ((i + 2 < n) ? src[i + 2] : 0);
        dst[o++] = kB64[(v >> 18) & 63];
        dst[o++] = kB64[(v >> 12) & 63];
        dst[o++] = (i + 1 < n) ? kB64[(v >> 6) & 63] : '=';
        dst[o++] = (i + 2 < n) ? kB64[v & 63] : '=';
    }
    dst[o] = '\0';
}

static void snap_task(void *arg)
{
    lv_display_t *disp;
    lv_draw_buf_t *db;
    const uint8_t *px;
    size_t total, off;
    int seq = 0;

    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(SNAP_DELAY_S * 1000));
    if (!bsp_lcd_lock(-1)) {
        vTaskDelete(NULL);
        return;
    }
    app_ui_nav_goto_id(SNAP_PAGE, false);   /* 瞬时切到要截的页（无动画;没排进去的页不动） */
    bsp_lcd_unlock();
    vTaskDelay(pdMS_TO_TICKS(SNAP_SETTLE_MS));

    if (!bsp_lcd_lock(-1)) {
        vTaskDelete(NULL);
        return;
    }
    lv_refr_now(NULL);                      /* 整帧重画一遍,缓冲里就是当前画面 */
    disp = lv_display_get_default();
    db = lv_display_get_buf_active(disp);
    px = db->data;
    total = (size_t)db->header.stride * db->header.h;
    ESP_LOGI(TAG, "begin %dx%d stride %d cf %d, %u bytes", (int)db->header.w, (int)db->header.h,
             (int)db->header.stride, (int)db->header.cf, (unsigned)total);
    fflush(stdout);
    for (off = 0; off < total; off += SNAP_CHUNK) {
        char line[4 * ((SNAP_CHUNK + 2) / 3) + 1];

        b64_enc(px + off, (total - off < SNAP_CHUNK) ? total - off : SNAP_CHUNK, line);
        printf("SNAP %04d %s\n", seq++, line);
    }
    fflush(stdout);
    ESP_LOGI(TAG, "end (%d lines)", seq);

    app_ui_nav_goto_id(UI_PAGE_ID_HOME, false);   /* 切回主页 */
    bsp_lcd_unlock();
    vTaskDelete(NULL);
}

void app_snapshot_start(void)
{
    if (xTaskCreate(snap_task, "snapshot", 4096, NULL, 1, NULL) != pdPASS)
        ESP_LOGE(TAG, "task not created");
}

#else /* SNAP_PAGE < 0 */

void app_snapshot_start(void)
{
}

#endif
