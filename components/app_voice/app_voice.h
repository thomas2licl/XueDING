#ifndef APP_VOICE_H
#define APP_VOICE_H

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* app_voice — 离线语音服务（ESP-SR AFE→WakeNet→MultiNet + esp-tts 封装）
 * 2026-12-14 起先实体化语音灵敏度配置与 NVS 持久化（ll/voice,异步写、值没变不写）,
 * 供「设置 → 声音」面板调节、后续 S4 语音识别接入时直接读取;识别与 TTS 链路仍待 S4。 */

typedef enum {
    LL_VOICE_SENS_LOW = 0,
    LL_VOICE_SENS_MID = 1,
    LL_VOICE_SENS_HIGH = 2,
} ll_voice_sens_t;

#define APP_VOICE_SENS_DEFAULT  LL_VOICE_SENS_MID

esp_err_t app_voice_init(void);

ll_voice_sens_t app_voice_get_sensitivity(void);
/* 设语音灵敏度并异步落盘（NVS ll/voice,重启不丢）:与已提交值相同则不写 flash。
 * 返回 ESP_OK = 无需写或已交给 storage_task（落盘结果由 storage_task 记日志） */
esp_err_t app_voice_set_sensitivity(ll_voice_sens_t sens);

#ifdef __cplusplus
}
#endif

#endif /* APP_VOICE_H */
