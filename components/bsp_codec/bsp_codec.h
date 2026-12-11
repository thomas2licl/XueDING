#ifndef BSP_CODEC_H
#define BSP_CODEC_H

#include <stdbool.h>
#include "esp_err.h"
#include "esp_codec_dev.h"

#ifdef __cplusplus
extern "C" {
#endif

/* bsp_codec — 板载音频 codec 板级驱动（S3 第一版,2026-12-10;只做播放）
 *
 * 硬件链路（原理图 V2 + 例程 08_Audio_Test 交叉核实）:
 *   S3 I2S0 → ES8311 DAC（U8,I2C 地址 0x30）→ NS4150B 功放（U11）→ 喇叭
 *   I2S:mclk=GPIO7 bclk=GPIO15 lrck=GPIO46 dout=GPIO45（user_config.h PIN_I2S_*）
 *   录音 ES7210（U9,din=GPIO6）语音阶段再接,本期不注册。
 * 功放使能 = NS4150B 的 CTRL 脚 = TCA9554 PP7（NS_MODE 网络）,高电平工作——它不是普通 GPIO,
 *   esp_codec_dev 的 pa_pin 管不到（置 -1）,由本模块经 bsp_exio 开关。
 * I2C 控制走总线 0（与 RTC/IMU/IO 扩展器同总线,i2c_bsp 已建）:新 I2C 驱动自带总线锁,
 *   与 slow_tick 的 RTC 读、motion 的 IMU 轮询并发安全;地址 0x30 与现有器件不冲突。
 *
 * 实现取舍:不搬厂商 codec_board 组件（近 3000 行:多板型 cfg 解析/LCD/SD 卡;且其 codec_init.c
 *   无条件 include 旧 driver/i2c.h,IDF 5.5 已删该头文件,原样编译不过）,只照它的 init 流程
 *   写本板专用约 100 行。库 = espressif/esp_codec_dev 1.3.6（例程 08 锁定的版本）。
 * I2S 通道这里只创建+初始化、不 enable:esp_codec_dev_open 先按采样率/声道 reconfig（IDF 要求
 *   通道处于 ready 态）再 enable,close 时 disable——每次播放一轮开关传输。DMA 缓冲 init 时按单声道分定 8×480B ≈ 3.8KB 内部 RAM,常驻不释放（空闲只是不跑传输）。 */

/* 初始化:I2S0 发送通道 + ES8311 注册;要求 I2C 总线 0 与 TCA9554 已就绪（i2c_bsp/bsp_exio）。
 * 进来先把功放关掉;失败返回错误码,调用方（app_audio）降级运行不阻塞整机 */
esp_err_t bsp_codec_init(void);

/* 播放句柄（esp_codec_dev;未初始化或失败为 NULL） */
esp_codec_dev_handle_t bsp_codec_playback(void);

/* 每次 esp_codec_dev_open 之前调一次:先把 I2S 发送通道使能（送静音）。
 * 库的 open 固定"先 disable 再按采样率重配",通道若是关着的,驱动会打一条
 * "E i2s_common: the channel has not been enabled yet"——只是日志噪音、功能无碍,
 * 但每次出声都来一条,故由本函数提前使能来消掉 */
void bsp_codec_i2s_wake(void);

/* 功放使能（TCA9554 PP7,高有效）。开机关:bsp_exio_init 设为输出时即拉低,本模块 init 进来再关一次;
 * app_audio 每次出声前开、收尾后关——空闲不耗电。
 * 开关顺序有讲究（必须先功放后 codec）,依据见 app_audio.c 头注释"防爆音" */
void bsp_codec_pa_set(bool enable);

#ifdef __cplusplus
}
#endif

#endif /* BSP_CODEC_H */
