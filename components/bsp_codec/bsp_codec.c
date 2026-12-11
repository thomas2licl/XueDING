/* bsp_codec — 板载音频 codec 板级驱动（S3 第一版,2026-12-10;硬件链路/取舍见 bsp_codec.h 头注释） */

#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"

#include "bsp_codec.h"
#include "esp_codec_dev_defaults.h"    /* audio_codec_*_cfg_t + es8311_codec_new（板型专用,不外露） */
#include "user_config.h"
#include "bsp_exio.h"

static const char *TAG = "bsp_codec";

static i2s_chan_handle_t      s_tx = NULL;
static esp_codec_dev_handle_t s_play = NULL;

esp_err_t bsp_codec_init(void)
{
    if (s_play != NULL) return ESP_OK;

    /* 功放先关:下面任何一步失败,都不留下开着的功放（bsp_exio_init 开机时也已拉低） */
    bsp_codec_pa_set(false);

    /* I2C 总线 0 必须已由 i2c_bsp 建立（main.c 启动顺序:i2c_bsp → bsp_exio → … → app_audio） */
    i2c_master_bus_handle_t bus = NULL;
    esp_err_t err = i2c_master_get_bus_handle(0, &bus);
    if (err != ESP_OK || bus == NULL) {
        ESP_LOGE(TAG, "i2c bus0 not ready: %s", esp_err_to_name(err));
        return ESP_ERR_INVALID_STATE;
    }

    /* I2S0 发送通道:STD/16bit/单声道时隙,mclk 由 I2S 输出给 ES8311。
     * 不建接收通道——本期不录音,省一路内部 RAM 的 DMA 缓冲 */
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    /* auto_clear:缓冲送完由驱动清零——没供上数据时循环发的是静音,不会重放上一截 */
    chan_cfg.auto_clear = true;
    /* DMA 缓冲 8×240 帧 = 120ms（驱动默认 6 段 = 90ms）:别的任务写 flash 会把 CPU 暂停几十 ms
     * （NVS 页擦除更久）,供数余量多留一截防断音。单声道 16bit 每段 480B,共 3.8KB 内部 RAM
     * （比默认多约 1KB;DMA 缓冲只能放内部）,init 时一次分定、常驻（close 只停传输不释放） */
    chan_cfg.dma_desc_num = 8;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_tx, NULL), TAG, "i2s new tx");

    /* 按库 open 后的最终形态初始化:应用给单声道数据,esp_codec_dev_open 会把时隙设成
     * "单声道 + 左声道槽"（channel=1 时库内部改 channel=2、channel_mask=1）。这里先设成一样的,
     * DMA 缓冲一开始就按单声道分配;若按双声道初始化,首次出声前要多占一倍（约 7.5KB）,
     * 库首次 reconfig 时才释放重分配 */
    i2s_std_config_t std_cfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(16000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_SLOT_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = PIN_I2S_MCLK,
            .bclk = PIN_I2S_BCLK,
            .ws   = PIN_I2S_WS,
            .dout = PIN_I2S_DOUT,
            .din  = I2S_GPIO_UNUSED,    /* 录音脚留给 ES7210,语音阶段再开 */
        },
    };
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &std_cfg), TAG, "i2s init std");
    /* 这里不 enable:交给 esp_codec_dev_open（先 reconfig 后 enable,见头注释）。
     * 库的 open 每次都会先 disable 一次,所以调用方要在 open 前调 bsp_codec_i2s_wake()
     * 把通道先使能,否则驱动每次都打一条 "E ... the channel has not been enabled yet" */

    /* 数据接口（I2S）→ 控制接口（I2C 总线 0）→ GPIO 接口 → ES8311 → 播放设备 */
    audio_codec_i2s_cfg_t i2s_cfg = {
        .port = 0,
        .tx_handle = s_tx,
        .rx_handle = NULL,
    };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    audio_codec_i2c_cfg_t i2c_cfg = {
        .port = 0,
        .addr = ES8311_CODEC_DEFAULT_ADDR,     /* 0x30 */
        .bus_handle = bus,
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();

    /* 与例程 board_cfg "S3_LCD_3_49" 一致:pa_gain 6 = 功放硬件增益补偿（软件音量映射用）,
     * use_mclk = 由 I2S 提供 MCLK;pa_pin = -1（功放使能在 IO 扩展器上,见头注释） */
    es8311_codec_cfg_t es_cfg = {
        .codec_mode  = ESP_CODEC_DEV_WORK_MODE_DAC,
        .ctrl_if     = ctrl_if,
        .gpio_if     = gpio_if,
        .pa_pin      = -1,
        .master_mode = false,
        .use_mclk    = true,
        .hw_gain.pa_gain = 6,
    };
    const audio_codec_if_t *codec_if = es8311_codec_new(&es_cfg);
    if (data_if == NULL || ctrl_if == NULL || gpio_if == NULL || codec_if == NULL) {
        ESP_LOGE(TAG, "codec interface alloc failed");
        return ESP_ERR_NO_MEM;
    }

    esp_codec_dev_cfg_t dev_cfg = {
        .codec_if = codec_if,
        .data_if  = data_if,
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
    };
    s_play = esp_codec_dev_new(&dev_cfg);
    if (s_play == NULL) {
        ESP_LOGE(TAG, "esp_codec_dev_new failed");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "codec ready: I2S0 tx mclk %d bclk %d ws %d dout %d, ES8311 @0x%02X, PA via exio PP7",
             PIN_I2S_MCLK, PIN_I2S_BCLK, PIN_I2S_WS, PIN_I2S_DOUT, ES8311_CODEC_DEFAULT_ADDR);
    return ESP_OK;
}

esp_codec_dev_handle_t bsp_codec_playback(void)
{
    return s_play;
}

void bsp_codec_i2s_wake(void)
{
    /* 只在 open 之前调（通道处于关着的 ready 态）;已是使能态时本调用返回错误,不记日志 */
    if (s_tx != NULL) i2s_channel_enable(s_tx);
}

void bsp_codec_pa_set(bool enable)
{
    esp_err_t err = bsp_exio_set_ns_mode(enable ? 1 : 0);
    if (err != ESP_OK) ESP_LOGW(TAG, "PA %s failed: %s", enable ? "on" : "off", esp_err_to_name(err));
}
