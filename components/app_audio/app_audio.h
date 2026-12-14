#ifndef APP_AUDIO_H
#define APP_AUDIO_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* app_audio — 音频中枢（S3 第一版,2026-12-10:驱动调通 + 两档音量 + "嘀嘀"提示音） */

/* 音量档。两档各自保存、互不影响（2026-12-10 用户定:一条系统音量,一条闹钟音量）。
 * 倒计时结束走系统音量;闹钟响铃走闹钟音量;界面试听用所拖的那一档。 */
typedef enum {
    LL_AUDIO_SYS = 0,
    LL_AUDIO_ALARM,
} ll_audio_slot_t;

#define APP_AUDIO_VOL_MAX   100

/* 初始化:读音量、起播放任务、订阅闹钟/倒计时事件。
 * 驱动起不来（codec 无应答等）只告警、不返回错误——整机照常运行,只是没声音。 */
esp_err_t app_audio_init(void);

/* 播提示音:slot 决定用哪一档音量。
 *   loop=false 响一轮（"嘀嘀嘀 嘀嘀嘀",约 1.25s）自动停——倒计时结束用;
 *   loop=true  循环响到 app_audio_stop()——闹钟用。
 * 只入队立即返回,事件回调/界面回调里都能调;该档音量为 0 时不出声。 */
esp_err_t app_audio_beep(ll_audio_slot_t slot, bool loop);

/* 试听:同一档音量只响一声"嘀"——设置→声音面板拖滑条用（约 200ms 一次,连发是一声声不粘成一片） */
esp_err_t app_audio_preview(ll_audio_slot_t slot);

/* 停提示音:当前这一声"嘀"播完就收尾（≤100ms）,没有在响则无动作 */
esp_err_t app_audio_stop(void);

uint8_t app_audio_get_vol(ll_audio_slot_t slot);
/* 设音量并异步落盘（重启不丢）——松手时调;下一声"嘀"起就用新值。
 * 返回 ESP_OK = 已交给 storage_task（不代表已写完,结果由 storage_task 记日志） */
esp_err_t app_audio_set_vol(ll_audio_slot_t slot, uint8_t vol);
/* 只改内存值、不落盘:拖动过程中每一步都调,试听和正在响的闹钟立刻按新音量走。
 * 松手仍要调 app_audio_set_vol 落盘（值没变就不必调,免得白写 flash） */
void app_audio_set_vol_live(ll_audio_slot_t slot, uint8_t vol);

#ifdef __cplusplus
}
#endif

#endif /* APP_AUDIO_H */
