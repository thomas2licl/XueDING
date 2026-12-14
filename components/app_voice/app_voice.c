/* app_voice — 离线语音服务（2026-12-14 先实体化配置与 NVS 持久化;识别/TTS 链路待 S4）
 *
 * 存储:NVS namespace "ll" 键 "voice",1 字节 blob {sens}（0=低/1=中/2=高,默认中）,
 * 经 app_storage 统一读写（异步写、值没变不写,与显示/音量口径一致）。
 * 后续 S4 扩语速/音色等字段直接追加在 voice_cfg_t 末尾即可。 */

#include <string.h>

#include "esp_log.h"

#include "app_storage.h"
#include "app_voice.h"

static const char *TAG = "app_voice";

#define NVS_NS          "ll"
#define NVS_KEY_VOICE   "voice"

typedef struct {
    uint8_t sens;   /* ll_voice_sens_t: 0=低 1=中 2=高 */
} voice_cfg_t;

static voice_cfg_t s_cfg = { APP_VOICE_SENS_DEFAULT };
static voice_cfg_t s_saved = { APP_VOICE_SENS_DEFAULT };

static const char *sens_name(ll_voice_sens_t s)
{
    switch (s) {
    case LL_VOICE_SENS_LOW:  return "low";
    case LL_VOICE_SENS_MID:  return "mid";
    case LL_VOICE_SENS_HIGH: return "high";
    default:                 return "?";
    }
}

static void cfg_load(void)
{
    voice_cfg_t t;
    size_t len = sizeof(t);
    if (app_storage_nvs_get_blob(NVS_NS, NVS_KEY_VOICE, &t, &len) == ESP_OK && len == sizeof(t)) {
        if (t.sens <= LL_VOICE_SENS_HIGH) s_cfg = t;
    }
    s_saved = s_cfg;
}

esp_err_t app_voice_init(void)
{
    cfg_load();
    ESP_LOGI(TAG, "voice cfg ready: sens=%s (S4 recognition pending)",
             sens_name((ll_voice_sens_t)s_cfg.sens));
    return ESP_OK;
}

ll_voice_sens_t app_voice_get_sensitivity(void)
{
    return (ll_voice_sens_t)s_cfg.sens;
}

esp_err_t app_voice_set_sensitivity(ll_voice_sens_t sens)
{
    if (sens > LL_VOICE_SENS_HIGH) return ESP_ERR_INVALID_ARG;
    s_cfg.sens = (uint8_t)sens;
    if (memcmp(&s_cfg, &s_saved, sizeof(s_cfg)) == 0) return ESP_OK;

    esp_err_t err = app_storage_nvs_set_blob_async(NVS_NS, NVS_KEY_VOICE, &s_cfg, sizeof(s_cfg));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save voice cfg failed: %s", esp_err_to_name(err));
        return err;
    }
    s_saved = s_cfg;
    ESP_LOGI(TAG, "voice sensitivity -> %s", sens_name(sens));
    return ESP_OK;
}
