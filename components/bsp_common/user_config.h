#ifndef USER_CONFIG_H
#define USER_CONFIG_H

/* LocalLife 公共板级配置（微雪 ESP32-S3-Touch-LCD-3.49-V2）
 * 自厂商例程 main/user_config.h 迁入 bsp_common，供各 bsp/组件共享 */

/* SPI host */
#define LCD_HOST SPI3_HOST

/* I2C 总线0：外设（TCA9554 / PCF85063 / QMI8658） */
#define ESP_SCL_NUM (GPIO_NUM_48)
#define ESP_SDA_NUM (GPIO_NUM_47)

/* I2C 总线1：触摸 */
#define Touch_SCL_NUM (GPIO_NUM_18)
#define Touch_SDA_NUM (GPIO_NUM_17)

/* 显示：面板原生 172(H) x 640(V) 竖条
 * tile 旋转块高:中转缓冲已移 PSRAM(2026-11-21),大小不再挤内部 RAM——
 * 恢复 64 行(单块 22KB,块数少效率高) */
#define LCD_TILE_BLOCK_H               64
#define EXAMPLE_LCD_H_RES              172
#define EXAMPLE_LCD_V_RES              640
#define LVGL_DMA_BUFF_LEN    (EXAMPLE_LCD_H_RES * LCD_TILE_BLOCK_H * 2)
#define LVGL_SPIRAM_BUFF_LEN (EXAMPLE_LCD_H_RES * EXAMPLE_LCD_V_RES * 2)

/* 软件旋转开关（S1.2 起横屏为默认形态，此宏保留兼容厂商逻辑） */
#define USER_DISP_ROT_90    1
#define USER_DISP_ROT_NONO  0
#define Rotated USER_DISP_ROT_NONO

/* 背光循环测试（0=关闭） */
#define Backlight_Testing 0

/* 显示引脚 */
#define EXAMPLE_PIN_NUM_LCD_CS            (GPIO_NUM_9)
#define EXAMPLE_PIN_NUM_LCD_PCLK          (GPIO_NUM_10)
#define EXAMPLE_PIN_NUM_LCD_DATA0         (GPIO_NUM_11)
#define EXAMPLE_PIN_NUM_LCD_DATA1         (GPIO_NUM_12)
#define EXAMPLE_PIN_NUM_LCD_DATA2         (GPIO_NUM_13)
#define EXAMPLE_PIN_NUM_LCD_DATA3         (GPIO_NUM_14)
#define EXAMPLE_PIN_NUM_LCD_TE            (GPIO_NUM_21)
#define EXAMPLE_PIN_NUM_LCD_RST           (-1)
#define EXAMPLE_PIN_NUM_BK_LIGHT          (GPIO_NUM_42)

#define EXAMPLE_PIN_NUM_EXIO_INT          (GPIO_NUM_8)

/* 电源（原理图确认,2026-11-13）*/
#define PIN_VBAT_ADC      (GPIO_NUM_4)    /* VBAT→200K→GPIO4→100K→GND,分压 1/3,ADC1_CH3 */
#define PIN_KEY_PWR       (GPIO_NUM_16)   /* KEY1 电源键:按下拉低,硬件同时使能电池供电 MOS */
#define PIN_KEY_BOOT      (GPIO_NUM_0)    /* BOOT 键:板上唯一未用按键,运行期作普通输入(按下拉低,外部上拉);U6 小夜灯长按 2s 开关（2026-12-03 用户定,首试） */

/* 音频 I2S0（原理图 V2 + 例程 08_Audio_Test 的 board_cfg "S3_LCD_3_49" 交叉核实,2026-12-10 S3）
 * 与本项目其他引脚无冲突。网络名 I2S_DSDIN/DSOUT 是从 codec 侧命名的（"数据进 codec"= DAC 输入） */
#define PIN_I2S_MCLK      (GPIO_NUM_7)
#define PIN_I2S_BCLK      (GPIO_NUM_15)
#define PIN_I2S_WS        (GPIO_NUM_46)
#define PIN_I2S_DOUT      (GPIO_NUM_45)   /* S3 输出 → ES8311 DSDIN（DAC 数据输入） */
#define PIN_I2S_DIN       (GPIO_NUM_6)    /* ES7210/ES8311 数据输出 → S3（录音,语音阶段再接） */
/* 注:ETA6098 STAT 曾飞线 GPIO5 作充电检测,S1.6.6 起弃用（改电压沿检测纯软件推断）,飞线存量可不拆 */

/* TCA9554 IO 扩展器引脚 */
#define EXAMPLE_EXIO_PIN_TOUCH_INT        (1ULL << 0)
#define EXAMPLE_EXIO_PIN_BL_EN            (1ULL << 1)
#define EXAMPLE_EXIO_PIN_IMU_INT1         (1ULL << 2)
#define EXAMPLE_EXIO_PIN_IMU_INT2         (1ULL << 3)
#define EXAMPLE_EXIO_PIN_RTC_INT          (1ULL << 4)
#define EXAMPLE_EXIO_PIN_LCD_RST          (1ULL << 5)
#define EXAMPLE_EXIO_PIN_SYS_EN           (1ULL << 6)
#define EXAMPLE_EXIO_PIN_NS_MODE          (1ULL << 7)

/* 触摸 */
#define DISP_TOUCH_ADDR                   0x3B
#define EXAMPLE_PIN_NUM_TOUCH_RST         (-1)
#define EXAMPLE_PIN_NUM_TOUCH_INT         (-1)

/* WiFi STA:U8 配网（2026-12-04）起凭证由用户在"设置 → 网络"录入,存 NVS ll/wifi_cred,
 * 硬编码热点已删（没凭证不连）;此处只剩 NTP 服务器 */
#define WIFI_NTP_SRV                      "ntp.aliyun.com"

#endif
