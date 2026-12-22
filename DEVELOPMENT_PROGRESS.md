# 开发进度文档 — LocalLife 智能桌面生活终端

> 基准日期：2026-11-10
> 开发板：微雪 ESP32-S3-Touch-LCD-3.49-V2
> 代码基线：厂商官方例程 `ESP-IDF/10_LVGL_V9_Test`（已被 LocalLife 自研组件全面替换;厂商原始代码见仓库初始提交）
> 需求文档：`需求/需求文档.md`（LocalLife V1.6）

---

## 1. 项目概述

| 项 | 内容 |
|---|---|
| 项目目标 | LocalLife — 本地优先的智能桌面生活终端（智能时钟 / 天气助手 / 语音助手 / 提醒事项 / 声音中心 / 图片相册 / 氛围灯与夜间模式） |
| 硬件平台 | 微雪 ESP32-S3-Touch-LCD-3.49-V2（ESP32-S3R8，3.49" 172×640 触摸长条屏） |
| 软件框架 | ESP-IDF + LVGL V9 |
| 起点 | 厂商 LVGL V9 测试例程（已被 LocalLife 自研组件全面替换,诊断页/演示均已退役） |
| 代码库根 | `esp32-s3-touch-lcd-3.49-v2-master`（含 Arduino 例程、固件、原理图 `schematic/`） |
| 需求状态 | **V1.6**（功能范围+导航/闹钟档/沙漏等交互均已定稿;2026-12-14 修订（版本号不变）:①电源键短按手动进夜间后触摸退出改为照常 30s 再自动进,去掉原本次时段静音;②声音设置迁入「设置 → 声音」面板并新增语音灵敏（一级 7→6 页）;V1.6=两档音量 + 闹钟/倒计时提示音 + 声音页两根滑条（2026-12-10,当日为一级页）;V1.5=电源键短按进入夜间模式——手动进入、只有触摸能退（2026-12-08）;V1.4=夜间主题落地——夜间模式为覆盖在当前页面上的夜间页、只显示居中 160px 时间、开机 30s 后进入（2026-12-07）;V1.3=WiFi 配网;V1.2=小夜灯改 BOOT 键长按触发、取消夜灯页、一级 7 页;V1.1=显示设置面板——两档亮度独立可调、夜间时段整点可设;V1.0=闹钟管理迁入设置页、一级 9→8 页;实现细节随阶段细化,变更记录见需求文档尾部） |

### LocalLife 七大功能模块（详见需求文档）

1. **智能时钟** — 时间/日期/星期显示、闹钟（单次/每日/周一到五/周一到六 4 档）、贪睡、夜间时钟模式
2. **天气助手** — 和风天气、区县级地点管理、逐小时预报、通勤天气提醒、语音播报
3. **语音助手** — 离线唤醒词 + 固定命令词识别、离线中文 TTS（第一阶段不做自由对话）
4. **提醒事项** — 语音创建、精确到时分、周期性提醒、屏幕+语音通知
5. **声音中心** — 自然白噪音、助眠噪音、专注背景音、睡眠定时
6. **图片相册** — 蓝牙同步手机图片、轮播、桌面相框
7. **氛围灯与夜间模式** — 亮度调节、夜间主题页（覆盖层）、息屏定时、睡眠渐暗

**场景联动**：早晨模式、工作专注模式、睡眠模式。

**设计原则**：本地优先、离线可用、模块化、网络中断不影响时钟/闹钟/本地播放等核心功能。

### 代码库内可参考的官方例程（`ESP-IDF/` 目录）

| 例程 | 用途（对 LocalLife 项目的参考价值） |
|---|---|
| 01_ADC_Test | ADC 采集 |
| 02_I2C_PCF85063 | 板载 RTC（时钟掉电走时基准）★★ |
| 03_I2C_QMI8658 | 板载 IMU（翻转亮屏等交互可参考） |
| 04_SD_Card | SD 卡（音频文件、图片存储）★★ |
| 05_WIFI_AP / 06_WIFI_STA | WiFi（和风天气 API 联网）★★ |
| 07_BATT_PWR_Test | 电池电量 |
| 08_Audio_Test | 音频输出（白噪音/TTS 播放）★★ |
| 09_LVGL_V8_Test / **10_LVGL_V9_Test** | 显示（本项目基线） |
| 11_FactoryProgram | 出厂程序 |

---

## 2. 环境与依赖（以 `dependencies.lock` 为准）

| 组件 | 版本 |
|---|---|
| ESP-IDF | 5.5.4（target: esp32s3） |
| lvgl/lvgl | 9.5.0（组件管理器，public 依赖） |
| espressif/esp_lcd_axs15231b | 1.0.1~1 |
| espressif/esp_io_expander_tca9554 | 2.0.3 |
| espressif/esp_lcd_touch | 1.2.1 |
| joltwallet/littlefs | 1.23.4（manifest 写 ^1.23.1;2026-12-03 加,storage 分区 /store 挂载,进度 §6.9 十四） |
| espressif/esp_codec_dev | 1.3.6（manifest 写 ==1.3.6;2026-12-10 加,S3 音频:codec 设备层库,例程 08 锁定的版本;进度 §6.9 十八） |
| espressif/quickjs-ng | 0.14.0（manifest 写 ^0.14.0;**2026-12-22 加,JS 引擎,已选定**:乐鑫官方 esp-iot-solution 维护的 QuickJS-NG 移植,MIT + Apache-2.0,要求 IDF ≥5.4,完整现代 JS;与 `makgordon/esp-mquickjs` 同批三步验证后用户拍板选它,落选的那个依赖与 managed 组件已删,过程与数据见进度 §6.9 十九） |
| espressif/esp_io_expander | 1.2.1（间接依赖:tca9554 的基础库） |
| espressif/cmake_utilities | 0.5.3（间接依赖:axs15231b 的构建工具库） |

（表里前几行是 `idf_component.yml` 的直接依赖,后两行是它们带进来的间接依赖;版本号一律取 `dependencies.lock` 锁定的值,括号里注明 manifest 写的约束。2026-12-22 收工自查补齐。）

**依赖管理策略（2026-11-10 起）：** `managed_components/` 全量入库（vendor 化，约 183MB、约 5000 个文件——已跟踪 4903 + 2026-12-10 新增的 `espressif__esp_codec_dev` 89 个 + 2026-12-22 新增的 JS 引擎 `espressif__quickjs-ng` 约 2.8MB;另:组件管理器用 git 源拉的包会带嵌套 `.git`,入库前必须删,PROJECT_MEMORY #100），
clone 后**无需联网即可构建**；对 LVGL 的二次开发（改 demo、裁剪）直接改该目录，git 可追踪 diff。
升级依赖用 `idf.py update-dependencies`，会产生大 diff，属预期。

`sdkconfig.defaults` 要点：16MB Flash、Octal PSRAM 80MHz、自定义分区表（factory 8M + storage 3M LittleFS @0xC10000,2026-12-03）、
`CONFIG_LV_OS_FREERTOS=y`、开启 Montserrat 12/16/24/48 字体、benchmark/stress/music demos；**`CONFIG_LV_USE_CUSTOM_MALLOC=y`（LVGL 对象内存走 PSRAM,2026-12-04 U8,§6.9 十五）**；LVGL 软件绘制颜色格式只留 RGB565/ARGB8888/RGB565A8/A8（关 7 个,2026-12-01,§6.9 四）；**codec 支持只开 `CONFIG_CODEC_ES8311_SUPPORT`**（库 Kconfig 共 12 个 codec 开关、默认开 10 种（ZL38063/CJC8910 默认关）,本工程只留 ES8311,2026-12-10）。

> 注：引入离线语音识别（ESP-SR）、中文 TTS 后，分区表与 PSRAM 分配需重新评估。

### 本机构建环境（EIM 安装，2026-11-10 验证）

| 项 | 路径 |
|---|---|
| ESP-IDF 本体 | `E:\espressif\.espressif\v5.5.4\esp-idf` |
| 工具链 / Python venv | `C:\Espressif\tools` |
| 激活脚本（PowerShell） | `. C:\Espressif\tools\Microsoft.v5.5.4.PowerShell_profile.ps1` |

构建流程：PowerShell 激活 → `idf.py build`；烧录：`idf.py -p COM<x> flash monitor`。
注意：从 Git Bash 调 PowerShell 跑 idf.py 会因 MSYSTEM 变量被拒（"MSys/Mingw no longer supported"）——**可解（2026-11-19 实测）**：Git Bash 一条龙命令
`powershell -NoProfile -ExecutionPolicy Bypass -Command "Remove-Item Env:MSYSTEM; . 'C:\Espressif\tools\Microsoft.v5.5.4.PowerShell_profile.ps1'; Set-Location <项目目录>; idf.py build"`
（Bypass 过执行策略 + Remove-Item Env:MSYSTEM 过环境检查;`env -u MSYSTEM` 对该变量无效）。
另：**烧录偶发 "Could not open COM4, port busy"**（无占用进程,原因未查,2026-11-19 出现 3 次）——直接重试即过,勿排查。
COM 口：本板 USB 直连 S3 的 USB-Serial-JTAG（GPIO19/20,无桥接芯片）——日志+烧录+JTAG 三合一,任意串口终端（PuTTY 等）可直看日志,详见 §6.6 档案。
**当前串口 COM9**（2026-11-25 换板后;旧板为 COM4。**机器上另有一台 Espressif 设备占着别的串口号——不是本板**:2026-12-22 实测为 COM5（`VID_303A&PID_1001`,名字同样叫"USB 串行设备",`GetPortNames()` 当时只列出它一个）;用户指正 COM5 是别的设备、本板是 COM9。**认板子以 COM9 为准**,别因为"当前只看得到一个 Espressif 口"就往它烧）——烧录 `idf.py -p COM9 flash`;非交互抓日志可用 PowerShell `System.IO.Ports.SerialPort` 打开 COM9 读 N 秒（app 日志在该口可见）;打开串口不会使板子复位;要看开机日志须手动复位（串口 RTS 置位 200ms 再放开）,且复位后 USB 重新枚举,头 1~2 秒的日志会丢,关键读数应延后转存打印（2026-11-27/28 实测）。
**git push/fetch 直连 github.com 443 超时**（2026-11-25）：git 不读 Windows 系统代理——push 加 `-c http.proxy=http://127.0.0.1:7897`（系统代理端口,仅本次命令生效,未写入 git 配置）;**仅加代理仍会 `schannel: failed to receive handshake`（2026-12-01,git 默认 Windows SSL 后端与代理 TLS 隧道握手不兼容）→ 再加 `-c http.sslBackend=openssl`**:`git -c http.sslBackend=openssl -c http.proxy=http://127.0.0.1:7897 push origin master`（PROJECT_MEMORY #32/#45）。
抓日志命令坑（2026-12-07,PROJECT_MEMORY #77）:PowerShell 里 `*> 文件` 的相对路径按 PowerShell 自己的 cwd 解析,bash 的 `cd` 会跨命令残留 → 日志可能写去别的目录;一律先 `Set-Location` 或写绝对路径,**读日志先核文件 mtime 与 `App version` 行**。
**抓日志现成脚本（2026-12-22）**：`tools/serial_capture.ps1`——打开 COM9 读 N 秒落到文件;不碰 DTR/RTS 所以不复位板子;按 UTF-8 解码,中文日志不再是问号。Git Bash 里 `powershell -NoProfile -ExecutionPolicy Bypass -File tools\serial_capture.ps1 -Seconds 30 -Out build\cap.txt`（`-Out` 相对路径按当前目录算）。**只复位不重烧**（2026-12-22,PROJECT_MEMORY #107）：IDF 5.5 带的 esptool 是 v5,没有 `chip-id`;用 `esptool.py --chip esp32s3 -p COM9 --before default_reset --after hard_reset run`（先进 bootloader 再硬复位,不擦不写;抓日志占着串口时要先停）。另:在 Git Bash 里拼 PowerShell 命令时 `$_`、`$变量` 会先被 bash 展开（2026-12-22 `ForEach-Object { $_.Line }` 到 PowerShell 成了 `extglob.Line`）——筛日志别写在命令里,落盘后用 Grep 查。

---

## 3. 硬件资源与引脚（摘自 `components/bsp_common/user_config.h`，S1.1 自 `main/` 移入）

### 显示
- 面板：**AXS15231B**，QSPI（SPI3_HOST，quad 模式，40 MHz），RGB565
- 原生分辨率：172(H) × 640(V)（竖屏长条）
- 引脚：CS=GPIO9，PCLK=GPIO10，DATA0~3=GPIO11~14，TE=GPIO21
- 复位/背光使能：经 TCA9554 IO 扩展器（LCD_RST=PP5，BL_EN=PP1）
- 背光调光：LEDC PWM，GPIO42（50 kHz，8 bit）→ 对应需求「屏幕亮度调节 / 夜间低亮度 / 渐暗」。**2026-12-03 真机标定（U12a.1）**：PWM 经 RC 进 AP3032 FB 脚（基准 0.6V）,**duty 0 = 最亮、255 = 灭**（反直觉）;可用区间 **30（最亮）~155（最暗可读）**,用户目视定稿;统一接口 `bsp_lcd_set_brightness(pct)` 映射（PROJECT_MEMORY #60）。U6 小夜灯已落地（走 PWM 极限 duty 0,刻意在 30~155 标定区间之外）;睡眠渐暗未做,接入时沿用 30~155 口径

### 触摸
- 独立 I2C 总线（I2C_NUM_1）：SDA=GPIO17，SCL=GPIO18，300 kHz
- 器件地址 0x3B，自定义协议（11 字节命令 `B5 AB A5 5A ...` 读 32 字节报文）
- 触摸中断经 TCA9554 PP0

### IO 扩展 / 传感器总线
- TCA9554 挂在 I2C_NUM_0：SDA=GPIO47，SCL=GPIO48
- TCA9554 引出：TOUCH_INT(PP0)、BL_EN(PP1)、IMU_INT1/2(PP2/3)、RTC_INT(PP4，可作闹钟中断)、LCD_RST(PP5)、SYS_EN(PP6)、NS_MODE(PP7)

### 板载其他器件（LocalLife 相关）
- RTC：PCF85063（I2C_NUM_0，走时/闹钟中断）
- IMU：QMI8658（I2C_NUM_0）
- 音频（2026-12-10 S3 接入并上板出声）：S3 I2S0 → **ES8311**（DAC，I2C_NUM_0 @0x30）→ **NS4150B** 功放 → 喇叭；I2S 引脚 `PIN_I2S_*`：mclk=GPIO7、bclk=GPIO15、ws=GPIO46、dout=GPIO45（原理图 V2 与例程 08 `board_cfg.txt` 交叉核实）；**功放使能 = TCA9554 PP7（NS_MODE），不是 GPIO**，由 `bsp_codec` 经 `bsp_exio_set_ns_mode()` 开关（开机由 `bsp_exio_init` 拉低、`bsp_codec_init` 进来再关一次;出声前开、收尾后关）
- 麦克风：**ES7210（ADC）← MIC1 + MIC2 双模拟麦**（2026-11-10 查原理图 `schematic/` + 例程 08 确认，详见 §6.1①；I2S 录音 din=GPIO6）——原"待确认/待办"已于当日销账

### 可配置开关（`user_config.h`）
- `Rotated`：**厂商遗留死开关，已无代码引用**（2026-12-08 grep 核实）。横屏旋转自 S1.2/S1.5 起由 app_motion 判定方向 → `bsp_lcd_set_rotation()` 运行时切 90°/270°，与此宏无关
- `Backlight_Testing`：厂商遗留死开关，测试任务 2026-11-21 已删（全工程零引用）

---

## 4. 代码结构

```
10_LVGL_V9_Test/                # git 仓库根（2026-11-10 初始化，进度随阶段提交）
├── CMakeLists.txt              # 工程入口；顶层全局 -include ll_lvgl_assert.h（LVGL 断言→abort,2026-12-07）
├── partitions.csv              # nvs 0x6000 / phy 0x1000 / factory 8M / storage 3M @0xC10000（LittleFS,2026-12-03）
├── sdkconfig.defaults          # 配置默认值（完整 sdkconfig 为生成物，已忽略）
├── dependencies.lock           # 组件管理器锁定版本
├── .gitignore / .gitattributes # 忽略 build/sdkconfig/.claude 等；行尾统一 LF
├── DEVELOPMENT_PROGRESS.md / PROJECT_MEMORY.md / UI设计开发跟踪.md   # 本文件 / 全局坑表 / UI 单一事实源
├── 需求/需求文档.md              # LocalLife V1.6 产品功能需求
├── 设计/软件架构设计.md          # 软件架构 V1.4（2026-12-22 加 app_js 与 js 任务;此前 V1.3 = S3 音频）
├── 设计/JS运行时与脚本接口.md     # JS 运行时 V0.2（2026-12-22）:线程模型与护栏 / 脚本加载 / console·sys·net·store·ui 原生接口 / 事件表 / 写法约束 / 待定项 / 实测记录
├── 设计/天气数据源选型.md          # 天气数据源调研 V1.0（2026-12-17;主用和风不变,备选建议待拍板）
├── XueDING_UI_640x172_PNGs/    # 设计稿 PNG + XueDING_UI交互设计文档.md（V1.13）
├── tools/                      # fonts/（字库生成脚本+README）/ nvs_scan.py / serial_capture.ps1（抓串口日志,不复位板子,2026-12-22）/ experiments/（存档实验代码:psram_stack_test.c、app_js_spike.c）/ AXS15231B 手册 PDF
├── 素材/                       # 开机图源图（boot_logo_2048x768.png / boot_logo_trimmed.png）
├── main/
│   ├── main.c                  # 只做启动装配：按序初始化各组件、建 slow_tick 任务（LVGL 移植层在 bsp_lcd,main.c 零 lv_ 调用）
│   ├── CMakeLists.txt
│   └── idf_component.yml       # 声明 lvgl/axs15231b/tca9554/littlefs/esp_codec_dev/quickjs-ng（JS 引擎,2026-12-22）依赖
├── components/                 # 自研组件 23 个 + 厂商遗留 2 个（2026-12-08 按实况重画;2026-12-10 加 bsp_codec;2026-12-22 加 app_js）
│   ├── bsp_common/             # user_config.h（引脚定义,S1.1 自 main/ 移入）、bsp_task（PSRAM 栈 helper）、ll_lvgl_assert.h
│   ├── bsp_lcd/                # 屏驱动 + LVGL 移植层（flush/软件旋转/触摸/背光 set_brightness）+ lv_mem_psram.c（LVGL 分配器走 PSRAM）
│   ├── bsp_exio/               # TCA9554 IO 扩展器（LCD_RST/BL_EN/SYS_EN/TOUCH_INT/NS_MODE 功放使能）
│   ├── bsp_codec/              # 板载 codec 板级驱动（I2S0 发送通道 + ES8311,库 esp_codec_dev 1.3.6;2026-12-10 S3）
│   ├── bsp_rtc/ bsp_imu/ bsp_power/   # PCF85063 / QMI8658 / 电量 ADC·KEY1·BOOT 键·SYS_EN
│   ├── i2c_bsp/ lcd_bl_pwm_bsp/       # 厂商遗留组件名未改（架构 §3 规划的 bsp_i2c/bsp_bl 改名未执行）
│   ├── app_event/ app_storage/ app_net/ app_power/ app_motion/   # 平台服务 + 电源 + 姿态（均已实体化）
│   ├── app_clock/ app_alarm/ app_timer/   # 时钟 / 闹钟 / 沙漏引擎（S2、U5 实体化）
│   ├── app_audio/              # 音频中枢（2026-12-10 S3 实体化:播放任务 + 请求队列、程序合成"嘀嘀"提示音、两档音量）
│   ├── app_voice/              # 离线语音（2026-12-14 先实体化灵敏度配置与 NVS ll/voice 持久化;识别/TTS 待 S4）
│   ├── app_reminder/ app_weather/ app_album/ app_scene/   # 空壳（各 13 行）,随阶段实体化
│   ├── app_ui/                 # LVGL 页面,组件内平铺文件（非子目录）：app_ui.c（主页 v2 装配/夜间层/白层/横幅）、
│       │                       #   app_ui_nav（横滑导航,6 页）、ui_home_cards、ui_page_hourglass、ui_page_alarms、
│       │                       #   ui_page_settings、ui_panel_display、ui_panel_network、ui_panel_sound（设置→声音面板,2026-12-14）、ui_style.h、boot_logo.c、fonts/
│   └── app_js/                 # JS 脚本运行时底座（2026-12-22,引擎 QuickJS-NG;契约见 设计/JS运行时与脚本接口.md）：app_js.c = 核心（js 任务 / 作业队列 / console、sys）+ app_js_ui.c（ui.* 入队→LVGL 任务按帧应用）+ app_js_net.c（net.fetch 异步取网页）+ app_js_store.c（store.*）+ scripts/main.js（内嵌默认脚本）;验证探针已归档 tools/experiments/app_js_spike.c
├── bootloader_components/my_boot_hooks/   # bootloader 钩子（IO42 拉高实验版）,花屏实验留存,见 §9.3
└── managed_components/         # 构建依赖 vendor 化全量入库（git 管理）
    ├── lvgl__lvgl/             # LVGL 9.5.0，含 demos/；二次开发改这里，diff 可追溯
    ├── espressif__*/           # axs15231b / esp_lcd_touch / tca9554 等 5 个组件 + esp_codec_dev（2026-12-10 加）+ quickjs-ng（2026-12-22 加,JS 引擎）,共 7 个
    └── joltwallet__littlefs/   # LittleFS（2026-12-03 加,storage 分区 /store 用）
```

> 工作区另有 `open_picture.jpg` 暂缓入库（用户待定）。

### bsp_lcd 显示管线（S1.7 定稿，对后续开发重要）

- **LVGL 逻辑横屏 640×172**：`lv_display_create(172, 640)` + `set_rotation(90/270)`，DIRECT **单**全帧 PSRAM 渲染缓冲（2026-11-20 定稿,原双缓冲 sync 漏拷根治,档案 §6.3）
- **开机启动时序（V0.7）**：LVGL 初始化前先向面板直发全屏黑色（物理坐标顺序刷,~50ms）→ 再点亮背光（防开机花屏）。**时间线**：无开机图时"纯黑亮起 → 0.2~0.5s（LVGL 首帧+组件装配）→ 直接主界面"（设计行为,无闪烁）；有开机图时"纯黑亮起 → 数百 ms 内开机图出现 → 停留 3s → 主界面"。开机图接口在 app_ui（`BOOT_LOGO_ENABLE`/`BOOT_LOGO_IMG`,素材 640×172 横屏/RGB565/小端 C 数组 ~214KB,经 LVGL 管线自动旋转+字节序处理;**当前 =1——用户实物素材 `boot_logo.c` 已于 2026-11-19 接入并定稿,不再改**）
- **驱动契约（硬约束）**：AXS15231B QSPI 的 `draw_bitmap` 只支持"从 y=0 起、块间连续的顺序流式写"（RASET 实测无效、y>0 为 0x3C 续写）——任意脏区直写会花屏。驱动源码已加注释
- **flush 前缀刷**：从物理块 0 顺序刷到**最深块（2026-11-20 起两方向统一全量 10 块,消除 270 短前缀行为不对称,§6.3）**；每块做 tile 旋转（16×16 转置，源行连续读、目标写 PSRAM 中转缓冲，顺带 RGB565 大端交换——绝不能原地改渲染缓冲,它是 LVGL 的渲染目标本体）；双缓冲乒乓（两块 22KB 中转缓冲 2026-11-21 起在 PSRAM;但 esp_lcd 发送时 SPI 驱动仍在内部 RAM 中转 22.5KB,见 §6.9），旋转与传输重叠。早期实测从整帧 PSRAM 旋转 148ms/帧 优化到 ~20ms/帧;**2026-11-28 实测每帧约 38ms**（每次都发全部 10 块）
- **触摸**：read_cb 供**物理面板坐标** `ph=(ty, 639-tx)`（四角实测标定，USB-左横拿恒成立），LVGL 的 `lv_display_rotate_point` 自动转逻辑坐标（`lv_indev.c:743`）
- **LVGL 集成要点**：屏上 perf monitor 已关（空载自刷新循环根源，性能观测用串口 `flush perf`）；screen 禁滚动；控件加 EVENT_BUBBLE
- **任务模型**：LVGL 任务固定 10ms 轮询（勿用 handler 返回值做睡眠——静态界面下会睡数百 ms 造成点击迟钝），锁互斥量，pinned core 0

---

## 5. 开发进度

| # | 阶段 | 状态 | 完成日期 | 备注 |
|---|------|------|----------|------|
| 1 | 例程解压、结构梳理 | ✅ 完成 | 2026-11-10 | 厂商原始代码，未做修改 |
| 2 | 本进度文档建立 | ✅ 完成 | 2026-11-10 | |
| 3 | LocalLife 需求文档 | ✅ 完成 | 2026-11-10 | `需求/需求文档.md`；V0.1 迭代至今 **V1.6**（2026-12-10 声音第一版;2026-12-08 电源键短按进入夜间模式;2026-12-07 夜间主题落地;2026-12-04 WiFi 配网;横屏+IMU/小夜灯/今昨对比+穿衣/电源电池/功耗+沙漏/开机体验/夜间模式/**横滑导航+闹钟 4 档**/**沙漏翻转+沙量定稿**/**闹钟管理迁入设置页、一级 9→8 页**/**显示设置面板——两档亮度独立可调+夜间时段整点可设**/**小夜灯改 BOOT 键长按触发、取消夜灯页、一级 7 页（2026-12-03）**） |
| 4 | 编译 + 烧录验证例程跑通 | ✅ 完成 | 2026-11-10 | 编译 + 烧录 + 屏显/触摸验证通过（widgets demo）；profile 页已个性化 |
| 5 | 软件架构设计（本地优先、模块化） | ✅ 完成 | 2026-11-10 | `设计/软件架构设计.md` 现 **V1.4**（随实现迭代：功耗/沙漏/横滑导航/U5 实装/三槽卡片/U8 配网+LVGL 对象内存迁 PSRAM/U12 夜间主题覆盖层+断言改 abort/U12b 电源键短按进夜间/S3 音频第一版/**JS 脚本运行时 `app_js`（2026-12-22）** 同步），调整按变更记录 |
| 6 | 关键技术预研 | 🔶 进行中 | | 2026-11-10 完成音频硬件/音频链路/ESP-SR/TTS 四项（结论见 §6.1），全部可行；2026-11-21 完成 **SNTP+WiFi STA**（临时硬编码热点,全链路通）;2026-12-04 **正式配网 U8 落地**,临时硬编码热点退役;2026-11-27 PSRAM 任务栈实验 ①②③ 通过（§6.8）;2026-11-28 内部 SRAM 摸底 + 省内存方案（§6.9）;2026-12-03 RASET 窗口实验六轮悬而未决、需逻辑分析仪才能推进（§6.9 十二）;**2026-12-22 JS 引擎选型三步验证完成**（QuickJS-NG,§6.9 十九）,正式运行时 `app_js` 第一版同日落地;剩余：和风天气 API、BLE 传图 |
| 7 | 智能时钟 + 闹钟（核心，离线可用） | ✅ 完成 | 2026-11-18 | S2 五项收官（S2.1~2.5）：PCF85063 驱动/app_clock/app_alarm(NVS)/主页 v1/**断电走时实测 ✓**;SNTP 对时归联网阶段;夜间时钟模式归 #13 |
| 8 | 声音中心（白噪音/助眠/专注） | 🔶 进行中 | | **2026-12-10 第一版落地（U10a）→ 2026-12-14 迁入「设置 → 声音」面板（U10b）**:音频驱动（`bsp_codec`）+ 两档音量 + "嘀嘀"提示音接闹钟/倒计时 + 设置→声音面板（系统/闹钟音量滑条 + 语音灵敏三档按钮）,原一级声音页移除（一级 7→6）,上板验收 ✓（§6.9 十八为 12-10 第一版记录;12-14 迁入见 §8 当日行与交互规范 4.11.3）;白噪音/音乐/动画未开始 |
| 9 | 天气助手（和风天气 + 通勤提醒） | ⬜ 未开始 | | 依赖 WiFi（**配网底座 U8 已落地 2026-12-04**,只差和风 API）;含地点管理与缓存策略 |
| 10 | 提醒事项（语音/触摸创建） | ⬜ 未开始 | | |
| 11 | 语音助手（唤醒词 + 命令词 + TTS 播报） | ⬜ 未开始 | | 依赖预研结论与**内部 RAM 腾挪**（§6.9 第①项已落地 2026-12-01:稳态余量 110KB/连续块 48KB,缺口已补平;第④项任务栈搬 PSRAM 第一步 2026-12-02 再 +8.2KB→113.9KB,§6.9 九;LVGL 主任务 2026-12-03 也搬入,最大连续块 94.5K,LittleFS 落地后稳态 128.1K,§6.9 十一/十四;语音引入时实测复核 I2S/栈占用）;与各模块联动 |
| 12 | 图片相册（同步 + 轮播） | ⬜ 未开始 | | BLE 手机端方案待定，可先 SD 卡导入 |
| 13 | 氛围灯与夜间模式、场景联动 | 🔶 进行中 | | **2026-12-03 夜间模式亮度/时段逻辑落地（U12a）+ 小夜灯按键触发落地（U6:BOOT 键长按 2s,整屏白+PWM 极限,夜灯页取消）**:两档亮度独立可调（实测 duty 30~155）、设置→显示面板、时段内无操作 30s 进入/触摸·关开关·时段外退出、`LL_EV_NIGHT_MODE` 已广播;**2026-12-07 夜间主题落地（U12）**:夜间模式=盖在当前页面上的整屏夜间页,只显示居中 160px 时间,触摸拿开原样恢复,开机 30s 后进入;**2026-12-08 电源键短按进入夜间模式（U12b;2026-12-14 修订）**:短按立即进入、不看开关/时段,手动进的只有触摸能退,退后若在时段内且开关启用则 30s 后照常自动进入（2026-12-14 去掉原本次时段静音规则）,短按/长按分界防误触;剩余:IMU 震动退出、早晨/专注/睡眠三场景 |
| 14 | **UI 框架与页面（U 系列,2026-11-19 新设）** | 🔶 进行中 | | 单一事实源 `UI设计开发跟踪.md`;已完成 U1 横滑导航/U2 中文字体/U3 主页三槽卡片(架构)/U4 闹钟页（含二级页机制;2026-12-03 迁入设置页面板）/U5 沙漏页（翻转启动+重来）;**U7 设置页 ✅ 2026-12-03:闹钟迁入设置,响铃横幅 top layer 全页面可见**;**U12a 显示面板 ✅ 2026-12-03:两档亮度/夜间开关/时段滚轮,拖动归属契约 `ui_gesture_owner_mark()`**;**U6 小夜灯 ✅ 2026-12-03:改 BOOT 键长按触发,夜灯页取消,一级 7 页**;U3a 进行中（时钟/倒计时/WiFi 卡已定稿,天气/提醒待设计）;**U8 配网 ✅ 2026-12-04:app_net 六态机+设置网络面板+密码键盘页+主页 WiFi 卡（顺带 LVGL 内存迁 PSRAM）**;**U12 夜间主题 ✅ 2026-12-07:top layer 整屏夜间页覆盖层,只放居中 160px 时间,事件挂/收+1s 自愈**;**U12b 电源键短按进夜间 ✅ 2026-12-08（2026-12-14 修订）:手动进入、只有触摸能退、退后重计 30s（时段内且开关开则自动再进）**;**U10a/U10b 声音设置 ✅ 2026-12-10 → 2026-12-14 迁入「设置 → 声音」面板（取代「语音」占位,一级 7→6 页）:系统/闹钟音量滑条 + 语音灵敏三档按钮**;剩 U3a（天气/提醒卡视觉）、U8 天气页、U9、U10 正式版（白噪音+动画）、U11、U13 |

> 状态图例：✅ 完成 · 🔶 进行中 · ⬜ 未开始 · ⏸ 搁置
>
> 排序说明：时钟/闹钟为平时主形态且完全离线，优先落地；音频链路是声音中心与 TTS 播报的共同前置，预研优先级高；天气依赖外网，靠后但仍属第一版核心体验。

### 阶段任务分解（细粒度执行追踪）

> **流程约定**：架构文档 §12 只做大阶段（S1/S2/…）设计定稿；每个大阶段开工前，其细粒度任务拆解（Sx.y）登记到本表并随执行回填状态与提交号——保证任何人在任何时点翻开本文档即可接手。

**S1 骨架阶段**（2026-11-13 **全部完成 7/7 🎉**；实际执行顺序 1→2→3→4→**7**→5→6，S1.7 因 S1.4 首烧暴露显示方向问题而提前介入）：

| # | 任务 | 状态 | 提交 |
|---|------|------|------|
| S1.1 | 拆分 main.c → bsp_common/bsp_exio/bsp_lcd，修复厂商遗留循环依赖 | ✅ | 1cef261 |
| S1.2 | 横屏 640×172 + ROTATION_90/270 双向软件旋转 | ✅ | 3e6d07f |
| S1.3 | DIRECT 局部刷新（后被 S1.7 证实与驱动顺序流写契约冲突，终版为前缀刷，档案见 §6.3） | ✅ | 3e6d07f / 0235815 |
| S1.4 | app_event 事件总线（20 事件）+ 13 个功能/平台组件空壳 + 横屏验证页装配 | ✅ | 60dadd0 |
| S1.5 | bsp_imu（QMI8658 纯 C 驱动）+ app_motion 方向自适应（轴映射实测标定：长边∥Y 轴，ay>0→90） | ✅ | 31c5113 |
| S1.6 | bsp_power：电池电量 ADC / 供电检测 / SYS_EN 自锁 / 电源键 + LL_EV_BATTERY_STATE 上总线 | ✅ 2026-11-13（电池到手恢复）：S1.6.1 bsp_power 驱动（VBAT ADC@GPIO4 分压 1/3、衰减 6dB、eFuse 校准;KEY1@GPIO16 长按 2s 关机）/ S1.6.2 可调电源九点标定（系数 1008,±12mV）/ S1.6.3 app_power（5s 采集+10 档查表+事件,开机 1s 首检;2026-12-11 复核:5s 分频从未生效,实际每秒采集,PROJECT_MEMORY #94）/ S1.6.4 电池模式实操验证 ✓ / S1.6.5 充电检测（初版 STAT 飞线,**S1.6.6 弃用改纯软件**）/ S1.6.6 充电检测改**电压沿检测**（2026-11-14,用户方案）：插 USB 瞬间充电电流抬升端电压 +0.1V 级、拔出瞬间回落、正常放电缓变（≤2mV/5s）——沿检测区分插拔事件,零硬件依赖;STAT 飞线（GPIO5）从代码移除（线上存量可不拆）;**不做 STAT 协同**（用户决策,单一路径纯软件推断） | 见下 |
| S1.7 | 烧录验证 + 方向/触摸校准（显示管线定稿：前缀刷 + tile 旋转 + 乒乓 DMA，~20ms/帧;2026-11-28 复测约 38ms/帧,§6.9） | ✅ | 0235815 |

> S1 收官遗留：①"断电后 RTC 走时"实测（风险⑮,不需电池——PCF85063 设时后拔电重连看走时）并入 S2 时钟阶段一并验证。

**S2 时钟阶段**（2026-11-18 开工；SNTP 对时归 S5,S2 时间源=RTC 本地）：

| # | 任务 | 状态 | 提交 |
|---|------|------|------|
| S2.1 | bsp_rtc：PCF85063 纯 C 驱动（I2C0@0x51,例程02 参考）：设时/读时（年月日时分秒+星期,BCD,Zeller 星期）+断电走时实测（**风险⑮ 消解：断电走时支持 ✓ 2026-11-18**）;RTC_INT(PP4) 暂轮询不接中断 | ✅ | 见提交 |
| S2.2 | app_clock：1s 读 RTC→缓存供 UI;RTC 有效性检测（OS 振荡器停止标志+合理性）;编译时刻（__DATE__/__TIME__）自动校时（临时,SNTP/S2.4 设时页接入后退役）;app_clock_sync_time 统一校时入口 | ✅ | 见提交 |
| S2.3 | app_alarm：NVS 存储(数组 blob,断电不丢)+单次/每日+weekday 去重触发→LL_EV_ALARM_FIRED→响铃状态(30s 无操作自停);app_storage 实体化(NVS init)。音频响铃 **2026-12-10 S3 接入**（app_audio 循环提示音,停铃发 `LL_EV_ALARM_STOPPED`）;编辑 UI 已由 U4 落地（新建二级页;编辑已有闹钟未做）;贪睡未做 | ✅ | 见提交 |
| S2.4 | UI 主页 v1：时间 48px 居中偏左（冒号每秒闪烁）+日期/星期/闹钟数 24px+电池图标（4 档+百分比+充电⚡+低电红,S1.6.6 钩子落地）+响铃横幅（停止 可点停,30s 自灭）（已被 U3 主页 v2 三槽卡片取代）;诊断页全部退役（ROT 按钮/§6.7 振荡 bug 随之消灭） | ✅ | 见提交 |
| S2.5 | 阶段验收：断网（纯电池）完整可用——推定通过（时钟走 RTC 不依赖 USB+S1.6 拔线自锁已验+触摸/IMU 均本地） | ✅ | 见提交 |

---

## 6. 待办 / 问题清单

### 6.1 技术预研结论（2026-11-10，语音与音频方向）

**① 板载音频硬件（来源：原理图 `schematic/` + 例程 08 `board_cfg.txt`）— 全齐备 ✅**

| 链路 | 器件 | 说明 |
|---|---|---|
| 播放 | ES8311（DAC）→ NS4150B（功放）→ 喇叭 | TTS 播报、白噪音输出 |
| 录音 | ES7210（ADC）← MIC1 + MIC2（双模拟麦） | 唤醒词/命令词输入；双麦可用 AFE 波束降噪 |

- I2S 引脚：mclk=GPIO7、bclk=15、ws=46、din=6（录音）、dout=45（播放）；codec 控制走 I2C 总线0（47/48，与 TCA9554 同总线）
- **结论：语音输入/输出硬件无缺口，离线语音识别（需求§3）具备硬前提**

**② 音频软件链路（例程 08_Audio_Test）— 官方已铺好，移植成本低 ✅**

- 架构：`espressif/esp_codec_dev ==1.3.6`（统一 codec 抽象）+ 微雪 `codec_board` 组件（解析 `board_cfg.txt`，板型 `S3_LCD_3_49`）+ `audio_bsp`
- 播放：`esp_codec_dev_write()`，24kHz/2ch/16bit 裸 PCM（例程用 `EMBED_FILES` 把 canon.pcm 嵌进固件）
- 录音：`esp_codec_dev_read()`，24kHz/2ch；音量 `esp_codec_dev_set_out_vol()`、录音增益 `set_in_gain()` 均有 API
- 移植到本工程：拷 `codec_board` + `audio_bsp` 两个组件，`idf_component.yml` 加 `espressif/esp_codec_dev` 依赖即可
- 白噪音资源：少量可 EMBED 嵌入；批量音频建议放 SD 卡（板载 TF 卡槽，见例程 04）
- **2026-12-10 实况更正**：上面"移植到本工程：拷 `codec_board` + `audio_bsp` 两个组件即可"**不成立**——厂商 `codec_board` 的 `codec_init.c` 无条件 include 旧 `driver/i2c.h`，IDF 5.5.4 已删该头文件，原样编译不过（且近 3000 行多板型解析）。实际做法：库 `espressif/esp_codec_dev ==1.3.6` 直接用，板级初始化自写 `bsp_codec`（约 120 行）；另，功放使能在 TCA9554 PP7 而不是 GPIO，库的 `pa_pin` 管不到（PROJECT_MEMORY #83/#84）。例程用 TDM 时隙 24kHz/2ch，本工程用 STD 时隙 16kHz/单声道，上板出声正常

**③ ESP-SR 离线语音识别 — 可行 ✅（需 PSRAM，本板 8MB Octal 满足；另需内部 RAM 约 65~78KB，2026-11-27 查证时内部余量不够，见下；2026-12-01 补：缺口已由 §6.9 第①项补平，见本节末尾补注与 §6.9 四）**

- 流水线：AFE（AEC 回声消除/降噪/双麦波束）→ WakeNet（唤醒）→ MultiNet（命令词）
- MultiNet 原生支持**中文拼音命令词**，最多 200 条，运行时可增删改 → 覆盖需求"查询时间/天气、控制音乐、设闹钟"等固定命令
- 资源占用（官方 benchmark；2026-11-27 复查更正:原记"MultiNet5 Q8 ≈ 16KB RAM + 2310KB Flash、WakeNet ≈ 180KB 内存"与现行官方文档不符,2310KB 在官方表里是 PSRAM）:MultiNet5 ≈ 内部 RAM 16KB + PSRAM 2310KB（MultiNet7:18KB + 2920KB）;AFE 链（回声消除+VAD+唤醒词 WakeNet9,单麦克风+1 路参考）内部 RAM 49~60KB + PSRAM 740~776KB。**合计内部 RAM 约 65~78KB**（不含 I2S 缓冲与任务栈）,而当前内部 RAM 只剩约 11~16KB——PSRAM 够、内部 RAM 不够,语音上板前须先腾。数字取自官方文档 master,引入时以所选版本为准。**2026-12-01 补（省内存①落地后）**:上文"当前内部 RAM 只剩约 11~16KB、语音上板前须先腾"系 2026-11-27 查证时的状态;进度 §6.9 第①项关掉 7 个用不到的 LVGL 颜色格式后,稳态内部余量 15.3K→110.4K、最大连续块 48KB,**65~78KB 缺口已补平**（余约 33KB 给 I2S DMA 缓冲与语音任务栈）,验收记录见 §6.9 四;2026-12-02 任务栈搬 PSRAM 第一步再 +8.2KB,稳态 113.9KB（§6.9 九）;引入语音时以所选版本实测占用复核
- **版本坑：esp-sr 1.3.3 有命令词 bug，须用 ≥1.4.2**
- 唤醒词：官方免费词（如 "Hi,乐鑫"）直接可用；完全自定义需乐鑫生成（收费），第一阶段用免费词
- 参考：[ESP-SR 命令词文档](https://docs.espressif.com/projects/esp-sr/zh_CN/latest/esp32s3/speech_command_recognition/README.html)、[官方 Benchmark](https://docs.espressif.com/projects/esp-sr/zh_CN/latest/esp32s3/benchmark/README.html)、[乐鑫语音方案页](https://www.espressif.com/zh-hans/solutions/audio-solutions/esp-skainet/overview)

**④ 离线中文 TTS — 可行 ✅（乐鑫 esp-tts，集成在 esp-sr 内）**

- 中文 UTF-8 文本输入，流式合成（`esp_tts_stream_synthesize()`），本地完成不依赖网络
- 模型编进固件，约 **1.5~7MB**；默认音色（如 Yoon），**语速 0~9 档可调**（需求"语速/音量可调"初步满足，音量走播放通道）
- 音色自然度待实测；替代方案：第三方 LingTTS（神经网络，更自然但更大）
- 参考：[ESP-SR TTS 文档](https://docs.espressif.com/projects/esp-sr/zh_CN/latest/esp32s3/speech_synthesis/readme.html)

**⑤ 综合评估（Flash 预算与风险）**

- 当前 app 0.8MB + MultiNet5 Q8 2.3MB + WakeNet ~0.2MB + TTS 2~7MB + 白噪音资源 ≈ **6~10MB** → factory 分区需从 8MB 扩到 **10~12MB**（16MB Flash 总量充足，改 `partitions.csv` 即可，架构阶段处理；2026-12-10 更正：app 已约 2.95MB，原预算须重算）
- 风险点：ESP-SR AFE 与 esp_codec_dev 的采样率/格式对接（集成时验证）；TTS 音色效果需真机试听；自定义唤醒词收费（先用免费词规避）
- **总体结论：语音全链路（双麦拾音→唤醒→命令词→TTS 播报）硬件软件均可行，无阻碍项，可进入软件架构设计（#5）**

> 剩余预研项（不阻塞架构设计，可并行/延后）：和风天气 API 接口验证、BLE 图片同步方案。（~~SNTP+PCF85063 时间策略~~ 2026-11-21 ✓ 已完成——临时硬编码热点+SNTP 对时全链路通;正式配网 2026-12-04 U8 ✓,硬编码热点已删）

### 6.2 待办清单

**环境与基线**
- [x] 确认本机 ESP-IDF 版本与例程要求（5.5.4）一致，完成首次 `idf.py build`（2026-11-10）
- [x] 烧录验证通过：`idf.py -p COM<x> flash monitor`，widgets demo 屏显/触摸正常（2026-11-10）

**技术选型（预研项）**
- [x] 麦克风硬件确认：ES7210 + 双模拟 MIC（2026-11-10，见 §6.1①）
- [x] 音频链路：ES8311+NS4150B 播放；esp_codec_dev 方案移植成本低；白噪音少量 EMBED / 批量走 SD 卡（见 §6.1②）——**播放链路 2026-12-10 已实装上板（§6.9 十八）**;白噪音资源未做
- [x] 离线语音识别：ESP-SR（WakeNet+MultiNet5 Q8），需 ≥1.4.2、需 PSRAM ✅（见 §6.1③）
- [x] 离线中文 TTS：乐鑫 esp-tts，中文流式合成、语速 0~9 档 ✅（见 §6.1④）
- [ ] 和风天气 API：账号申请、区县级天气接口验证、离线缓存策略（**数据源调研 2026-12-17 完成**,各家额度/字段对比与本机直连实测见 `设计/天气数据源选型.md`;结论=主用和风不变,建议高德做运行兜底、Open-Meteo 做开发期先行,**备选取舍待拍板**;板上连通性 / 耗时:**Open-Meteo 已于 2026-12-22 在板上经 JS 运行时实测——HTTPS 可达、一次 5~7 秒**（接口文档 §8）;和风 / 高德没有 key,仍未上板）
- [ ] BLE 图片同步方案：手机端 App 依赖较重，评估第一阶段降级为 SD 卡导入的可行性
- [x] 时间基准策略：**PCF85063 断电走时实测 ✓（S2.1,风险⑮消解）**;**SNTP 网络对时 ✓（2026-11-21,临时硬编码热点全链路通,编译时刻校时退居 RTC 无效/无网络时的兜底）;正式配网 ✓ 2026-12-04 U8 落地（NVS 单凭证/六态机/退避/密码错 3 次停/无网络 10 分钟重探）**

**设计决策**
- [x] 决定屏幕方向：横屏软件旋转（S1.7 定稿,见 §6.3）
- [x] 功能优先级确认与 V0.1 → V0.9 需求细化（各模块迭代入需求文档变更记录）
- [ ] （待补充）

**S2 待研究**
- [ ] 夜间模式（需求 V1.6 §7）：**亮度/时段部分 ✅ 2026-12-03 落地（U12a）**——两档亮度独立可调（实测 duty 30~155）、设置→显示面板、时段整点可设、无操作 30s 进入/触摸·关开关·时段外退出。**夜间主题 ✅ 2026-12-07 落地（U12,§6.9 十六）**:夜间模式=盖在当前页面上的整屏夜间页,只显示居中 160px 时间,触摸拿开原样恢复,开机 30s 后进入（原"主页 v1 深色版为基准样式"方案作废）。**电源键短按手动进入 ✅ 2026-12-08 落地（U12b,§6.9 十七;2026-12-14 修订）**:短按立即进入、不看开关/时段,手动进的只有触摸能退,退后若在时段内且开关启用则 30s 后照常自动进入（2026-12-14 去掉原本次时段静音规则）。**剩余**:①IMU 震动退出（待 app_motion 震动阈值标定,勿与方向判定冲突）;②与小夜灯/场景联动的优先级联调（§11a;小夜灯部分已联调）。（原"依赖亮度 API 待验证"已消解:LEDC→FB 调光路径实测有效）
- [x] S2 UI 电池图标（S2.4 已做：主页 4 档图标+⚡充电标注+低电红;数据源沿检测方案）
- [ ] 局部刷新复活实验（RASET+0x2C 窗口写 / MADCTL 硬件旋转）——技术档案见 §6.3（注：2026-11-20 单缓冲+全量前缀刷后动画已流畅,本项优先级降低）。**2026-12-03 RASET 六轮裸屏实验 v1~v6 悬而未决**:手册 P21 标 QSPI 支持、官方欢迎验证,但 QSPI 形态下读回判据不存在、视觉判据被实验引发的显示异常污染——串口+肉眼手段已到边界,重启前置=逻辑分析仪抓总线/厂商参考时序/DSPI 形态（§6.9 十二,PROJECT_MEMORY #55/#56）;MADCTL 硬件旋转仍未实验
- [x] S2 真实 UI（按钮/列表）交互跟手验收（S2.4 闹钟 STOP 按钮/U4 闹钟列表开关滚轮/U5 沙漏全交互真机验收 ✓,无迟滞）
- [ ] bootloader 期花屏的根治:方案 B 首版（定制 bootloader 覆盖 `bootloader_after_init` 钩子）已实施、实测无效——实验 1（IO42 拉低）/实验 2（IO42 拉高）实测背光都不灭,且 `after_init` 钩子已出 RC 窗口;钩子留存为 IO42 拉高实验版（`bootloader_components/my_boot_hooks`）;待办 = A'''/A''/B'' 三选一,决策中（见 §9.3）;转硬件方案（A'''/A''）时移除 `bootloader_components/my_boot_hooks`
- [x] 诊断页 ROT 按钮移除（S2.4 随诊断页退役一并完成,§6.7 振荡 bug 随之消灭）
- [ ] 空闲时页点区域每秒约 3 帧重绘（`flush perf` 的脏区固定为 `dirty(270,160 369,163)`）,原因未查——按"页点 3s 无操作淡出"的设计,此时不应持续重绘（2026-11-28 实测,见 §6.9）。**2026-12-14 复看**:主页空闲已是每 5 秒 21~28 帧（约 4~6 帧/秒）,脏区在时钟卡时间/电池行、WiFi 卡状态行、倒计时卡之间轮换;夜间层显示期间底层页面照常重绘（被盖住看不见,帧数不变）。**推测**（未逐帧核 LVGL 源码）:同一次 1s 刷新里的多个脏区各发一次全量 10 块 flush,且时钟卡电池等 label 每秒都 `set_text`（值没变也重设）——留待做刷新优化时一并处理

**硬件回来后**（旧板 2026-11-23 送外测;2026-11-25 起已换用另一块板子继续开发,串口 COM9）
- [x] 验收时钟卡网络图标修复：连 WiFi 后时钟槽切走再切回,叹号应保持消失（**2026-11-26 验收 ✓**;滑动场景本就正常,另查出并修复"开机即连 WiFi 时叹号常驻"与"滑动卡片有概率死机",见 §8）
- [x] 读 app_net `heap[...]` 探针日志,校准 PROJECT_MEMORY WiFi 初始化峰值（51K/40K）与内部 RAM 总账（**2026-11-26 完成**:现板连上热点,四点齐全——before-init 38883 → after-init 15223 → start 最低 13167 → got-ip 最低 11231,全链路峰值 27652 字节=27.0 KiB;11-25 未连 WiFi 的两次为 29148~29320;51K/40K 不成立,实测已入 PROJECT_MEMORY;总账当时为估算未改,**2026-11-28 已按阶段实测重做,见 §6.9**）
- [ ] **JS 方案生死线实验**：PSRAM 任务栈（xTaskCreateStatic+SPIRAM 栈缓冲）——①正常跑 **✅ 2026-11-27 实测通过** ③栈高水位与切换延迟 **✅ 已量**（同一份负载比内部栈慢约 1%、切换往返与内部栈无差别、不崩;数字与原始日志见 §6.8"实测记录"）②**"零 flash 接触"纪律验证 ✅ 2026-11-27 实测通过**（"其他任务写 flash 时本任务仅被中断"属实:PSRAM 栈任务最长被停 28ms,数据与栈完好;顺带实测写 flash 撞上屏幕刷新也无害,见 §6.8。脚本任务设计为永不碰 flash;"自己调 flash/NVS 必崩"仍是官方文档结论,未实测）;PSRAM 水位探针（MALLOC_CAP_SPIRAM）未加,加后把 PSRAM 余量变成精确数
- [ ] JS 引擎 spike（栈实验通过才做——①②③ 已通过,可以开工）：首选试官方组件 `makgordon/esp-mquickjs`（组件注册表现成,ESP32-S3 支持）;对照 QuickJS-NG（async/await 对 AI 生成友好,esp-mquickjs 功能子集待确认）;量基准/TLS 缓冲落点/GC 停顿。**2026-12-22 核实候选**（组件注册页 v0.2.1）:esp-mquickjs = Bellard MicroQuickJS 的 IDF 封装,MIT;**只支持 ES5 严格子集**（文档列出的扩展里没有 let / 箭头函数 / Promise / async,`Date` 只有 `Date.now()`,`for of` 只遍历数组,数组不能有空洞,只支持全局 eval）——取网页要做成回调式或阻塞式,脚本须按老写法写;**堆是创建上下文时传入的一块固定缓冲,引擎只在这块里分配**（可整块放 PSRAM → 内部 RAM 占用预计很小,待实测）,官方称约 100KB ROM（ARM 平台数字）、10KB RAM 可跑;**垃圾回收器会移动对象**（压缩式,无引用计数）——C 侧不得长期持有 `JSValue`,须经 `JS_PushGCRef`/`JS_PopGCRef` 句柄,绑定层按此设计;支持 PC 上预编译字节码嵌 ROM（`JS_RelocateBytecode`/`JS_LoadBytecode`）;JSON 支持未查。版本 0.2.1 较早期。**2026-12-22 第 1 步完成（不用板子的部分）**:改成两个候选同批对比——又核到官方有 `espressif/quickjs-ng`（esp-iot-solution 维护,2026-05 上架,4,578 次下载,完整现代 JS）;新增探针组件 `components/app_js/`,CMakeLists 二选一编译（**两个引擎导出同名不同参的 `JS_*` 符号,不能同时链,未选中的不进固件**）。**编译期占用（对比 HEAD 基线 bin `0x2f3c00`:代码 843,960 / rodata 2,102,516 / DIRAM 191,663）**:MicroQuickJS 版 `0x313f30`——+131,888B（代码 +111,348、rodata +20,896）,静态内部 RAM 仅 +420B;QuickJS-NG 版 `0x38d030`——+627,760B（代码 +525,920、rodata +99,004）,静态内部 RAM +3,172B;两版自研代码零告警,分区余量 62% / 56%,**flash 与静态内部 RAM 都不是约束**。源码核到的事实:esp-mquickjs 的 `JSON.parse` / `stringify` 在（预编译标准库表里有）,但**没有运行期注册 C 函数的接口**（C 函数只能写进预编译标准库表）、公开头只暴露一次性接口 `esp_mqjs_run_script`（堆写死 16KB 且 `malloc` 落内部 RAM）→ 探针经私有 include 路径直接用引擎原生 API、堆自己分配到 PSRAM;quickjs-ng 默认分配器走 `malloc`（小对象全落内部 RAM）→ 探针用 `JS_NewRuntime2` 整体改道 PSRAM,默认栈上限 1MB → 用 `JS_SetMaxStackSize` 压到 40KB,运行期注册 C 函数是常规做法。**待板子（当时 COM9 未接）:第 2/3 步**——两版探针固件各烧一次,量运行期内部 RAM / PSRAM、~2.5KB 天气 JSON 解析与整数 / 字符串 / 数组基准耗时、GC 停顿、C↔JS 绑定,再做最小界面绑定。**2026-12-22 第 2 步完成**:板子接上后两版各烧一次,数据与结论见 §6.9 十九——**两个都过线,建议选 QuickJS-NG（待拍板）**;JS 任务优先级必须低于业务任务（PROJECT_MEMORY #101）;下一步 = 第 3 步最小界面绑定。**同日稍后:用户"听你的"定了 QuickJS-NG**,esp-mquickjs 的依赖与 managed 组件已删;**第 3 步最小界面绑定完成**（"JS 任务直接拿 LVGL 锁"对比"JS 只入队、显示任务按帧应用",结论=必须走入队,§6.9 十九与 PROJECT_MEMORY #102）。下一步 = 探针换正式运行时 → JS 卡片 API 契约文档 → 架构 / 规范改口径 → 天气 JS 版。**同日稍后（用户"提交推送,接着做第 1 项"）**:前三项已做——正式运行时第一版落地（`components/app_js/` 四个源文件 + 内嵌默认脚本,探针归档到 `tools/experiments/`）、接口文档 `设计/JS运行时与脚本接口.md` V0.1（傍晚有网实测后升 V0.2）、架构升 V1.4 / 开发规范 §7 加"脚本层用 JS"的边界;板上自检 8 项全过（§8 当日行）。**同日傍晚用户开了热点,有网实测和板上脚本加载实测都做完了**（明细见 §6.9 十九"有网实测"）:Open-Meteo 的 HTTPS 能取、一次 5~7 秒;顺手补了三处——`net.fetch` 的 HTTPS 同时最多 2 个（内存账）、运行时开机建 `/store/js` 目录（原来这条加载路径没人建目录,其实放不进脚本）、板上脚本超限时告警退回内嵌。**剩余**:①接口文档 §7 的待定项要和用户定（JS 界面放哪、中文字体与控件、脚本怎么传到板上、出错策略）②天气 JS 版
- [ ] **语音阶段（S4）开始前:把 mbedTLS 的内存改道 PSRAM 试一轮**（2026-12-22 用户问"HTTPS 不能 PSRAM 吗"后记,当天只查配置与源码、没实测）。现状一个 HTTPS 取网页占约 47KB 内部 RAM,其中约 32KB 是 mbedTLS 的分配;`CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`（现为 IDF 默认的内部）可让它们走 PSRAM,S3 的硬件 AES / SHA 驱动支持缓冲在 PSRAM（已核 IDF 5.5.4 源码）。预计降到约 15KB,再把取网页任务栈搬 PSRAM 约 3KB——**推算**。现在不做:天气脚本同时只要 1~2 个 HTTPS。做法、代价（安全口径 / 加解密稍慢 / flash 读写时 PSRAM 不可访问）见 §6.9 十九末尾
- [ ] （不依赖板子）JS 卡片 API 契约文档：卡片 schema + native API 表 + net.fetch 护栏（max_bytes/timeout/限流）+ 凭证 NVS 按名引用 + 沙箱规则（零 flash 接触,NVS/文件经 `storage_task`,第一阶段已建,见 §6.9 五）+ 渲染分级。**2026-12-22 部分落地**:第一版契约 = `设计/JS运行时与脚本接口.md`（V0.2）——原生接口表、`net.fetch` 护栏（正文 8KB / 10 秒 / 同时 4 个且 HTTPS 最多 2 个）、沙箱规则（脚本不直接碰文件系统、网络驱动、LVGL,存储与落盘经 `app_storage`）;**没做**:卡片 schema、凭证 NVS 按名引用、渲染分级——都等"JS 界面放哪"定了再做（接口文档 §7 第 1 条）。**2026-12-03 补:渲染分级须与脏区机制配套——JS 样式变更=大量小脏区高频更新（数字跳变/图标状态/进度条）,恰是局部刷新最大受益帧型;API 层鼓励卡片局部更新（脏区友好）,禁止 rAF 式全屏逐帧动画。若 JS 动画需求落地,①（直传+局部刷新）从可选项升级为前置项（小更新 40→8ms,JS 动画丝滑度天花板与 CPU 预算同时抬高;另顺带降低 §6.9 待查的页点区每秒 3 帧稳态重绘功耗）**
- [ ] **XIP from PSRAM 验证**（前置的栈实验 ①②③ 已通过）：开 `CONFIG_SPIRAM_XIP_FROM_PSRAM` 后,PSRAM 栈任务能否安全调用 flash 驱动（文档称写 flash 期间不关缓存）;量 PSRAM 多占多少、开机变慢多少。依据与风险见 §6.8
- [ ] **为语音腾内部 RAM**:五项做法与估算见 §6.9"三、下一步";**第①项关颜色格式已落地 ✅ 2026-12-01——稳态余量 110,443 字节/最大连续块 48KB,语音缺口（65~78KB）已补平,验收记录 §6.9 四**;**第④项任务栈搬 PSRAM 已落地 ✅——第一步 2026-12-02 slow_tick/motion/pwr_key 共 8KB（§6.9 九）;第二步 2026-12-03 LVGL 主任务 8KB 钉核搬入,堆布局实测最大连续块 48K→94.5K,before-init 129,811（§6.9 十一）;LittleFS 落地后 128,107（§6.9 十四）;LVGL 对象池迁 PSRAM 后 189,111（2026-12-04,§6.9 十五）;U12 夜间层加入后 188,943（2026-12-07,−168B）;声音第一版加入后 187,639（2026-12-10,−1.3KB）;收工自查修正后 187,751（2026-12-11,干净构建）;swdraw 8KB 暂缓（vendor 补丁风险,激活条件=语音实测差这 8K,PROJECT_MEMORY #53）;主题收官**;②③视语音引入时实测占用再决定是否继续;每项改完上板对比余量、刷新和显示
- [x] **统一 Flash 任务后续（改道部分）**：`storage_task` 第一阶段已建并上板验收（§6.9 五）;`app_alarm` 等 app 层 NVS 读写已于 2026-12-02 全部改道该任务并上板验证（§6.9 六）
- [x] **统一 Flash 任务后续——LittleFS 已落地 ✅ 2026-12-03**（storage 分区 3M @0xC10000,`/store` 挂载,write/read/delete/size 全经 storage_task,单次 ≤512KB,上板 ALL PASS,内存代价 ~1.7KB,§6.9 十四）;~~可选零风险合并层"同值跳过 + 同键合并"~~ **合并层暂缓（2026-12-02 复议,见 §6.9 六末）：三动机已灭（2026-12-10 起已有 4 个键:alarms/display/wifi_cred/audio;2026-12-14 起再加 `voice` 共 5 个,仍是人工级写,暂缓结论不变;2026-12-22 起 JS 脚本的 `store.set` 可往另一个命名空间 `js` 异步写——键由脚本自定、写多频取决于脚本,"高频写入"这个触发条件从此有了实体入口,出现时要把 `js` 一并纳入评估）,触发条件=真实高频写入出现时再补（内部逻辑,调用方零配合）**

### 6.7 旋转振荡 bug 档案（2026-11-14,记录在案暂不修;2026-11-18 已随诊断页/ROT 按钮退役移除,bug 不复存在）

**现象**：点击诊断页 ROT 按钮后,屏幕在 90/270 间反复旋转（转过去又被拉回,~2.9s 一轮,持续不停）,复位后消失。

**根因（日志实锤）**：两个方向写入者打架——所有 `-> 1` 事件无 app_motion 伴随日志（证明来自 ROT 按钮回调）,所有 `-> 3` 有伴随（来自 app_motion 重力判定）。点击 ROT → 手动切 90 → app_motion 一拍内（71~189ms,防抖早已饱和）拉回 270 → 用户以为没点上再点 → 再被拉回……"反复旋转"实为每次点击被 IMU 逻辑瞬间否决。`touch taps 0/512`（点击间隙芯片不报点）与人手 2.9s 重复节奏吻合。

**影响评估**：**对后续开发零影响**——ROT 按钮是 S1.7 校准用的临时工具,S1.5 方向自适应上线后成为多余的第二写入者;正式 UI 无手动旋转按钮,方向唯一真源为 IMU。

**处置**：暂不修（用户决策）。修复方式已明确：删 ROT 按钮与回调（S2 正式 UI 替换诊断页时一并清理）;期间避免点击 ROT 按钮即可（2026-11-18 已随诊断页/ROT 按钮退役移除,bug 不复存在）。

### 6.5 开机 bootloader 期花屏档案（V0.7,2026-11-13;2026-11-14~15 实验推进,**三方案决策中**;2026-12-11 补注:B 首版已实施、实测无效,现为 A'''/A''/B'' 三选一,见 §9.3）

**现象**：开机前 ~1 秒花屏,之后黑屏→界面（app 期的 prefill_black 已生效,花屏在其之前的 bootloader 阶段）。

**根因**（原理图+AP3032 数据手册）：背光芯片 AP3032 的 CTRL 脚 100K 上拉+1uF,TCA9554 在 app 初始化前高阻 → CTRL 被拉高=背光自上电即亮;IO42(FB/PWM 调光)浮空 → LED 有电流;面板 RAM 上电随机 → bootloader 全程（~1s）显示随机数据。**app 代码无法干预 bootloader 阶段**（bootloader.bin 独立构建,其 `bootloader_before/after_init` 钩子需定制 bootloader 组件才能覆盖）。厂商例程同样存在（07 例程的 `pwm_off_early` 也是 app 期,治不了）。

**方案（两案均未实施,待选;2026-12-11 补注:B 首版后来已实施、实测无效,见本列表末）**：
- **A. 硬件**：飞线 IO42 加 100K 下拉到 GND——上电 FB 默认低=背光灭（与例程 IO42 低=灭行为一致）,app PWM 启动后正常调光,下拉不影响驱动。3 分钟,一次到位。
- **B. 软件（S2 待研究）**：定制 bootloader 覆盖 `bootloader_after_init` 钩子,加载 app 前寄存器级拉低 IO42——不动硬件,但需复制/覆盖 bootloader 组件并验证构建集成,工作量中等。
- **2026-12-11 补注（详见 §9.3）**:方案 B 首版（`bootloader_after_init` 钩子）已实施、实测无效——实验 1（IO42 拉低）/实验 2（IO42 拉高）实测背光都不灭;`after_init` 钩子已出 RC 窗口,B 首版因此无效;现为 A'''（EXIO1 并 10μF）/ A''（EXIO1 加 10K 下拉）/ B''（`bootloader_before_init` 钩子）三选一。

### 6.4 触摸芯片行为与读取策略档案（S1.7 定稿）

**芯片行为模型（真机实测）**：
- 报点为**低频/边沿式**：按下瞬间报几帧（~50ms），按住静止不报，拖动低频报（实测间隔 200~400ms/帧），拖动全程报文有效率仅 4~18%
- 报文坐标系：与"USB 在左"横拿视觉恒向（tx 沿长边 [0,640)、ty 沿短边 [0,172)）

**读取策略定稿（bsp_lcd.c）**：
- 采样 10ms 全量轮询——保证快速点击（按下窗口 30~50ms）至少 3 次采样命中报文帧
- **空报文 30ms 去抖才判抬起**——芯片按住期间大量空报文,立即判 RELEASED 会造成按下状态高频振荡 → LVGL indev 状态机被带进异常子状态（scroll/press-lost）,后续点击被吞数秒（实测"点一下要等几秒再点才响应"即此症状）
- I2C 占用 ~14%,可接受
- **去抖计数器必须钳位（2026-11-19 真机定位）**：`s_empty_cnt` 为 uint8,持续空报文时每 256 拍（2.56s）回绕一次,回绕后 `<3` 的窗口报出**假 PRESSED**（坐标=最后触点残留）——无触摸静置时每 ~3s 一个假按下,若落在按钮上会**误点击**;首个暴露它的功能是 U4 页点 3s 空闲隐藏（计时被假触摸不停清零）。修复=达到阈值后钳位不再自增,等真报文清零。教训：**任何"计满后保持"语义的计数器都要钳位,防回绕复活**。

**已试败的方案（防重蹈）**：
- GPIO8（TCA9554 INT）门控读：TCA9554 INT 为**保持型**（触发后拉低,须读其输入寄存器才复位）——不读 TCA9554 则触摸期间 GPIO8 持续低,门控退化为全量读;且 INT 与报文窗口并不同源,未省 I2C 反而复杂化。若 S2 重启该方案,须先实测 GPIO8 在按下/按住/抬起三阶段的电平波形（TCA9554 输入寄存器读取会改变 INT 行为,需一并实测）

**遗留现象与归因（S2 验收）**：10Hz 快速点击下坐标 label 更新仍有迟滞感——归因**显示管线帧预算**（label 每次更新=全帧前缀刷 20~27ms+LVGL 刷新周期 33ms≈60ms/次,与 100ms 点击间隔无余量）,非触摸数据层问题（串口 tap 日志证实拖动坐标流连续健康）。根治手段即 §6.3 局部刷新复活（小控件刷新可降至几 ms）。诊断页 label 当时只挂"按下瞬间"事件,拖动不跟随属当时的设计行为。（这段是 S1.7 验收时的归因:诊断页与 ROT 按钮已于 2026-11-18 退役,页面上已没有这个 label;"前缀刷 20~27ms"也是当时的口径,现为全量 10 块约 38~40ms。）

### 6.3 局部刷新（脏区直刷）技术档案（S1.7 定稿,S2 再研究）

**初衷**（架构 V0.6 §11c）：横屏 DIRECT 模式下只把脏区（变化区域）旋转+条带化后直发面板,把每帧传输量从全帧 220KB 降到脏区实际大小,保障沙漏动画等局部动效的流畅度并降功耗——"局部刷新"曾列入 S1 验收项。

**S1.3 实现**（提交 3e6d07f）：flush 对逻辑脏区做 `lv_draw_sw_rotate` + 按条带 `draw_bitmap` 直发。

**S1.7 真机排查结论（花屏根因,历时一天）**：

1. AXS15231B QSPI 驱动的 `draw_bitmap` **只支持"从 y=0 起、块间连续的顺序流式写"**：
   - QSPI 分支不发 RASET（行窗口）,且实测写指针不服从 RASET
   - y>0 用 0x3C（RAMWRC 续写）：从上次写完的位置接续,与传入 y 坐标无关
2. 脏区任意 y 直刷 → 写指针错位累积 → 全屏撕裂花屏
3. 厂商 demo 正常的原因：FULL 模式每帧恰好从 y=0 顺序刷 10 块,天然满足流式契约（属侥幸规避,非驱动能力）
4. 排查方法论（可复用）：绕过 LVGL 的**直发自检图案二分法**（黑屏顺序刷 + 指定窗口点色,观察落点）——一次烧录即可判定驱动窗口写行为,成本最低的硬件行为探测手段

**当前折中方案（已定稿,见 §4 显示管线）**：前缀刷——从物理块 0 顺序刷到覆盖脏区的最深块 + tile 旋转 + 乒乓 DMA,~20ms/帧（≈50fps）,动画需求实质无损;**2026-11-20 起改为两方向统一全量 10 块,2026-11-28 实测约 38ms/帧**（见 §4、§6.9）,只是"只传变化条带"的理想方案落空。

**2026-11-20 增补：渲染缓冲改单缓冲 + 前缀刷统一全量**（U5 沙漏页闪烁排查的成果）：
- **双缓冲 DIRECT 的 `sync_areas` 跨缓冲同步在特定脏区组合下漏拷**（lv_refr.c 的 lv_area_diff 边界,全屏区减小区场景）→ 另一块缓冲残留陈旧像素 → 被前缀刷发上屏 = **沙漏启动随机闪旧沙型**（90/270 均可复现;按区前缀时仅 270 闪,统一全量后 90 也闪——该现象差异正是定位线索）。
- **定稿修复：改单缓冲 DIRECT**（`lv_display_set_buffers(disp, buf, NULL, ..., DIRECT)`）——LVGL 检测 buf2==NULL 跳过整个 sync 机制,渲染永远同一块=永新鲜;本驱动 flush 同步等 DMA 完成,无渲染/传输并发,双缓冲的并行收益本就享受不到,**实际零损失**+省 214KB PSRAM。真机验证：两方向闪烁彻底消失,横滑动画无感差异。
- 前缀刷同步改为**两方向统一全量**（10 块,~10ms 增量）,消除 270 短前缀的行为不对称。
- 排查方法论沉淀：①逐帧 flush 日志（脏区+buffer 编号）与 draw 日志对齐,锁定"渲染序列正常但上屏陈旧"→指向 buffer 层;②修复需区分上下文——`lv_refr_now` 在 esp_event 任务（翻转启动回调）执行会复位,仅 LVGL 任务上下文可调。

**未决项（S2 实验,按性价比排序）**：

| # | 方案 | 现状 | 若成立的收益 |
|---|------|------|--------------|
| 1 | **RASET + 0x2C 窗口写**（0x2C=标准 RAMWR,重置写指针到窗口起点） | **现状（2026-12-22 核代码）:实验代码已回退,当前驱动里没有窗口写实现**——只剩原厂逻辑（QSPI 分支不发 RASET;y==0 发 0x2C、y>0 发 0x3C 的顺序流）加一段 LocalLife 注释。S1.7 时实现并编译过 0x2C 版,当时叫停盲试、**没烧录**（0x3C+RASET 组合已实测失败,0x2C 版未验死）。**2026-12-03 六轮裸屏实验 v1~v6 悬而未决**:tx 全部成功但 QSPI 下无读回判据、视觉判据被实验引发的显示异常污染,S1.7"RASET 无效"旧结论置信度随之下降;重启前置条件=逻辑分析仪抓总线/厂商参考时序/DSPI 形态（§6.9 十二,PROJECT_MEMORY #55/#56） | 真局部刷新复活,动画帧传输量大降 |
| 2 | **MADCTL 硬件旋转**（`esp_lcd_panel_swap_xy/mirror`） | 未实验;驱动 init 的 MADCTL=0x00 已生效（颜色正确可证）,加 MV/MX bit 大概率生效 | LVGL 直接逻辑横屏渲染,零软件旋转,flush 只剩 DMA |
| — | 实验纪律 | — | 均改 managed_components 驱动,代码须标注"LocalLife 实验"注释,失败即回退（git 可追溯） |

### 6.8 flash 操作与外部内存机制查证档案（PSRAM 任务栈约束，2026-11-27）

> 起因：JS 方案"生死线实验"（§6.2）要把任务栈放到 PSRAM。本档是动手前对底层机制的查证与讨论定稿,可作 ESP32-S3 平台的开发资产复用。来源：ESP-IDF v5.5.4 本机文档与源码（见文末）。

**一句话结论**：写/擦 flash（以及经 flash 驱动的读）期间缓存被关,flash 与 PSRAM 同时不可访问。工作台（栈）在 PSRAM 的任务**不得调用任何会走到 flash 驱动的 API,读也不行**;其余照常。

**速查表**

| 动作 | 是否关缓存 | PSRAM 栈任务 |
|---|---|---|
| CPU 直接读指令、读常量（映射在地址空间里的 flash 内容） | 否 | 可以 |
| CPU 读写 PSRAM 数据（缓存开着时） | 否 | 可以 |
| 经驱动读写 flash（`esp_flash_read/write/erase`、`esp_partition_*`） | 是 | **禁止** |
| NVS、文件系统、分区读写（底层同上） | 是 | **禁止** |

**机制（双核）**

- 平时：指令缓存和数据缓存都开着,指令、常量、PSRAM 数据都经缓存访问,各任务正常调度。
- 写 flash 时（`spi_flash_disable_interrupts_caches_and_other_cpu()`）：
  1. 关中断、停调度,经 IPC 通知另一核执行 `spi_flash_op_block_func`（同样停调度）
  2. 两核缓存关闭
  3. 位于内部 RAM 的驱动用 SPI1 给 flash 芯片发命令：写使能 → 擦除/页编程 → 轮询到芯片空闲
  4. 恢复缓存
  5. 恢复调度
- 期间整机冻结,界面刷新也停。现有固件存闹钟（NVS 写）时本就如此。
- flash 芯片没有"XIP 模式/写模式"的切换。XIP 是"CPU 经缓存直接读 flash 来执行"这种用法;切换的是 CPU 一侧的"缓存开/关"和"谁对 flash 芯片发命令"。

**三类情形**

| 情形 | 结果 |
|---|---|
| PSRAM 栈任务自己运行 | 正常,flash 照读 |
| 别的任务写 flash | 它被暂停数十毫秒后恢复,不受影响（**2026-11-27 实测 ✓**:最长被停 28ms,数据与栈完好） |
| PSRAM 栈任务自己发起 flash 驱动调用 | 缓存关了,它用不了自己的栈,触发非法 cache 访问异常,必崩 |

**设计纪律（JS 方案脚本任务）**

- 脚本任务（PSRAM 栈）只做计算和绘制。读写设置、存文件交给**内部栈**的 C 任务,该任务交给驱动的缓冲区也必须在内部 RAM。
- 日志可用：ESP_LOG 走 UART,不写 flash（见 §8 的 11-23 行）。
- **2026-12-17 补充（HTTPS 与这条纪律的关系）**：规矩只管"任务自己调 flash 驱动",不管任务做不做网络。HTTPS 常规路径不调 flash 驱动——证书包默认是编进固件的常量数组（`esp_crt_bundle.c` 的 `_binary_x509_crt_bundle_start`,CPU 经缓存直接读,已核 IDF 5.5.4 源码）,`esp_http_client` / mbedTLS / lwIP 按代码结构判断也不碰 flash（未逐行审）。所以**取网页的任务栈放 PSRAM 不违反本纪律**,按架构 §5 的规划原则（不碰 flash/NVS 的任务栈优先放 PSRAM）应优先考虑 PSRAM;天气链路里真正碰 flash 的只有落盘（缓存 / 昨日快照）,照旧交 `storage_task`。另:`esp_flash_read` 源码注释写明"cache 关闭时只能读 DRAM,缓冲须在内部 RAM",与本档"读也不行"一致。保守起见首版取网页任务先用内部栈跑通、确认调用链没碰 flash 驱动后再搬（与此前几个任务的做法一致）。

**官方原文**（`docs/zh_CN/api-guides/external-ram.rst`"使用片外 RAM 有下面一些限制",英文版同）

- "片外 RAM 与片外 flash 使用相同的 cache 区域"
- "flash cache 禁用时（比如，正在写入 flash），片外 RAM 将无法访问；同样，对片外 RAM 的读写操作也将导致 cache 访问异常。因此，ESP-IDF 不会在片外 RAM 中分配任务堆栈"
- "一般来说，片外 RAM 不会用作任务堆栈存储器。xTaskCreate 及类似函数始终会为堆栈和任务 TCB 分配片上储存器。可以使用 CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM 选项将任务堆栈放入片外存储器。这时，必须使用 xTaskCreateStatic 指定从片外存储器分配的任务堆栈缓冲区"
- S3 另注："DMA 事务描述符不能放在 PSRAM 中""DMA 访问片外 RAM 的带宽非常有限"

**本工程现状（2026-12-22 收工自查改写;原句"现有任务栈全部在内部 RAM,代码中没有 `xTaskCreateStatic`"是 2026-11-27 的实况）**：sdkconfig 里 `CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM=y` 已默认开启（旧名 `SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY`,已改名）。**栈在 PSRAM 的任务现有 6 个、合计 38KB,都经 `bsp_common/bsp_task` helper 的 `xTaskCreateStatic`**:slow_tick 3KB / motion 3KB / pwr_key 2KB（2026-12-02,不钉核,见 §6.9 九）、LVGL 主任务 8KB（2026-12-03,钉核 core 0）、audio 6KB（2026-12-10,钉核 core 1）、js 16KB（2026-12-22,不钉核）;`storage_task` 是 `xTaskCreateStaticPinnedToCore` + 内部静态栈（它自己要碰 flash,栈不能在 PSRAM）。PSRAM 另放 LVGL 渲染缓冲、DMA 中转缓冲（发送时 SPI 驱动仍在内部 RAM 中转 22.5KB,见 §6.9）、LVGL 对象堆（2026-12-04 起,见 §6.9 十五）和 JS 引擎堆（2026-12-22 起）。

**实测记录（2026-11-27,本板 COM9;测试代码已撤出固件,源码存档 `tools/experiments/psram_stack_test.c`,不参与编译）**

测法：开机 8s 后在 core 1 建 3 个测试任务（不动 core 0 的界面/WiFi,不调业务代码）——A 栈在 PSRAM（16KB,`heap_caps_malloc(MALLOC_CAP_SPIRAM)`+`xTaskCreateStaticPinnedToCore`）、B 栈在内部 RAM（4KB,对照）、C 内部 RAM 小任务（2KB,切换基线）。A、B 跑同一份负载（递归 6 层+浮点+`snprintf`,20 万轮）,再两两来回传 500 次任务通知量切换往返。复位复跑共两遍,数字一致。

| 项 | 结果 |
|---|---|
| ① 栈确在 PSRAM | 任务自报 `esp_ptr_external_ram`=YES、sp=0x3c3154a8;看门狗打印的调用栈里 A 的栈帧地址同为 0x3c315xxx |
| ① 跑得对、不崩 | A、B 求和结果逐位相同;无异常,界面/WiFi/时钟日志全程照常 |
| ③ 负载耗时 | PSRAM 栈 7340 / 7315 ms,内部栈 7269 / 7276 ms（两遍）→ **慢约 1%** |
| ③ 栈高水位 | 该负载峰值占用 ~3.1KB（A 3132/16384,B 3048~3052/4096） |
| ③ 切换往返（最小/平均/最大,µs） | A↔B 30/30.5/41 与 30/31.1/315;B↔C 30/30.5/42 与 30/30.5/43 → **无差别**（315 是单次被别的任务抢占） |

原始日志（第二遍）:
```
I (13419) psram_stack: A: stack in PSRAM? YES (sp=0x3c3154a8)
I (28045) psram_stack: [1] workload x200000: PSRAM-stack 7315 ms | internal-stack 7276 ms | ratio 1.01
I (28047) psram_stack: [1] results identical? yes
I (28051) psram_stack: [3] stack used (high-water): PSRAM-stack 3132 / 16384 B | internal-stack 3052 / 4096 B
I (28061) psram_stack: [3] notify round-trip us (min/avg/max): PSRAM<->int 30/31.1/315 | int<->int 30/30.5/42
```

附带两条:

- 中断处理跑在专用的内部 RAM 中断栈上（`port_IntStack`,每核 `CONFIG_FREERTOS_ISR_STACKSIZE=1536` 字=6KB）,不占被中断任务的栈——调用栈里中断帧在 0x3fcbaxxx,任务帧在各自的栈上（A 在 PSRAM、B 在内部 RAM）。
- 测试任务优先级 2 连续占满 core 1 超过 5s,IDLE1 饿死 → 任务看门狗告警 2 次（未开 `CONFIG_ESP_TASK_WDT_PANIC`,只打印不复位,测试照常跑完）。是测试负载不让出 CPU 所致,与 PSRAM 栈无关;**正式脚本任务必须定期让出 CPU**。

**② 的实测（2026-11-27 续;同一套存档代码,由内部栈任务 D 写 flash:擦除+写入分区表外空白扇区 0x00900000,每次读回核对）**

| 写法 | 次数 | 单次耗时（擦+写） | PSRAM 栈任务 A | 界面 |
|---|---|---|---|---|
| 核 0 写,写时拿界面锁（屏幕暂停） | 5 | 18~23 ms | 最长被停 23 ms,数据一致,栈守卫完好 | 有响应 |
| 核 1 写（与 A 同核）,写时拿界面锁 | 5 | 20~23 ms | 最长被停 25 ms,一致,完好 | 有响应 |
| 核 0 写,不管屏幕（真实场景） | 3 | 21~22 ms | 最长被停 23 ms,一致,完好 | 有响应 |
| 核 0 写,掐在界面正忙时写 | 5 遍 60 次:3 遍掐在界面刚开工,2 遍掐在帧的中段（确认撞上 5 次、8 次） | 19~30 ms | 最长被停 28 ms,一致,完好 | 有响应,不崩;被撞的帧 65~68 ms（平时 41） |

- 结论:文档所说"别的任务写 flash,PSRAM 栈任务只是被暂停"属实,暂停时长≈那次 flash 操作的耗时;写完后它的数据与栈原样。
- **写 flash 撞上屏幕刷新**:屏幕刷新的旋转中转缓冲在 PSRAM（`bsp_lcd.c` 的 `s_trans_buf`）,但 esp_lcd 发送时 SPI 驱动仍在内部 RAM 开一块 22.5KB 临时中转（进度 §6.9,链路两端 PSRAM/内部 RAM 都有份）;官方文档提醒 PSRAM 与 flash 共用总线。实测相撞后传输不出错,只是被撞的那一帧慢约 26ms,下一帧恢复,界面不卡死。其中一遍是用户正在滑页面（整页重绘）时写的,同样无事。用户目视复核（掐帧中段那遍）:无花屏、无黑屏、无重启,一切正常。
- 全天共七十多次擦写,读回核对全部一致,无崩溃、无看门狗、无报错。
- 测试任务改为定期让出 CPU（每 2 万轮睡 1ms）后不再触发任务看门狗——上一轮的告警确系测试负载占满 core 1 所致。

原始日志（三段版的三行 + 掐帧中段版的一行）:
```
I (31115) psram_stack: [2] phase 1/3: flash writer on core 0, screen paused during write | ops ok 5/5 (erase <= 17 ms, write <= 6 ms) | A paused <= 23 ms over 78 rounds | A data consistent | A stack guard intact | UI responsive
I (34214) psram_stack: [2] phase 2/3: flash writer on core 1, screen paused during write | ops ok 5/5 (erase <= 17 ms, write <= 6 ms) | A paused <= 25 ms over 79 rounds | A data consistent | A stack guard intact | UI responsive
I (36236) psram_stack: [2] phase 3/3: flash writer on core 0, screen NOT paused (real world) | ops ok 3/3 (erase <= 16 ms, write <= 7 ms) | A paused <= 23 ms over 47 rounds | A data consistent | A stack guard intact | UI responsive
I (24566) psram_stack: [2] phase 1/1: flash writer on core 0, written mid-frame (forced collision with panel transfer) | ops ok 12/12 (erase <= 18 ms, write <= 7 ms), UI busy at start 12/12, mid-frame 8/12 | A paused <= 28 ms over 322 rounds | A data consistent | A stack guard intact | UI responsive
```

未测:④ XIP from PSRAM、PSRAM 水位探针;"PSRAM 栈任务自己调 flash 驱动必崩"按官方文档执行,未拿板子撞。

**待实测：XIP from PSRAM**（`CONFIG_SPIRAM_XIP_FROM_PSRAM`,S3 上等于同时选 `SPIRAM_FETCH_INSTRUCTIONS` 和 `SPIRAM_RODATA`）：文档称指令和只读数据开机搬入 PSRAM 后,"写 flash 期间需要执行的代码不必放 IRAM"。若在本板属实,写 flash 期间可不关缓存,上面的约束随之解除;代价是 PSRAM 多占大约等于 .text 加 .rodata 的容量。**依据只有文档和 Kconfig 帮助原文,源码分支没读透,未实测**,列为 JS 实验第 ④ 项。

**来源**（根路径 `E:\espressif\.espressif\v5.5.4\esp-idf`）

- 文档：`docs/zh_CN/api-guides/external-ram.rst`、`docs/en/api-guides/external-ram.rst`（"限制""Execute In Place (XiP) from PSRAM"）
- Kconfig：`components/esp_psram/esp32s3/Kconfig.spiram`
- 源码：`components/spi_flash/cache_utils.c`（`spi_flash_disable_interrupts_caches_and_other_cpu`、`spi_flash_op_block_func`;另有注释点明两核的 flash cache 各自独立,但 PSRAM cache 是共用的）

### 6.9 内部 SRAM 摸底与省内存方案档案（2026-11-28）

**起因**：离线语音识别除 PSRAM 外另需内部 RAM 约 65~78KB（§6.1③）,而内部余量只有十几 KB。本节先从 map 文件和源码查内部 SRAM 的去向,再上板量基线,为语音功能腾内部 RAM 做准备。**本节只是摸底,没有改任何正式代码或配置**（探针为临时代码,量完已撤,固件已还原）。

**一、静态排查（`build/10_LVGL_V9_Test.map` + 源码）**

内部 512KB 的分法:

| 区域 | 大小 | 主要构成 |
|---|---|---|
| 指令区 IRAM | 204KB | **LVGL 103KB**（`CONFIG_LV_ATTRIBUTE_FAST_MEM_USE_IRAM=y`,其中软件混合函数约 99KB）;WiFi 和射频约 24KB;其余系统必需约 77KB |
| 静态数据 .data+.bss | 136KB | **LVGL 内存池 64KB**（`work_mem_int`,静态数组）;**沙漏页画布 32KB**（`ui_page_hourglass.c` 的 `s_canvas_buf`,120×136×2）;其余约 39KB |
| 堆 | 链接口径 116KB（PROJECT_MEMORY 账本） | `app_main` 开始时实测空闲 98,403 字节,去向见"二" |

- 指令区和堆是同一块物理 SRAM,指令区每少 1 字节,堆就多 1 字节。依据:S3 链接脚本 `components/esp_system/ld/esp32s3/sections.ld.in` 原话 "iram0_0_seg and dram0_0_seg reflect the same address space on different buses"。
- LVGL 的 103KB 按颜色格式拆:ARGB8888 20.2KB、RGB565_SWAPPED 12.3KB、RGB565 11.5KB、ARGB8888_PREMULTIPLIED 11.5KB、AL88 11.4KB、I1 10.1KB、RGB888 与 XRGB8888 9.8KB、L8 7.3KB、A8 2.4KB,其余约 4.6KB。本工程的图片、画布、字体只用 RGB565。
- **必须保留**的颜色格式开关:RGB565（屏幕）、ARGB8888（控件透明或变换时 LVGL 用它做中间层）、RGB565A8（图片旋转缩放）、A8（阴影模糊）。字体是当蒙版画的,不依赖 A8 目标格式。

可省项（估算;除"屏幕 SPI 中转块"和任务栈水位外,当时均未改未测;现已落地:颜色格式 12-01、三小任务 + LVGL 主任务栈 12-02/03、LVGL 内存池 12-04（自定义分配器）,见"四/九/十一/十五"）:

| 项目 | 约省 | 做法 | 依据 |
|---|---|---|---|
| LVGL 用不到的颜色格式移出 IRAM | 62KB | `sdkconfig.defaults` 关 7 个 `CONFIG_LV_DRAW_SW_SUPPORT_*`（RGB565_SWAPPED、RGB888、XRGB8888、ARGB8888_PREMULTIPLIED、L8、AL88、I1） | map 推算 |
| LVGL 64KB 内存池搬 PSRAM | 56~62KB | 静态池缩到最小,`lv_init()` 后 `lv_mem_add_pool()` 挂 PSRAM 池;须调大 `LV_MEM_POOL_EXPAND_SIZE_KILOBYTES`（单池上限受它约束） | 实测池只用 24.7~30.3KB;性能未测 |
| 沙漏页画布搬 PSRAM | 32KB | `s_canvas_buf` 改运行时 `heap_caps_calloc(…, MALLOC_CAP_SPIRAM)` | map 推算 |
| 屏幕 SPI 中转块 | 22.5KB | 让传输直接从 PSRAM 发。esp_lcd 不给事务带 `SPI_TRANS_DMA_USE_PSRAM`,要在工程内绕（如链接 `--wrap` 补标志）。退路:块高 64 行改 32 或 16 行,中转块随之变小 | **已实测证实存在**;改法未做 |
| 任务栈搬 PSRAM | 24KB | LVGL 8KB、swdraw 8KB、slow_tick 3KB、motion 3KB、pwr_key 2KB;另建内部栈的 flash 专用任务（约 4KB,未计入） | 栈机制 11-27 已验证（§6.8）;水位已测;**三小任务 8KB 已落地 2026-12-02（本节"九"）;LVGL 主任务 8KB 也已于 12-03 搬入（本节"十一"）;实际只余 swdraw 8KB（暂缓）** |
| LVGL 热代码整体移出 IRAM | 再 41KB | `CONFIG_LV_ATTRIBUTE_FAST_MEM_USE_IRAM=n` | 渲染会变慢,未测 |
| WiFi 的 IRAM 优化开关 | 10~20KB | `ESP_WIFI_IRAM_OPT`、`ESP_WIFI_RX_IRAM_OPT`、`ESP_WIFI_SLP_IRAM_OPT` 置 n | 官方说明的量级;影响吞吐和休眠功耗 |
| WiFi 不用时注销 | 27KB（临时） | `esp_wifi_stop()` + `esp_wifi_deinit()` | 产品策略,未定 |
| NVS 懒加载或换裸分区 | 不值得 | 实测初始化只占约 2KB | 实测 |

**二、基线实测（2026-11-28）**

方法:
- 第一轮:现配置 + 临时探针。各初始化阶段读内部堆,开机早期的读数先存内存、3 秒后转存打印（复位后头几秒串口抓不全）;发一条无副作用的命令（0x29）让 esp_lcd 回收上一笔在途传输,前后余量之差即中转块大小;`lv_mem_monitor()` 读 LVGL 池;探针任务每 6 秒自动翻一页;刷新性能读现成的 `flush perf` 行。
- 第二轮:另用临时配置副本打开 `CONFIG_FREERTOS_USE_TRACE_FACILITY` 和 `CONFIG_HEAP_TASK_TRACKING`,量各任务栈水位。工程里的 sdkconfig 没动。
- 探针任务的栈和打印缓冲都放 PSRAM,不占内部 RAM。两轮 WiFi 都没连上（热点不在）。

结果 1:稳态内部堆去向（WiFi 已初始化、未连接;单位 KB）

| 项目 | 占用 | 依据 |
|---|---|---|
| 屏幕 SPI 中转块 | 22.0 | 实测 |
| WiFi 驱动（初始化 + 启动） | 23.5 | 实测（本次 24,056 字节） |
| LVGL 主任务栈 + swdraw 栈 | 16.4 | 配置值（两个 8192） |
| lwIP 任务、时钟和闹钟初始化等（未拆分） | 4.4 | 阶段差值 |
| 事件总线（任务栈 + 队列） | 3.8 | 阶段差值 |
| `slow_tick` 栈 | 3.4 | 阶段差值 |
| `motion` 栈 | 3.4 | 阶段差值 |
| 显示、触摸、I2C 驱动 | 3.5 | 阶段差值 |
| 按键任务 + ADC | 2.5 | 阶段差值 |
| NVS 初始化 | 2.1 | 阶段差值 |
| 空闲 | 14.9 | 实测 |
| 合计 | 99.9 | `app_main` 开始时堆 96.1 + `main` 任务退出归还 3.9,差约 0.1 未对上 |

结果 2:各阶段内部余量（第一轮,单位字节）

| 阶段 | 余量 | 最大连续块 |
|---|---|---|
| `app_main` 开始 | 98,403 | 45,056 |
| 显示初始化后 | 55,187 | 31,744 |
| 事件总线后 | 51,283 | 31,744 |
| NVS 初始化后 | 49,175 | 31,744 |
| WiFi 初始化前 | 37,675 | — |
| WiFi 初始化后 | 13,919 | — |
| 全部服务起完 | 14,679 | 13,312 |
| 建 `slow_tick` 后 | 10,955 | 10,240 |
| `main` 任务退出后（稳态） | 15,307 | 10,240 |

稳态下**最大的一整块连续空间只有 10.2KB**,即当前任何一次超过 10KB 的内部申请都会失败。

结果 3:任务栈水位（第二轮,自动翻页 3 次后;单位字节,三轮启动取最小值）

| 任务 | 栈大小 | 最少剩余 | 峰值约用 |
|---|---|---|---|
| LVGL | 8192 | 2388 | 5.8KB |
| swdraw（LVGL 绘制线程） | 8192 | 6504 | 1.7KB |
| motion | 3072 | 936 | 2.1KB |
| slow_tick | 3072 | 892 | 2.2KB |
| pwr_key | 2048 | 1364 | 0.7KB |
| 事件任务 sys_evt | 2304 | 660 | 1.6KB |
| wifi | 3584 | 1264 | 2.3KB |
| esp_timer | 3584 | 2976 | 0.6KB |
| tiT | 2048 | 1272 | 0.8KB |
| Tmr Svc | 2048 | 1360 | 0.7KB |
| ipc0 / ipc1 | 1280 | 528 / 536 | 0.75KB |
| IDLE0 / IDLE1 | 1536 | 704 / 696 | 0.8KB |
| main（`app_main` 结束时） | 3584 | 748 | 2.8KB |

事件任务栈只剩 660 字节余量,不能让顺带替它做 NVS 写入。

结果 4:LVGL 内存池、刷新、调试开关

- LVGL 内存池:静态 64KB,可用 61,580 字节;稳态用 24.6~24.7KB,不翻页时峰值 26.8KB,自动翻页后峰值 30.3KB;约 31KB 一直空着。
- 刷新:每帧 37~38ms（最大 40ms）,每次刷屏都发全部 10 块,与脏区大小无关。空闲时每秒约 3 帧,脏区固定是页点那一小块（`dirty(270,160 369,163)`）,原因没查。
- 调试开关的代价:第二轮打开两个跟踪开关后,WiFi 初始化前余量从 37,675 掉到 26,255（少 11.4KB）,稳态只剩 6.6KB、最大连续块 4.6KB。这两个开关只能临时开。

局限:
- WiFi 未连接,连接阶段的临时开销没包含。
- 只有自动翻页,没有触摸滑动和编辑页,栈水位和池峰值都是下限。
- 按任务统计堆没拿到:第二轮探针对已删除任务的句柄调 `pcTaskGetName()`,读到非法地址,板子死机重启 3 次（探针缺陷,与固件无关）。只得到两行有效数:WiFi 驱动在内部 RAM 占 12,184 + 16,164 字节,另在 PSRAM 占约 64KB。
- 原始日志全文和探针代码没有入库（探针量完即删;是否存档到 `tools/experiments/` 待定）。

原始日志（节选）:
```
I (1943) bsp_lcd: PROBE bounce: before free=63863 largest=31744 | after tx_param(0x29) rc=0x0 free=86395 largest=36864 | delta=+22532
I (2048) app_net: heap[before-init]: internal=37675 min=37675 all=8157312
I (2157) app_net: heap[after-init]: internal=13919 min=13919 all=8078588
I (2218) app_net: heap[after-start]: internal=13619 min=11863 all=8076700
I (5487) probe: stage[slow_tick] internal=10955 min=10551 largest=10240 psram=8055256
I (5491) probe: main task stack hwm=748
I (8493) probe: tick t=3s internal=15307 min=10551 largest=10240 psram=8047052
I (8572) probe: replay bounce: before free=63863 largest=31744 | after tx_param(0x29) rc=0x0 free=86395 largest=36864 | delta=+22532
I (8630) probe: lv pool: total=61580 used=24636 max_used=26808 free_biggest=35860 frag=3%
I (17644) probe: lv pool: total=61580 used=24656 max_used=30092 free_biggest=35860 frag=3%
I (17834) bsp_lcd: flush perf: 22 fr, avg 38 ms, max 39 ms, dirty(270,160 369,163), touch taps 0/385
I (23989) bsp_lcd: flush perf: 15 fr, avg 38 ms, max 39 ms, dirty(270,160 369,163), touch taps 0/480
```
第二轮:
```
I (2052) app_net: heap[before-init]: internal=26255 min=26255 all=8131360
I (8483) probe: tick t=3s internal=6623 min=1251 largest=4604 psram=8038296
I (23660) probe: t=18s tasks=15 (name: stack free bytes / prio)
I (23665) probe:   motion           free= 1064 prio= 2
I (23669) probe:   probe            free= 6104 prio= 1
I (23674) probe:   IDLE1            free=  696 prio= 0
I (23679) probe:   IDLE0            free=  720 prio= 0
I (23684) probe:   pwr_key          free= 1364 prio= 2
I (23689) probe:   tiT              free= 1272 prio=18
I (23694) probe:   slow_tick        free=  892 prio= 2
I (23698) probe:   LVGL             free= 2388 prio= 2
I (23703) probe:   Tmr Svc          free= 1360 prio= 1
I (23708) probe:   ipc1             free=  536 prio=24
I (23713) probe:   swdraw           free= 6504 prio= 3
I (23718) probe:   sys_evt          free=  724 prio=20
I (23723) probe:   wifi             free= 1296 prio=23
I (23728) probe:   esp_timer        free= 2976 prio=22
I (23733) probe:   ipc0             free=  528 prio=24
I (23738) probe: t=18s heap-by-task[net_init] internal=12184 blocks=58 psram=1148
I (23745) probe: t=18s heap-by-task[wifi] internal=16164 blocks=30 psram=63946
```

**三、下一步（逐项做,每项改完上板对比余量、刷新和显示）**
- [x] 关掉用不到的 7 个 LVGL 颜色格式开关 ✅ 2026-12-01 验收记录见本节"四"——稳态内部堆 +95.1KB,语音缺口补平
- [x] LVGL 内存池搬 PSRAM（2026-12-04,自定义分配器方式,见 §6.9 十五）
- [ ] 沙漏页画布搬 PSRAM
- [ ] 屏幕传输改直接从 PSRAM 发,去掉 22.5KB 中转块（**2026-12-03 决策:暂缓,条件触发**。理由:帧率稳态 25fps（flush avg 39~40ms,当日验收基线）属性能优化非功能缺口,当前交互够用;用户核心顾虑——直传后 DMA 与其他任务（WiFi 缓冲/将来语音/写 flash 撞窗）的冲突面扩大。**届时执行纪律**:①绕过 esp_lcd 自管事务,每块提交 DMA 前必 `esp_cache_msync` 回写（漏一处=间歇性旧像素,极难复现）;②flash 撞窗必须复测——#39 那轮实测的 DMA 源实为内部中转,PSRAM 源 DMA 在写 flash 窗口的行为**未测过**,复用 `tools/experiments/psram_stack_test.c` 撞窗跑法;③命令流序列照抄现有 esp_lcd 驱动不改逻辑（本屏协议史上咬过三次:#1/#4/0x3C 残留）;④建议连同 `LV_DEF_REFR_PERIOD` 33→20ms 一起调,否则 25ms 帧被软件 30fps 上限挡住;判据=flush perf 上板实测+花屏排查预案。辅助杠杆:SPI 40→60/80MHz 提频仅在①之后才有意义（瓶颈在 CPU 侧拷贝/旋转,纯传输 11ms 且已重叠）;~~进阶=S3 2D-DMA 硬件旋转卸载 15ms CPU 段~~**〔2026-12-03 修正:不可行——S3 无 PPA 硬件（soc_caps 无 SOC_PPA_SUPPORTED,PPA 是 P4 外设;esp_driver_ppa 组件仅 P4 编入）。S3 的 GDMA 为 AHB v1 纯搬运,2D memcpy 只加速矩形拷贝不做旋转/换色;旋转卸载在 S3 上无硬件路径,双核并行（swdraw）已是现实方案。S3 另有 JPEG 硬解码器（esp_driver_jpeg）——只优化将来相册/JS 卡片的图片解码,不帮刷屏,属独立优化线,勿与旋转混谈。教训:跨芯片外设能力不能凭印象,说"某芯片有某外设"前必查 soc_caps,PROJECT_MEMORY #54〕**。预期终点 ~45-50fps。PSRAM 栈任务调用 cache/SPI 外设 API 合法,与①叠加无新雷）
- [x] 任务栈搬 PSRAM（✅ **收官 2026-12-03**:四任务 16KB 迁入——slow_tick 3K/motion 3K/pwr_key 2K（12-02,见"九"）+ LVGL 主任务 8K 钉核变体保 core 0（12-03,见"十一"）;稳态内部空闲 129.8KB/最大连续块 94.5K,flush perf 同级;**swdraw 8K 暂缓**,激活条件与 vendor 补丁纪律见"十一";前置的内部栈 flash 专用任务 `storage_task` 与 NVS 改道见"五/六"）
- [ ] （可选）LVGL 热代码移出 IRAM、WiFi 的 IRAM 优化开关、WiFi 不用时注销

**四、第①项上板验收记录（2026-12-01,改动已入正式配置 sdkconfig.defaults）**

- 改动:7 个 `# CONFIG_LV_DRAW_SW_SUPPORT_* is not set`（RGB565_SWAPPED/RGB888/XRGB8888/ARGB8888_PREMULTIPLIED/L8/AL88/I1）,sdkconfig 直改同步 + reconfigure;保留 RGB565/ARGB8888/RGB565A8/A8 四个有明确用途的（依据见上文"一、静态排查"）。sdkconfig 在 .gitignore,defaults 为唯一持久载体。
- map:IRAM 211,200→124,672 字节,**−86.5KB**（比"一"的估算 62KB 多 24.5KB——格式裁剪让链接器 gc-sections 连带回收失去引用的辅助代码）。
- 上板（临时探针挂 flush perf 打点,量完即撤、固件已还原）:稳态内部堆 15,307→**110,443 字节**（+95.1KB,比 map 差值还多 10KB,含静态数据/对齐回收）;最大连续块 10,240→**49,152**（48KB）;flush perf 交互态 avg 40ms/max 44ms（与 11-28 自动翻页口径 38ms 同量级,场景不同——交互翻页 vs 自动翻页）;零 unsupported color format 告警、零复位;9 页全翻+沙漏动画+切页动画+触摸滑动,用户目视验收 ✓。
- 结论:**语音所需内部 RAM 缺口（65~78KB）就此补平**,余约 33KB 给 I2S DMA 缓冲（录音播放各 3~6KB）与语音任务栈,引入语音时以实测占用复核;②~④项是否继续,视语音实测占用再决定。

**顺带发现的不符之处**（2026-11-28 报告,2026-12-01 收工自查时逐项处理完毕,清单销账如下）
- [已处理] `bsp_lcd.c` 三处注释与现状不符:第 65 行"DMA 内部 RAM 中转缓冲"（实际缓冲在 PSRAM）;第 153 行"32 行"（实际 `LCD_TILE_BLOCK_H` 为 64）;第 440~442 行"S3 GDMA 支持 PSRAM 源,4 字节对齐即可"（硬件支持,但 esp_lcd 没带直传标志,实际在内部 RAM 中转）——2026-12-01 已按实测更正三处注释（纯注释,不改行为）。
- [已处理] PROJECT_MEMORY 的"内部 RAM 总账"一行（"116KB 可用 ≈ …"）与本次实测对不上——2026-12-01 已换成按阶段实测的总账。
- [已处理] §6.8 实测记录、11-27 变更记录、PROJECT_MEMORY #39 里"屏幕刷新的 DMA 缓冲在 PSRAM"只说对一半:缓冲在 PSRAM,驱动发送时在内部 RAM 中转 22.5KB——2026-12-01 已三处补全。

**来源**
- map 分析;`components/esp_system/ld/esp32s3/sections.ld.in`、`memory.ld.in`（指令区与堆共用物理 SRAM）
- `components/esp_driver_spi/src/gpspi/spi_master.c`（`setup_dma_priv_buffer`:发送缓冲在 PSRAM 而事务没带 `SPI_TRANS_DMA_USE_PSRAM` 时,用 `MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL` 开临时块并拷贝;临时块到 `spi_device_get_trans_result` 才释放）
- `components/esp_lcd/spi/esp_lcd_panel_io_spi.c`（`panel_io_spi_tx_color` 直接把 color 指针当 `tx_buffer` 入队,从不设该标志;在途事务在下一次 `tx_param` 开头才回收,所以最后一块的中转块常驻）
- `components/esp_driver_spi/src/gpspi/spi_common.c`（SPI 的 GDMA 通道已配 `access_ext_mem = true`;S3 是 AHB GDMA 版本 1,自动对齐——带上标志即可直传）
- LVGL: `managed_components/lvgl__lvgl/Kconfig`、`env_support/cmake/esp.cmake`（`LV_ATTRIBUTE_FAST_MEM=IRAM_ATTR`）、`src/stdlib/builtin/lv_mem_core_builtin.c`（`work_mem_int` 静态池、`lv_mem_add_pool()`）、`src/draw/sw/blend/`（各 `lv_draw_sw_blend_to_*.c` 整文件受 `LV_DRAW_SW_SUPPORT_*` 控制）、`src/core/lv_refr.c`（需要透明度的中间层用 ARGB8888）

**五、统一 Flash 任务第一阶段验收记录（2026-12-01,为 §6.9 第⑤项与 JS 零 flash 接触铺路）**

- 范围:只改 `components/app_storage/app_storage.c/.h`;未改 `app_alarm.c`、`main.c`、分区表、sdkconfig,未引入 LittleFS/OTA。
- 实现:`app_storage_init()` 创建静态内部 RAM 栈 `storage_task`（4KB、core 1、prio 3、8 项请求队列）,`nvs_flash_init()` 一并移入;对外提供 `app_storage_nvs_get_blob/set_blob/set_blob_async/erase_key`。同步请求 5s 超时且处理"超时后后台完成"竞态;异步写入在入队前复制数据,适合 slow_tick。NVS 实际读写的缓冲由 app_storage 在内部 RAM 分配,调用方栈/数据可在 PSRAM;读回数据也在 Flash 操作完成后才拷回调用方。单 blob 硬上限 4096B,与架构 §7.2 的 ~4000B 约束一致。
- 上板验证（COM9,临时 PSRAM 栈测试任务,量完即撤）:调用方栈 `0x3c302832`,同步写/读回、异步覆盖/读回、删除、删除后读不到共 6 项全 PASS、0 failures;异步写完成日志 `ll/st_test (257 B)`;`storage_task` 栈高水位用 1976/4096B;自测前后内部堆均 102,635B,无请求内存泄漏;flush perf 40ms 量级,无 Guru/assert/重启。临时 `st_test` 键已删除,未触碰 `alarms`。
- 撤除与还原:删掉临时自测、重建（最终 bin `0x2cd990`,比带自测版小 2,592B）、重烧 COM9;15s 健康日志零 `selftest` 行,`storage_task ready` 正常,flush 40ms 级,零崩溃/断言/复位。板上固件与仓库代码一致。
- 一次构建插曲:临时自测最初用 `esp_timer.h` 但组件未声明依赖,build 报 "esp_timer.h: No such file or directory";为保持本阶段只改两个文件,改用静态内部 RAM 的 FreeRTOS 清理任务释放 PSRAM 栈,未改 CMake 依赖（PROJECT_MEMORY #44）。
- 已确认但未落盘的后续布局（本轮讨论结论,见架构 §7.4）：板载 storage 用 **LittleFS、3MB、起始 0xC10000**;当前 factory 保持 8M,中间留 4M 给将来扩到 12M,尾部约 960K 机动;本期不做 OTA、用串口烧录。`partitions.csv` 未改,引入 LittleFS 时单独出改动清单。**〔2026-12-03 已按此布局落盘:`partitions.csv` 加 storage 分区,`app_storage` 挂载 `/store`,见"十四"〕**
- 当前状态（2026-12-02 更新;2026-12-03 补）:第一、二阶段均完成,app 层直接 `nvs_*` 调用仅剩 `app_storage.c`（见下节"六"）;**LittleFS 大文件接口已于 2026-12-03 落地（见"十四"）,JS 脚本/静态资源写入路径就绪**。IDF WiFi 组件内部 NVS 仍由系统管理,不在收口范围。

**六、统一 Flash 任务第二阶段：app_alarm NVS 改道验收记录（2026-12-02）**

- 范围:只改 `components/app_alarm/app_alarm.c/.h` 与 `CMakeLists.txt`;`app_storage`、`main.c`、分区表、sdkconfig 均未改,未引入 LittleFS/OTA。
- 实现:`app_alarm` 不再 include `nvs.h`,`load_nvs()` 改走 `app_storage_nvs_get_blob`,`save_nvs(void)` 改为 `save_nvs(bool async)`——UI 增删改（`add/remove/update`）走同步 `app_storage_nvs_set_blob`（返回即已落盘）,`fire()` 单次闹钟自删走异步 `app_storage_nvs_set_blob_async`（1s tick 里不阻塞）;两者都提交整份数组快照,由 storage_task 串行落盘。CMake 依赖由 `nvs_flash` 换成 `app_storage`。
- 静态验收:全工程 grep `nvs_open/set_blob/get_blob/commit/close/erase_key/flash_init/flash_erase/handle_t` 与 `#include "nvs*"`——直接调用仅剩 `components/app_storage/app_storage.c`,`main` 零匹配,`app_alarm` 只剩 `app_storage_nvs_*` 包装。app 层唯一 Flash 写入者就此收口（IDF WiFi 组件内部 NVS 仍由系统管理）。
- 上板验证（COM9,临时自测,量完即撤）:`ALARM_TEST_MIN_AFTER` 机制已失效（见 PROJECT_MEMORY #46）,改用 init 内自测——空表时跑 `add`→`update`（同步写）,每次启动再提交一次与 `fire()` 同路径的异步写。复位后判据全中:`ST: async submitted ... before=1`（证明上一轮同步写已落盘、load 读回正确）、`app_storage: async nvs write done: ll/alarms (32 B)`（异步写真实落盘）、`alarm engine ready (1 enabled)`,无 `save alarms failed`、无 Guru/assert/重启。
- 撤除与还原:删掉自测块、重建（bin 回到 `0x2cdd80`,与第一阶段 `0x2cd990` 相差 1,008B,即改道 + 日志字符串本身）、重烧 COM9;复位启动日志零 `ST:` 行,`storage_task ready` + `alarm engine ready (1 enabled)` 正常。板上固件与仓库代码一致。
- 自测残留:NVS 里留有一条 **07:15 每日闹钟**,由用户在闹钟页删除——顺带完成真实 UI 的 `remove` 同步写验证。**已完成（2026-12-02）**:用户 UI 删除并复位,启动日志 `alarm engine ready (0 enabled)` 确认删除已落盘、读回为空;当日 NVS dump 亦证实 `ll/alarms` 现值为全零快照——真实 UI remove 同步写路径闭合,第二阶段全链收官。
- 合并层讨论结论（本轮设计决策,未落代码）:数据按"丢失代价"分三类——丢了无所谓（播放进度/当前页）只放 RAM 永不落盘;丢了要重设（闹钟/设置/配网）落 NVS,手动操作才写;丢了会心疼（存档/累计计数）RAM 跑 + 事件触发落盘。**JS 侧不提供 localStorage 式自动落盘,只给显式保存接口**。按此分类"秒级写 flash"场景本就不该存在,故静默窗口/写回缓存这层不做;后续只做零风险的"同值跳过 + 同键合并"（均在 storage_task 内部,不动同步语义,不引入掉电窗口）,多 key 共享一次 commit 推后。**2026-12-02 复议后"同值跳过 + 同键合并"也暂缓（用户决策）**：①寿命动机不存在——单 key 日写几十次,24KB 分区约 250 次写才擦一轮、10 万次扇区寿命,余量以千万次计;②批量 commit 动机不存在——全工程仅 `ll/alarms` 一个 key（2026-12-10 起已有 4 个键:alarms/display/wifi_cred/audio;2026-12-14 起再加 `voice` 共 5 个,仍是人工级写,暂缓结论不变;2026-12-22 起 JS 脚本的 `store.set` 可往另一个命名空间 `js` 异步写——键由脚本自定、写多频取决于脚本,"高频写入"这个触发条件从此有了实体入口,出现时要把 `js` 一并纳入评估）,合并后往往只剩一条;③同步写实测 1ms 级,连点白等低于感知阈值。触发条件：某 key 日写入达千次级,或 JS 显式 save() 被高频调用;届时再补——该层属 storage_task 消费队列的内部逻辑、不改 API、调用方零配合,无返工成本。

**七、NVS/Flash 数据地图实测建档（2026-12-02 午后,纯文档+工具,无固件改动）**：esptool 读出 24KB `nvs` 分区实物（0x9000,芯片进下载模式读取、读后硬复位）,逆向 NVS 条目格式（权威出处 `esp-idf/components/nvs_flash/src/nvs_types.hpp`,与多个已知键值互证）固化为复测工具 `tools/nvs_scan.py`。三方 registry 与分区地址落档 **PROJECT_MEMORY"存储 / NVS·Flash 数据地图"**。要点:①nvs 分区三方共用——我们 `ll/alarms` 32B（每次写 96B）;`esp_phy` 三键（`cal_data` 1904B 大头）;WiFi 闭源库 26 键;`misc` 命名空间无数据键;②发现 §6.9 五自测残留 `st_test`（257B 死条目约 11 条,等 GC 顺路回收,下次动代码顺手 erase）**〔2026-12-02 更正:初版脚本未解析条目状态位图,把 Erased 物理残骸误报为有效键;实测 4 条残骸状态位全为 `0b00`(Erased),该键在 §6.9 五自测结束时已 `erase_key` 逻辑删除,无需再清理,见下"八"〕**;③WiFi 驱动任务实测地址 `0x3fcd9854`（core0/prio 23/栈 3584B,内部 SRAM）;④架构 §7.2 已补指向。

**八、app_storage 启动顺序提前 + NVS 工具状态位修正（2026-12-02 午后）**：①`main/main.c` 把 `ESP_ERROR_CHECK(app_storage_init())` 从 `app_event_init()` 之后提到 `app_main` 的 `ESP_LOGI` 之后（板级初始化之前）,`storage_task` 成为 app 层第一个创建的任务;同步调整原"app_net 最早期启动"注释措辞。**#27 上板复核通过**:`storage_task ready @1244ms` 早于 LVGL 任务 @1873ms / `app_net` @1963ms,`app_net` 的 `heap[before-init]=120211 → after-init=96679`,`esp_wifi_init` 无 `0x101 NO_MEM`,WiFi sta 正常启动、`phy_version 711`、flush 40ms 级、`alarm engine ready (0 enabled)`、零 Guru/assert;热点未开导致的 `wifi disconnected, retrying` 属环境、非缺陷。②`tools/nvs_scan.py` 补条目状态位图解析（页偏移 32–63,每条目 2 bit 低位在前,`0b10`=Written 才列入;出处 `nvs_flash/nvs_partition_tool/nvs_parser.py` + `nvs_constants.h`）,修正 `st_test` 误报:有效键从 31 回归 **30 个**（WiFi 26 + PHY 3 + `ll/alarms` 1）;重读 dump 复核三方数据完好、`alarms` 仍为 32B 全零快照。`st_test` 的物理残骸按 NVS 日志式语义等 GC 回收,**不为它额外擦写 flash**。③零临时代码、bin 仍 `0x2cdd80`;文档同步 PROJECT_MEMORY #49/数据地图、架构 §5、进度本节与 §8。

**九、任务栈搬 PSRAM 第一步验收记录（2026-12-02 下午,省内存第④项;代码已入正式固件）**

- 范围:新建公共 helper `components/bsp_common/bsp_task.c/.h`,`bsp_common` CMake 加 SRCS;`main.c`（slow_tick 3KB）/`app_motion.c`（motion 3KB）/`app_power.c`（pwr_key 2KB）三处 `xTaskCreate` 改为 `bsp_task_create_psram_stack(...)`,app_motion/app_power 的 CMake `REQUIRES` 加 `bsp_common`（#44 纪律）。LVGL 主任务与 swdraw 未动;`storage_task`（flash 专用,必须内部栈）不动;sdkconfig 未改（`CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM=y` 早已开启）。
- helper 语义:栈 `heap_caps_malloc(MALLOC_CAP_SPIRAM)` 运行时分配,TCB 用调用方的静态 `StaticTask_t`（内部 .bss,~160B/任务）;`xTaskCreateStatic`=不钉核,与原 `xTaskCreate` 亲和性一致;PSRAM 分配失败回退内部 RAM 栈（原行为,打 WARN）,绝不 abort。头注释写死红线:栈在 PSRAM 的任务不得调用任何走 flash 驱动的 API（§6.8）,存储一律经 app_storage,任务须定期让出 CPU。
- 约束审计:三任务体及其调用的各 tick（clock/alarm/timer/power）无直接 `nvs_*`/`esp_partition_*`/文件系统调用（全工程 grep,仅 app_storage.c 直接调 nvs）;`bsp_power_shutdown` 只拉 SYS_EN;ESP_LOG 走 UART。搬后各任务体头注释已注明约束。
- 上板（COM9;临时探针挂 slow_tick 前 10 拍,量完即撤、固件已还原;WiFi 未连热点,基线与搬后同环境）:

| 项 | 搬前（基线） | 搬后 | 差 |
|---|---|---|---|
| 稳态内部堆（t=6~10s） | 105,671 | **113,907** | **+8,236**（3 栈合计 8,192,余为块对齐/布局） |
| 开机以来最低水位 | 100,475 | 103,787 | +3,312 |
| 最大连续块 | 43,008 | **49,152** | +6,144 |
| PSRAM 空闲 | 8,055,256 | 8,047,052 | −8,204 |
| slow_tick 栈位置 | sp=0x3fcd5ab0（内部） | sp=0x3c3134b0（PSRAM）✓ | — |

  开机日志三行 `bsp_task: task 'pwr_key'/'motion'/'slow_tick' stack in PSRAM (2048/3072/3072 B @ 0x3c30…)`;`flush perf` avg 39~40 / max 41~42ms 与基线同级;motion/app_power/slow_tick 日志照常,零 Guru/assert/复位;用户目视验收:翻转方向自适应 ✓、时钟走时 ✓。
- 顺带校准:同口径下 12-01 稳态 110,443 → 今日搬前基线 105,671,差 4,772B 即 `storage_task`（4KB 栈+队列+同步对象）的净开销,"五"里挂的"精确净开销待同口径复测"就此销账。
- 构建插曲:首版 `bsp_task.h` 只 include `task.h`,在 main.c 里先于 `FreeRTOS.h` 被引入 → 编译报错;头文件改为自给自足（PROJECT_MEMORY #50）。
- 还原:撤探针后 bin `0x2cdec0`（较搬前干净版 `0x2cdd80` +320B = helper 代码+日志字符串+3 个静态 TCB）,重烧 COM9,开机日志零 `probe` 行（随后同日闹钟通知修复合并烧录,板上最终 bin `0x2cdf70`,见 §8）。**余下可搬**:LVGL 主任务 8KB（`bsp_lcd.c` `xTaskCreatePinnedToCore` 一处改 helper）→ 上板看 flush perf;swdraw 8KB（LVGL osal `lv_freertos.c` 的 `xTaskCreate`,需 vendor 补丁带 LocalLife 注释）;IDF 系统任务（sys_evt/esp_timer/Tmr Svc/ipc×2/IDLE×2 共约 13.3KB）由 `xTaskCreate` 动态创建,栈永远内部 RAM,不可搬。**〔2026-12-03 后记:LVGL 主任务已搬入（钉核变体,flush perf 同级,见"十一"）;swdraw 暂缓（PROJECT_MEMORY #53）;系统任务不可搬结论不变〕**

**十、下一步搬栈的内存预算与连续块讨论备忘（2026-12-02 晚,纯讨论,无代码改动）**

> **2026-12-03 后记**:本节预测多数已被"十一"实测修正——LVGL 主任务搬后 before-init +9.4KB;**"搬走两栈的洞不相邻、最大块未必变大"不成立**,堆布局探针实测最大连续块 48K→94.5K（LVGL 栈腾出的洞与尾部大块合并了）;三档手段（顺序设计/预留占位）暂不需要;swdraw 为"暂缓"而非"最后搬"（#53）。以下保留当时讨论原貌。

- 预算:LVGL 主任务 8K + swdraw 8K 搬入后,同口径稳态内部空闲约 113,907+16,384 ≈ **130KB**（连续块只增不减,以搬后实测为准;实际还会多几百字节的块对齐）。语音引入粗算:ESP-SR 65~78K + I2S DMA 缓冲 6~12K（只能内部）+ 语音/TTS 任务栈 16~32K（模型若经 `esp_partition` 加载则栈须留内部）≈ 90~120K——130KB 够用不宽裕,余 ~10~40K。**130KB 不是天花板**:本节"一"可省项里 LVGL 内存池搬 PSRAM（~56~62KB）、沙漏画布 32KB、屏幕 SPI 中转 22.5KB 均未动,真要再腾理论上可到 240KB 级。
- 两个搬法的代价:LVGL 主任务（`bsp_lcd.c` 一处改 helper）——渲染热路径的栈落 PSRAM,**flush perf 须上板实测**（通用负载实测慢 1%,渲染路径未测）,且从此 LVGL 任务不得碰 flash 驱动（当前满足:NVS 已全改道 storage_task,字体/开机图为 CPU 直读映射地址;今后 UI 代码须守此条）;swdraw 需改 vendor `lv_freertos.c` 的 `xTaskCreate`（带 LocalLife 注释）,或关绘制线程省 8K 但失并行渲染（不建议）。
- **最大连续块的机制**:空闲块释放时由 TLSF 堆自动合并（三小任务那轮 43K→48K 即此）,问题是永久占用块夹在中间把空闲区切碎——当前空闲 114K 里整块只有 48K,其余 ~65K 是散落小洞（WiFi 连接过程/`net_init` 栈 4K 自删/`main` 退出 3.5K 等临时块释放留下）。按启动时序推测,搬走 LVGL/swdraw 栈腾出的 16K 洞夹在显示驱动与事件总线之间,**不与尾部 48K 相邻——总量 +16K 但最大块未必变大**。
- 让连续块变大的三档手段:①**先看布局**——临时探针 `heap_caps_print_heap_info(MALLOC_CAP_INTERNAL)` 打印各空闲块地址+大小,一眼看出谁隔开了谁,不猜;②**顺序设计**（#27 的延伸）——永久大块先分配挤前部、临时块后分配落尾部,释放后在尾部合并成整块（如 `net_init` 4K 临时栈改静态或更晚创建）,零风险、收益几 K~十几 K 看布局;③**预留占位**——启动早期（WiFi init 前）从内部堆 `malloc` 攥住一大块,各模块初始化完再释放,ESP-SR 上场即有整块;最有效也最 hacky,闭源 ESP-SR 不能指定堆,这是唯一能给它留整块的办法。
- **明日（2026-12-03）计划**:搬 LVGL 主任务栈 → 上板看 flush perf;**同一次烧录顺带打堆布局探针**,拿真实地址再决定是否动启动顺序或上占位;swdraw 最后。

**十一、LVGL 主任务搬 PSRAM 栈（钉核保持）验收记录（2026-12-03,代码已入正式固件）**

- 范围:`bsp_task.h/.c` 新增**钉核变体** `bsp_task_create_psram_stack_pinned()`——`xTaskCreateStaticPinnedToCore` 创建、PSRAM 失败回退 `xTaskCreatePinnedToCore`（回退也保核参数,不改变调度行为）;`bsp_lcd.c` LVGL 任务创建改走该变体（`LVGL_TASK_CORE`=0 保持钉核,栈 8KB 进 PSRAM）,任务体头注释补零 flash 红线;`bsp_lcd` CMake 已有 `bsp_common` 依赖,未动。**为什么必须钉核变体而不能套不钉核版:LVGL 原是 `xTaskCreatePinnedToCore(core 0)`,直接套不钉核 helper 会顺手丢掉钉核语义——将来 ESP-SR 语音推理上 core 1 时 LVGL 可被调度器放上 core 1 与之抢核,界面卡顿且难排查（架构 §5 双核分工）。搬栈不改调度,一次只动一个变量。**
- 上板（COM9,临时堆布局探针,量完即撤;WiFi 未连热点,与 12-02 基线同环境）:

| 项 | 12-02 基线（未搬 LVGL） | 12-03 搬后 | 差 |
|---|---|---|---|
| `heap[before-init]` | 120,211 | **129,603** | **+9,392**（8,192 栈本体+对齐） |
| `heap[after-init]`（WiFi 扣完） | 96,679 | 106,071 | +9,392 |
| 开机最低水位 | 94,623 | 104,015 | +9,392 |
| flush perf | avg 39~40 / max 41~42ms | avg 39~40 / max 41~42ms | **同级,渲染热路径落 PSRAM 无感知** |

  确认行 `task 'LVGL' stack in PSRAM (8192 B @ 0x3c301ea4, core 0)`;稳态四栈合计在 PSRAM（LVGL 8K+slow_tick 3K+motion 3K+pwr_key 2K=16K）;零 Guru/assert/复位;闹钟 1 enabled、触摸计数正常。
- **堆布局探针结论（实测推翻 12-02 预测）**:WiFi init 前内部空闲共 6 块——15,956 / 7,780(RTC) / 12 / 32,024 / 12 / **94,548 @ 0x3fcd25b8**。最大连续块 **48K→94.5K,接近翻倍**,LVGL 栈腾出的 8K 洞与尾部大块**合并了**（12-02 预测"洞不相邻、未必变大"不成立）;129.6K 空闲中整块占 73%。§6.9 十的三档手段（顺序设计/预留占位）暂不需要,语音引入时再复测。
- 探针踩坑记（PROJECT_MEMORY #52）:第一版探针在 `heap_caps_walk` 回调里直接 `ESP_LOGI` → 开机循环 abort。根因:walk 持堆锁执行回调,printf 惰性初始化 newlib 锁要 malloc,持锁临界区内分配失败→abort。**walk 回调里只准收集到静态数组,walk 结束后再打印。**改两段式后一次通过。
- 探针已撤、正式固件重建重烧:bin `0x2ce0d0`,启动零 `heap_probe` 行,`before-init=129,811` 同口径,板上固件与仓库一致。
- **swdraw 8KB 暂缓（2026-12-03 用户拍板）**:正确性无障碍——主任务 PSRAM 栈与 swdraw 内部栈混跑已当日实测（协作走任务队列/完成信号量/帧缓冲等共享区,无一经过任务栈;写 flash 关 cache 窗口两核同停,栈位置不引入不对称）;不搬则 vendor 补丁风险整个消失,稳态停在 129.8KB。**激活条件:语音实测真差这 8K 时再打补丁**。补丁纪律三件套（届时执行）:①补丁头部 LocalLife 大注释（改什么/为什么/日期）;②升级或重装 LVGL 前必须 grep `LocalLife patch` 锚点确认补丁仍在（managed_components 重装会静默还原补丁）;③开机日志 `task 'swdraw' stack in PSRAM` 行是生效标志,该行消失=补丁被冲掉需重打。补丁只换 `lv_freertos.c` 的任务创建行（栈/优先级/参数不动）,搬后以 flush perf avg 39~40ms 不退为验收判据。IDF 系统任务栈（sys_evt/esp_timer/ipc/idle 约 13.3K）由 IDF 动态创建,不可搬。**任务栈搬 PSRAM 主题就此收官:四任务 16KB 迁入,稳态 129.8KB/最大连续块 94.5K 落档**。
- 已确认（2026-12-03）:启动日志 `alarm engine ready (1 enabled)` 系**用户自加闹钟**,非异常——顺带构成一次真实 UI add 同步写路径的运行验证（本轮未触碰 app_alarm/NVS 写路径）。

**十二、RASET 窗口服从性实验复盘（2026-12-03,六轮 v1~v6,悬而未决）**

- **背景与动机**:AXS15231B 官方手册 V0.5（乐鑫镜像 PDF,已提取入库 tools/）P21 命令表标注 RASET(2Bh) 支持 QSPI,另 PTLAR(30h/31h) 局部区命令、RAMRDC(3Eh) 读回、90° 旋转(列≤360)均在列;乐鑫 issue #666（esp-iot-solution,2026-11 官方回复）:"驱动按面板厂商当年建议设计成全帧流,欢迎实验反馈"——S1.7"RASET 无效"的旧结论实验细节无档案,值得重验。若 RASET 服从,Y 向局部刷新解锁,对 JS 小脏区场景收益大。
- **六轮实验全记录**（临时固件,验毕全部撤除,正式固件零污染;每轮烧录+复位观察+照片像素分析）:v1/v2 背光漏开+手动命令流→渐亮渐密条纹（异步 tx_color 与命令交错）;v3 双带自校验设计（生产路径蓝带+RASET 绿带）→仍花;v4 与正式固件同 init（2 条）→仍花;v5 完整复刻 panel_io 含 DMA 完成回调+信号量同步+RAMRD/RAMRDC 读回判据→**tx 全部成功但读回全 FF**（读路径 QSPI 下不可用:驱动 rx_param 实现只有 octal 模式加 MULTILINE,quad 走单线屏不响应;手册 P21 读命令列也确实不含 QSPI）;v6 红青双路标+中间绿带（拍照自动判定,消除方向歧义）→照片红块铺满全屏、无青无绿无黑区——**写命令提交成功≠屏正确执行窗口**,生产路径块落位也异常（该现象与正式固件正常显示矛盾,未能解释）。
- **诚实结论:悬而未决**。三方证据冲突:手册说支持/官方说欢迎验证/六轮实验拿不到干净判据。客观验证路径（RAMRD 读回）在 QSPI 形态下不存在,视觉判据被显示异常污染,**串口+肉眼手段已到边界**。S1.7"RASET 无效"旧结论的置信度也因本轮 v3~v6 的异常现象而**下降**（当年实验条件同样无从查证）。
- **若将来重启此实验的前置条件**:①需要**逻辑分析仪或示波器**抓 QSPI 总线（确认屏对 RASET 的响应时序）;或②向 AXS/乐鑫索要 QSPI 窗口写参考时序;或③改用 **DSPI/DBI 接口形态**验证读回（手册读命令列含 SPI/DBI）。工具不变则结论不会变。
- 教训入 PROJECT_MEMORY:#55（裸搭显示管线的异步竞态）、#56（读回判据先验路径可用性）。今日刷新率路线的"局部刷新收益打折"表述保持（CASET 可用/RASET 待裁决),若 RASET 将来证实服从,§6.9 待办那条的收益上限相应上修。

**十三、屏幕异常事故复盘（2026-12-03 午,实验善后不当引发,已完全恢复）**

- **事故链**:§6.9 十二的 RASET 实验 v1/v2 给屏发送驱动内置 32 条默认 init（含 Gamma/电压配置 0xC4/0xC5/0xD7~0xDD）→ 屏模拟状态被打进异常态（竖条纹）→ **实验收尾未安排屏恢复步骤**（第一责任）→ 用户报花屏。
- **恢复过程三轮**:v1（SWRESET+32 条重配+纯色循环）用户确认"条纹几乎没了"（部分恢复）;v2 引入**Deep Standby**——手册 1.5.5 只说"host 发特殊序列"未给字节,我拼凑进入序列发送→**屏进入深度待机且无法退出**（RESX 退出脉冲经 TCA9554 转发,深度待机下够不到屏）→全黑;期间还有两个叠加失误:背光占空比传反（`LCD_PWM_MODE_255=0xff-255=0` 是"砍 255"=全暗,当最亮用）+ 板复位方式用错（RTS 单脉冲对本板无效,1200bps 法才触发硬复位,导致两次"假复位重播"、拿日志误导用户在盯黑屏）。
- **最终解药**:**整板彻底断电**（拔 USB 静置后重上电）→ 深度待机电源域状态清除 → 正常固件亮屏,用户确认正常显示。软件手段（SWRESET/全 init/RESX）对深度待机无效——深度待机是电源域状态,唯一退出路径是断电。
- **教训（三条,比实验本身值钱）**:
  1. **实验动了屏的配置类寄存器,收尾必须带恢复步骤**（对照屏正常态的 init 重放+目视验收）。本轮事故根因就是缺这步。
  2. **手册未给的字节不许拼凑**。Deep Standby 进入序列是我猜的,直接把屏送进挂死。外部设备的状态改变命令,没有权威字节序列就不发。
  3. **"屏恢复正常"的判据只能是用户的眼睛,不是串口日志**。日志滚着"颜色循环中"但背光反了照样全黑;固件日志正常 ≠ 设备正常。此判据规则与背光宏语义（`LCD_PWM_MODE_*` 是"砍掉量",砍 255=全暗,用前必查宏的数学含义）一并入 PROJECT_MEMORY #57。
- 整改:恢复/实验类固件的收尾序列里加"屏 init 重放+纯色自检"步骤模板;显示类结论一律以目视验收为准,日志只做辅助。

**十四、LittleFS 大文件接口落地验收记录（2026-12-03 午后,存储第二阶段,代码已入正式固件）**

- 范围:①`partitions.csv` 加 storage 分区（data/littlefs,**3M @ 0xC10000** 显式 offset——按架构 §7.4 2026-12-01 拍板布局落地:factory 保 8M、0x810000~0xC10000 预留 4M 供将来 factory 扩 12M 不动 storage、尾部 960K 机动）;②`main/idf_component.yml` 加 `joltwallet/littlefs ^1.23.1`（组件注册表现行版,IDF5.5 支持,managed_components 拉取）;③`app_storage.c/.h` 扩展 LittleFS 接口——**VFS 挂载点 `/store`,全部 FS 操作仍经 storage_task（内部 RAM 栈,flash 纪律不破）**:同步 `file_write`（整文件覆盖,w+b）/`file_read`（按容量读回,实际长度写回）/`file_delete`/`file_size`,语义与 NVS 接口同构（5s 超时/超时后不得假定未写/数据入队前拷内部 RAM,调用方缓冲可 PSRAM,契约①③）;单次载荷上限 `APP_STORAGE_FILE_MAX_RW=512KB`,更大由调用方分块;路径强校验 `/store/` 前缀;④CMake REQUIRES 加 `joltwallet__littlefs`。
- 关键时序修正（构建插曲）:第一版 LittleFS 挂载在 `s_init_done` give **之后**——`app_storage_init()` 返回与 FS 就绪之间存在窗口,自测插在窗口里全部 INVALID_STATE。修正:**挂载挪到 give 之前**,init 返回时 NVS+FS 就绪状态同时确定。挂载失败不阻断 NVS（FS 接口降级 INVALID_STATE,应用按"无大文件存储"运行,JS 资源缺失仅影响扩展功能）。
- 上板（COM9,临时自测 write→size→read 回比对→delete→size,验完即撤）:五判据 **ALL PASS**（写 8192→size 8192→读回 8192 逐字节 OK→删除→再查 NOT_FOUND）;`littlefs mounted at /store: total 3072 KB`;首次烧录自动格式化成功;闹钟引擎/WiFi/堆水位零异常。自测撤除后正式固件重建重烧 bin `0x2d6ce0`。**〔收工复核（2026-12-03 晚）:HEAD 增量重建得 bin `0x2d6910`（−976B）——075ed2a 后零代码改动、sdkconfig 与 defaults 42 项零偏差、无调试开关残留,差异来自当时烧录的中间状态与最终提交略有不同;已重烧,启动日志 before-init 128,107 / 四栈 PSRAM / littlefs 3072KB / flush 39~40ms 零异常,板上固件=仓库 HEAD〕**
- **内存代价实测:仅 ~1.7KB**（before-init 129,811→128,107）——LittleFS 元数据+VFS 注册的内部 RAM 开销,远低于预估;JS/大文件存储已就绪,语音预算不受影响。bin 增量 +35KB（0x2ce0d0→0x2d6ce0,LittleFS 组件+接口代码）。
- 语义注记:`format_if_mount_failed=true`——分区无文件系统时自动格式化（首次上板即此路径）;未来 factory 扩 12M 时 storage 起址不变,无重格式化风险（§7.4 设计兑现）。

**十五、LVGL 对象内存迁 PSRAM 验收记录（2026-12-04,U8 配网第二天,代码已入正式固件;用户点名详记,坑表见 PROJECT_MEMORY #65/#66）**

- **触发**:U8 配网第二步上板——设置→网络面板、扫描列表、密码键盘页写完烧录,用户一点热点名就卡死、偶发重启。
- **定位（三步,约 20 分钟）**:①150s 串口抓取复现:点击后 5s `task_wdt: Task watchdog got triggered … IDLE0 (CPU 0) … CPU 0: LVGL`,回溯每 5s 重印;②`xtensa-esp32s3-elf-addr2line -pfiaC -e build/10_LVGL_V9_Test.elf` 解码:LVGL 任务停在 `lv_event_add`（misc/lv_event.c:178 `lv_array_push_back`）← `lv_obj_add_event_cb` ← `key_make`（ui_panel_network.c:287）← `kb_create` ← `row_cb` ← `lv_indev_read` ← `lv_timer_handler`;③反汇编 `lv_event_add`:`call8 lv_malloc` → `bnez a10` → NULL 则 `42023ee0: j 42023ee0` 自跳,即 `LV_ASSERT_NULL` 的默认处理 **`LV_ASSERT_HANDLER=while(1)`**。结论:**`lv_malloc(12)` 返回 NULL——LVGL 内存池耗尽,断言把 LVGL 任务原地挂死,CPU0 IDLE 饿死**（任务看门狗只打印不复位,`CONFIG_ESP_TASK_WDT_PANIC` 未开,所以表现是"卡死"）。
- **根因是池子太小,不是泄漏**:LVGL 对象吃的是 LVGL 自带的内置 TLSF 池（`CONFIG_LV_USE_BUILTIN_MALLOC` + `LV_MEM_SIZE_KILOBYTES=64`,可用 **61,028B**,静态 .bss 在内部 RAM）,与系统堆无关。`lv_mem_monitor` 实测池账:

| 时点 | 池剩余 | 本次开销 | 折算 |
|---|---|---|---|
| 开机 7 页 UI 建完 | 30,012 / 61,028（最大块 29,980） | 31,016 | — |
| 扫描列表 12 行建完 | 12,008 | 18,004 | ≈1.5KB/行（每行 4 对象,锁图标 2 个小矩形） |
| 释放列表后建键盘页（31 键 + 顶行 4 对象） | 10,444 | ≈19.6KB | 每键（可点击 label）≈600B |

  三者叠加 31+18+19.6 ≈ **68.6KB > 61KB**,必死。先做了不碰配置的止血（开键盘前 `lv_obj_clean` 释放列表行）验证可行,但余量只剩 ~10KB,天气页/蓝牙页一来必再撞,于是上方案决策。
- **决策（用户拍板方案 A,2026-12-04）**:
  - A（采用）:LVGL 内存全走 PSRAM——`CONFIG_LV_USE_CUSTOM_MALLOC=y`,分配器外部实现。收益:池不再占内部 RAM（**反而释放 61KB 内部 RAM**,正好留给后面的蓝牙协议栈）;8MB 随便用。代价:对象元数据在 PSRAM,渲染时多几次 cache miss,需实测帧耗时。
  - B（否决）:内置池加大到 128KB。最省事但内部 RAM 余量从 ~100KB 掉到 ~35KB,蓝牙阶段大概率不够。
  - C（未选）:只瘦身对象（列表 3 对象/行、键盘用 btnmatrix）——btnmatrix 不支持不等宽键,且 61KB 下怎么瘦都只剩几 KB 余量,治标。
- **实现**（三处,均已入正式固件）:
  1. `sdkconfig`:`CONFIG_LV_USE_BUILTIN_MALLOC` 关、`CONFIG_LV_USE_CUSTOM_MALLOC=y`;**sdkconfig 不入库,同步写进 `sdkconfig.defaults`**（否则重建 sdkconfig 会退回内置池）;`LV_MEM_SIZE_KILOBYTES/LV_MEM_ADR` 随依赖失效。
  2. `components/bsp_lcd/lv_mem_psram.c`（新）:实现 `lv_mem_init/lv_mem_deinit`（空,IDF 堆早已就绪）+ `lv_malloc_core`（`heap_caps_malloc_prefer(size, 2, SPIRAM|8BIT, INTERNAL|8BIT)`,PSRAM 用尽退内部,不直接 NULL）+ `lv_realloc_core`（`heap_caps_realloc(p, size, MALLOC_CAP_8BIT)`,原块在哪个堆就留哪个堆）+ `lv_free_core` + `lv_mem_monitor_core`（PSRAM 堆整体统计,`max_used` 用自带 s_used/s_max_used 记账=LVGL 自身峰值）+ `lv_mem_test_core`。线程:LVGL 调用已由 bsp_lcd_lock 串行化,heap_caps 自身线程安全,不加锁。
  3. `components/bsp_lcd/CMakeLists.txt`:加源文件 + `target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_mem_init")`——本组件排 lvgl 之前、bsp_lcd.c 不引用新文件符号,不加 `-u` 静态库单遍扫描回不去,链接报 `undefined reference to lv_malloc_core`。
  - 构建踩坑（PROJECT_MEMORY #66）:自定义模式还要自己给 `lv_mem_init/lv_mem_deinit`;IDF 5.5 的 `heap_caps_realloc` 是 3 参;`lv_txt_get_width` 在 9.5 不存在,文本测宽改 `lv_text_get_size().x`。
- **上板验收（COM9）**:

| 项 | 12-03 基线（内置 61KB 池） | 12-04 迁 PSRAM 后 | 差 |
|---|---|---|---|
| `heap[before-init]`（WiFi 初始化前内部空闲） | 125,299 | **189,111** | **+63,812** |
| `heap[after-start]`（WiFi 启动后） | 101,615 | 165,427 | +63,812 |
| LVGL 可用内存 | 30,012 / 61,028 | **8,018,712 / 8,384,144**（PSRAM 堆整体,含绘制缓冲/任务栈） | 不再是约束 |
| flush perf（主页局部刷） | avg 39~40 / max 41ms | avg 39~40 / max 40~41ms | 同级 |
| flush perf（全屏翻页压测十几趟） | — | avg 40 / max 41ms | 无退化 |
| 配网全流程 | 卡死 | 扫描 15 AP → 键盘输错密码 → 再输对 → CONNECTED;重启 `cred loaded` → 8.6s 拿 IP → 13.2s 对时 | 零 Guru/assert/看门狗 |

- **风险与纪律（写进 PROJECT_MEMORY #65 与 §1a）**:①cache miss 实测无感,加重绘页面（动画/大图/天气）时继续盯 flush perf;②**ISR 禁碰 LVGL 对象/堆**——flash 写/擦期间 PSRAM 不可访问;已核本项目 lv_tick 走 esp_timer 任务回调、flush 完成 ISR 只给信号量,无暴露面,立为硬约束;③慢性泄漏:8MB 下漏一点几天才现,靠分配器记账 + 三处日志（开机/建列表/建键盘）看趋势;④`LV_ASSERT_NULL` 仍是 `while(1)`,改 `abort()`（崩了能重启、有现场）待用户拍板 → **2026-12-07 已改,见 §8 当日记录**。
- **顺带的内存卫生（保留）**:键盘按键用可点击 label 而非 button+label（一键一个对象,省一半）;开键盘前先释放扫描列表行;扫描列表上限 12 行。
- bin `0x2dbca0`（HEAD `e62817b` 提交后重建复核并重烧:开机 `App version: e62817b`,`cred loaded` → 9.0s CONNECTED,零 Guru/assert/看门狗;板上固件=仓库 HEAD）;文档同步 PROJECT_MEMORY #65~#72、§1a 两条约束、§2 24~27 条、内部 RAM 总账 2026-12-04 更新。

**十六、夜间主题覆盖层 U12 验收记录（2026-12-07,代码已提交 `c6859e6`;坑表见 PROJECT_MEMORY #73~#79;末尾"当晚追加"是电量显示三版试做后停用的记录）**

- **用户的定义（先聊后做）**：夜间模式是**一个覆盖所有页面的主题**——进入后深色夜间页盖住整屏（不论当前在哪一页），亮度同时切夜间档;**触摸一下 → 页面拿开、底下页面原样恢复** + 正常亮度;日间主题 = 现有页面不动。我最初理解成"每页各换一套配色"并抛了调色板重构选项表，被叫停——按用户描述的机制做最简单的覆盖层即可（PROJECT_MEMORY #73）。
- **机制（`app_ui.c` `night_layer_*`）**：top layer 上建整屏 640×172 深色页（`#080A0E`,与其他页同色）;进入/退出 = 订阅 `LL_EV_NIGHT_MODE` 持锁显隐（app_power 先切背光再广播,页面与亮度同一时刻切换）,**拿不到锁丢弃 + 常驻 1s `night_poll` 读 `app_power_is_night()` 自愈**（开机那次事件在 WiFi 连接期间必 DROPPED,实测 260ms 后自愈到位）;夜间页可点击（当时无回调）→ 吃掉退出那一下触摸,底下页面不被盲操作（2026-12-14 起层上挂 `PRESSED`→`lv_indev_wait_release`、`PRESS_LOST`→补记活动时间,见 §8 当日行）;`ui_gesture_owner_mark()` 防层上横滑翻页;**z 序 = top layer 创建序**:夜间页最先建 → 小夜灯白层、响铃横幅在其上（实测:夜间页显示期间正好有一条 18:00 闹钟触发,`ALARM_FIRED` 事件在夜间层 shown 之后正常处理,无异常;画面按 z 序在其上,未单独目视）;隐藏时 1s timer 挂起,显示时复位秒门控立即重绘;底层页面 timer 不停,拿开即最新数据。
- **夜间页内容（用户逐轮真机定稿,共四版）**：

| 版 | 内容 | 用户反馈 |
|---|---|---|
| ① | 沿用 v1:64px 时间居中偏左 + 日期/星期/闹钟数 + 电池 | 先确认机制 OK |
| ② | 192px 时间"铺满屏高" + 两侧各两条信息（日期/星期/下一条闹钟/电池） | "字体太大了不协调…其他信息都去掉,只显示时间" |
| ③ | 160px 时间几何居中,只有一个时间 | "上移一点"（+7px）;再"上移一样的距离"（+7px → y=11） |
| ④ | 冒号单独抬 18px | "可以了" |

- **版式定稿值**：`font_noto_num_160`（行高 122,数字墨迹 ~75×120 占屏高 70%,等宽 adv 88.8px）;时/冒号/分**三个定宽 label**（宽 186/48/186,关于 x=320 对称:时右对齐、冒号居中、分左对齐）,y=11（上留 9、下留 41）;冒号 label y 再 −18。冒号每秒闪成空格（空格 adv 35.8 < 冒号 44.5,不定宽就会抖）;每秒只重绘冒号,时/分按分钟。**冒号为什么低**:Noto 的冒号按正文排,墨迹 −2~85,数字墨迹 −2~120,中心差 18px → 抬到中心齐平（PROJECT_MEMORY #74/#75）。
- **192 → 160 的取舍**：192px 时 `HH:MM` 宽 480、两侧各只剩 80px,日期/闹钟文字贴着数字;用户嫌大后直接去掉两侧信息改 160。192 字库文件已删（用户点头）,`tools/fonts/gen_fonts.sh`+README 记 160 命令;**字库工具链**：便携 node v22 + lv_font_conv 1.5.3 + NotoSansSC 装在 `tools/fonts/.tools/`（gitignore,不入库,换机重建约 5 分钟,README 有步骤）。
- **开机行为（"听你的"项,来回一次）**：我先做成"开机就在时段内 → 界面一出来就是夜间页"（`app_power_init` 空闲计时视作已满 + `app_power_night_recheck()` 在 UI 建好前判一次 + `app_clock_init` 末尾先读一次 RTC）,实测 5.29s night on / 5.44s UI 就绪即夜间页;**用户看真机后改回**:"开机先正常显示页面,夜间模式打开了就 30s 后进入" → 撤掉前两处,保留 app_clock 开机首读（主页时钟卡开机头一秒不再 `--:--`）。定稿实测:5.44s UI 就绪进主页（夜间层隐藏）→ 32.5s `night mode on` → 32.6s `night layer shown`（事件路径 60ms 跟上,无 DROPPED）。
- **顺带：下一条闹钟进引擎**（`app_alarm_next(now,&h,&m)`）:做夜间页"下一条闹钟"时把算法放进 app_alarm（按与 tick 相同的周几规则在 7 天内找最近）,主页时钟卡 🔔 行也改用它——原时钟卡只比时刻不看周几,周五晚上会把工作日闹钟当成"下一条"。夜间页后来去掉闹钟行,引擎接口与时钟卡修正保留。
- **上板验收（COM9,bin `0x2e70e0`）**:日志——开机 → 正常主页 → 30s 进夜间页 → 触摸退出（16s 时用户那一下,`night mode off` → `night layer hidden` 同帧）→ 再 30s 进入;夜间页显示期间闹钟触发正常;flush perf avg 39~40/max 41ms 与落地前同级（夜间页显示时底层主页卡片 timer 仍在跑,每秒仍有局部重绘,未见变慢）;零 Guru/assert/看门狗。用户目视:夜间页版式（四轮调整后"可以了"）。响铃横幅/小夜灯盖在夜间页之上、横幅可停——按 z 序与事件日志确认,用户未单独目视这两项。需求升 V1.4/交互规范升 V1.11（7.5）/架构升 V1.1。
- **过程踩坑**：①`app_alarm.h` 用了 `bsp_rtc_datetime_t` 但没包含头 → 全工程引用者编译失败,补 `#include "app_clock.h"`;②抓日志时 PowerShell `*>` 相对路径按 PowerShell 自己的 cwd 解析,而 bash cwd 还停在 `tools/fonts` → 日志写进了工程根目录,我读的 `build/net_log14.txt` 是 12-04 的旧文件,差点误判"板子跑了旧固件"（看 `App version`/`Compile time` 才发现）——**读日志先核文件 mtime 和 `App version` 行**;误写的根目录日志已删;③`App version` 是 git describe（提交后重建才会变,本地改动带 `-dirty`）,`Compile time` 是 app 描述结构的编译时刻,**版本串没变的增量构建不会更新它（当天五次构建一直停在 16:00:09）,不能当固件新旧判据**;④esptool 复位后 USB-Serial-JTAG 重新枚举,COM 口会消失 1~2s,probe 开头要重试。
- **当晚追加:夜间页电量显示,三版试做后停用（未采用,代码保留）**。起因:用户"夜间模式左下角显示个电量信息吧,不然会忘记充电",我赞成并给了方案,先沟通后做:

| 版 | 做法 | 真机结果 |
|---|---|---|
| ① | 左下角 16px 弱化灰 `🔋 87%`（充电带 ⚡,≤3.30V 红,变了才重绘） | 用户:"看不到呀,太小了"——夜间亮度 10%,小字+灰字不可见 |
| ② | 用户提想法:左右各一列 8 根柱子竖直排列。我先复述理解（中心对称点亮:中间 2 根=≥5%、4 根=≥20%、6 根=≥80%、全亮=满电;越低越亮）并列 5 个待定细节,用户逐条定（6 根档改 80%、其余"听你的"、不管充电状态、尺寸可以）后实现;查日志发现插电 CV 期电压 4179↔4188mV 在"满电"线 4180 上每秒抖（电量 90↔100 翻）,加了迟滞防柱子闪 | 用户看了后改口径 |
| ③ | 按用户新口径:与时钟同色不变色、从下往上点亮（不再中心对称）、线性刻度（亮根数=电量÷12.5 向上取整:≥90% 全亮,只剩 1 根=还有 10%）、灭的留 12% 暗底;防抖改成"连续 3 秒不同才切换"（线性刻度下迟滞会让显示滞后一根） | 用户:"感觉不协调"——**停用** |

  停用方式:整段代码（控件/电池快照/`night_batt_refresh`/建柱循环）包进 `app_ui.c` 的 `#define NT_BATT_BARS 0` 开关,开关关时留一个空的 `night_batt_refresh()` 让两处调用点不用改——**置 1 即恢复,不需要其他改动**;已实测开关=1 编译零告警、bin `0x2e7300` 与停用前一致;开关=0 时 bin `0x2e70f0`（比提交的只显示时间版 `0x2e70e0` 大 16B,空函数与调用残留）、LVGL 池余量 8,016,708 与只显示时间版相同（柱子对象没有分配）。夜间页最终仍是用户此前验收过的"只显示时间"版。定稿值留档在交互规范 7.5,坑表 PROJECT_MEMORY #79。

**十七、电源键短按进入夜间模式 U12b 验收记录（2026-12-08,代码已上板验收;需求升 V1.5/交互规范升 V1.12/架构升 V1.2）**

- **起因**:小雪说夜间模式很好看、很精简,用户想加个交互一键进入。用户要求"你先理解我们再聊"——复述理解 + 列 8 条待定细节,两轮核对定稿。核对中用户纠正一处、优化一处:①"手动进、触摸退了之后就退了,不要再 30 秒自动进"（我最初按"退后照旧 30s 再自动进"理解）;②开机误触——我原提"开机先等按键松开",用户提"开机 3 秒后再监听不就行了",查代码成立且更简单,按用户的做。
- **定稿规则**:
  - 进入:KEY1 短按（确认按下→确认松开 <800ms）立即进入,不看夜间开关与时段;已在夜间（不论来源）无动作;小夜灯亮着无效。
  - 退出:手动进入的**只有触摸能退**——短按不退、开关关不退、时段外/时段结束都不退。自动进入的照旧（触摸退/关开关退/时段外退,退后 30s 可再自动进）。
  - 退出之后:~~手动进的被触摸退出 → **本次夜间时段内不再自动进入**（静音标志 `s_night_auto_mute`,仅在退出时仍处时段内才置）;出时段清除 → 下一次进入时段恢复自动;改开关/改时段也清（防时段设成全天时静音永不解除）。白天手动进了又退 → 不置静音,不影响晚上照常自动进。~~ **〔2026-12-14 修订：该静音规则已取消（`s_night_auto_mute` 删除）——长时段如 16:00-08:00 下按过一次电源键再摸屏退，整晚 16 小时不会自动进（出时段才清,时段设成全天则要改开关/时段才清），用户实测拍板改为摸屏退后若处于时段内且开关启用则 30s 后照常自动进入，见 §8 当日行〕**
  - 短按/长按分界:按住满 2s 关机（不变,按住到点即触发）;800ms~2s 之间松手不动作;长按已触发过关机（USB 供电关不掉）后本次按压不再当短按;**开机 3s 后才响应按键**。
  - 原规划"电源键短按=亮屏/息屏切换"作废（入口被占;息屏未实装,入口待定）。
- **实现（只改 `components/app_power/app_power.c/.h`）**:
  - 宏:`KEY_POLL_MS` 100→20、`KEY_DEBOUNCE_N` 2（40ms 消抖）、`KEY_SHORT_PRESS_MS` 800、`KEY_BOOT_GUARD_MS` 3000。
  - 状态:`s_night_manual`（本次夜间是手动进的）、`s_night_auto_mute`（本次时段内静音自动进入;**2026-12-14 已删**）。`night_set(bool on, bool manual)` 加来源参数,日志 `night mode on (manual)`;新增 `night_enter_manual()`。
  - `night_tick()`:手动进入的在最前 return（只有触摸能退）;自动进入条件加 `!s_night_auto_mute`;不在时段内清静音。`app_power_notify_activity()`（触摸）退出手动夜间时,若仍在时段内置静音并打日志。`app_power_set_night_enabled/window()` 清静音。**〔以上静音相关三条 2026-12-14 已随 `s_night_auto_mute` 一并删除,现行为:触摸（不论自动/手动）立即退出并重计 30s〕**
  - `key_task()` 重写:开头 `vTaskDelay(3000)`;KEY1 连续 2 次采样一致才认按下/松开;确认按下起计时,确认松开时 <800ms → `night_enter_manual()`（日志带实测时长）;按住 ≥2s → `bsp_power_shutdown()`,`long_fired` 标记防重复（替代原 `hold_ms = -1000000`）。BOOT 键逻辑不变,只是累加步长随轮询改 20ms。
  - 顺带盖住的既有隐患:原 key_task 无开机保护,电池模式开机时手指按久了,软件一起来就计长按、2s 后直接关机——现在要按住超过约 5s（任务启动约 2s + 保护期 3s）才会。
- **上板验收（COM9,bin `0x2e72f0`,较 HEAD +512B,构建零告警）**:开机日志正常（32.5s 自动进入夜间 → 41.2s 触摸退出,与 U12 行为一致）;用户先关夜间开关、把时段拨到 18:00-08:00（上午十点多,时段外）,65.7s `KEY1 short-press (60ms)` → `night mode on (manual)` → `night layer shown`——**开关关 + 时段外仍能手动进入**成立,60ms 级短按被 20ms 轮询 + 消抖准确采到。其余项（再短按不退/触摸退/退后不自动进/长按日志/死区）为用户真机目视验收 ✓（"我感觉可以了"）。开机头 2 秒日志因 USB 重新枚举丢失,属正常（#77）。
- **可复用的设计要点**:①"短按"必须在**松开时**判定,"长按"按住到点即触发,中间留死区——否则"想关机但手早松了"会变成误触发短按功能;②按键轮询粒度要匹配最短事件——100ms 轮询对 60~300ms 的短按不够,提到 20ms + 连续 2 次一致消抖;③同一状态（夜间模式）有多种**进入来源**且退出规则不同时,用"来源标志"区分,不复制一套状态机;④"本次不再自动"类静音标志必须有明确解除条件（出时段/改设置）,否则特殊配置（时段=全天）下会永不解除〔2026-12-14 注:静音机制本身已取消,此条作为通用设计要点保留〕。

**十八、声音第一版（S3 音频驱动 + 两档音量 + 提示音,U10a）验收记录（2026-12-10,代码已上板验收;需求升 V1.6/交互规范升 V1.13/架构升 V1.3）**

- **起因与范围（用户定）**:"我现在只想你仅仅把音频的驱动调好,声音的界面能够给 2 个滑动的条能够调整声音的大小,分别代表系统的音量大小和闹钟的音量大小,然后给个基本的嘀嘀嘀嘀嘀嘀的声音临时接到闹钟和倒计时中,闹钟到了就响,倒计时结束了也提示,倒计时的声音大小接到系统音量大小中"。白噪音+动画想放到 JS 里做,以后再说。
- **驱动 `bsp_codec`（新组件,约 120 行）**:I2S0 发送通道（STD/16bit 时隙,mclk 7 / bclk 15 / ws 46 / dout 45,`user_config.h` 新增 `PIN_I2S_*`）+ ES8311（I2C 总线 0 @0x30,从模式）;库 `espressif/esp_codec_dev ==1.3.6`（经代理 reconfigure 拉取,`managed_components` 入库）,`sdkconfig.defaults` 只开 `CONFIG_CODEC_ES8311_SUPPORT`。**不搬厂商 codec_board**——其 `codec_init.c` 无条件 include 已被 IDF 5.5.4 删除的 `driver/i2c.h`,原样编译不过（#83）。功放使能 = TCA9554 PP7（`bsp_exio_set_ns_mode`,此前从未被调用）,库的 `pa_pin` 置 -1（#84）（2026-12-11 补:`bsp_exio_init` 即拉低 NS_MODE,此前开机到 `bsp_codec_init` 之间功放是开的;`bsp_codec_init` 进来也先关,出声前开、收尾后关）。DMA 8×240 帧 = 120ms,单声道每段 480B,共 3.8KB 内部 RAM（#86;2026-12-11 补:I2S 发送通道 init 即按"单声道 + 左声道槽"初始化,与 `esp_codec_dev_open` 的最终配置相同——DMA 缓冲开机起就是这份、常驻不释放,首次出声不再重分配;此前按双声道 init,首次出声前占约 7.5KB,库首次 reconfig 才缩成 3.8KB）。库的 `open` 固定先 disable,故 open 前先 `bsp_codec_i2s_wake()` 预使能,消掉每次出声一条的 `E i2s_common` 日志（#85）。
- **`app_audio` 实体化**:播放任务（PSRAM 栈 6KB,钉 core 1,prio 3）+ 8 项请求队列,入口 beep/preview/stop 只入队;set_vol 只改内存并把落盘请求交给 storage_task。提示音程序合成:2.5kHz 正弦、每声 100ms、首尾 5ms 淡入淡出,节奏"嘀嘀嘀 嘀嘀嘀"（一轮 2.5s,末尾长间隔为循环时的轮间停顿）;三种请求——闹钟循环（闹钟音量档）/倒计时一轮（系统档）/试听一声,优先级 闹钟循环 > 倒计时一轮 > 试听。会话 = 功放开 → 200ms → codec 上电 → 300ms → 响 → 尾音静音 + 等 DMA 放空 160ms → codec 掉电 → 200ms → 功放关;1s 内又有请求不开合。两档音量 NVS `ll/audio`（2B,默认 100/100 用户定;滑条松手异步写）。20ms 一块写 DMA。
- **事件接入**:`app_alarm_stop()` 里新增广播 `LL_EV_ALARM_STOPPED`（手动停与 30s 超时自停共用）;app_audio 订阅 `ALARM_FIRED`（循环）→ `ALARM_STOPPED`（停）;`TIMER_FIRED`（响一轮）。事件回调只入队。
- **声音页 `ui_page_sound.c/.h`**（2026-12-14 注:一级声音页当日已迁入设置→声音面板 `ui_panel_sound.c/.h`,原文件删除;下列为 12-10 第一版的落地记录）:一级"声音"占位页换成真页——左上"声音"标题 + 系统音量/闹钟音量两行（标签 x18、滑条 x138 宽 416 高 10、数值 x570 右对齐）;拖动 200ms 一声试听、松手保存、只点没拖不写（2026-12-11 补:拖动中音量即时生效——`app_audio_set_vol_live` 只改内存不落盘,松手才落盘;试听用所拖那一档的音量,闹钟滑条试听=闹钟音量;闹钟响着时拖闹钟滑条,下一声"嘀"就是新音量）;滑条挂拖动归属标;布局见交互规范 4.7（留档）。
- **爆音（本轮最费事的一处）**:首版按"codec 先上电稳定 → 再开功放"做,**开头必有一声"啪"**（用户听出）,结尾没声。读原理图确认功放是 NS4150B（CTRL 使能 + Bypass 脚,输入端耦合电容 + 150K/10K 电阻网络）后判断:功放一开,内部偏置要从 0 跳到电源的一半,而 codec 输出已偏在 1.65V,落差被功放原样放大;是直流瞬态,不经过音量档。靠分析定不下来的是"反过来会不会只是把'啪'挪个位置",于是**做了一版对比固件**:收到第一个请求（用户拖一下滑条）后跑两段——B 段"先功放 → 2s → codec → 1s → 嘀嘀"、C 段同顺序但开关动作离发声更远——请用户听。**用户答"B、C 全干净"** → 顺序固化。等待时间由对比用的 2s/1s 收到 200/300ms（首声延迟约半秒）,正式版用户复听:**"A 没有、B 可以"**（无"啪"、延迟可接受）。对比代码已删。教训 #82;流程规矩见 §7"听感类问题怎么定"。
- **过程中改掉的另两处设计失误**（#87）:①试听最初复用"一轮"提示音,后一轮把前一轮截断、首尾相接变成长音 → 单独做成"一声嘀 + 100ms 间隔";②自检钩子在播放任务里"先发一声 → 睡 3 秒 → 再发一声",两声挤在一起 → 改为用户触发。
- **上板验收（COM9,bin `0x2f38b0`,较上一版 `0x2e72f0` +49.4KB,分区余 63%,构建零告警）**:
  - 驱动链路:`ES8311: Work in Slave mode` → `codec ready: I2S0 tx mclk 7 bclk 15 ws 46 dout 45` → 首次出声 `STD Mode 1 bits:16/16 sample_rate:16000` / `Open codec device OK`,播放无 write 错误。
  - 声音页:用户来回拖两根滑条,试听约每 200ms 一声、松手 `async nvs write done: ll/audio`、复位后读回所设值 ✓。
  - 倒计时:60 秒结束 `TIMEOUT!` → `beep mode=0 slot=0`（系统档一轮）✓。
  - 闹钟:用户设 18:41 单次闹钟;串口侧只见重启后该条已从列表消失（"响完即删"已落盘）,触发那一刻不在抓包窗口内——响铃与停铃以用户真机验收为准（"4 对的"）✓。
  - 用户原话:"20 秒后有声音""开头有啪的声音 结尾没有""出厂都默认 100 吧""4 对的";顺序定稿后复听"A 没有、B 可以"。
  - 资源:内部 RAM before-init **187,639**（12-08 为 188,943,−1.3KB）、got-ip 约 **149.0KB**/最低 144.5KB（12-08 为 159,335,−10.3KB:I2S DMA 3.8KB + 驱动与库结构 + audio 任务）——got-ip 数字取自当日同代码另一轮抓包（最终固件那次开机首扫 `AP_NOT_FOUND`、10s 退避后 15.2s 才连上,落在抓包窗口外,属既有六态机的正常重试）;LVGL 池 free **8,005,500**/8,383,848（12-08 为 8,016,708,−11.2KB,声音页对象替代占位页）;flush perf avg 39~40 / max 40~44ms 不变。
  - **2026-12-11 复测**（收工自查修正后:试听音量跟手/功放开机即关/I2S 改单声道 init/夜灯冻结/滑条命中区;`E:\_llclean` 全量干净构建,bin `0x2f3960`）:内部 RAM before-init **187,751**、after-init 159,851、after-start 159,615（最低 157,795）、got-ip **152,951**/最低 148,519——**较 12-10 的 got-ip +3.9KB,就是 I2S 改单声道 init 省下的那半 DMA 缓冲**（12-10 按双声道 init,首次出声前占 7.5KB）;LVGL 池 free 8,004,748/8,383,824;flush perf avg 39~40 / max 40~42ms;自测固件实测会话前后内部堆 155,851→155,851,首次出声 DMA 缓冲不再重分配。详见 §8 当日行。
- **可复用的设计要点**:①出声链路的**开关顺序是硬件决定的契约**,不是可以按直觉调整的实现细节——拿不准就做对比实验让耳朵定;②短提示音不必进固件资源表,程序合成几十行、改频率/节奏只动一个宏;③"会话"把上下电、音量同步、请求抢占收在一处,入口永远只是入队;④会话保持时间要匹配重开成本:重开半秒就保持 1s。
- **遗留**:白噪音/音乐/动画（正式声音中心,稿 05,用户想放 JS 里做）;录音 ES7210 未接;固件资源表里的正式铃音。若将来嫌首声半秒延迟,可评估"功放与 codec 常开"（空闲电流估约 10mA 量级,器件手册口径,未实测）。

**十九、JS 引擎选型实测与运行时落地（2026-12-22;探针源码已归档 `tools/experiments/app_js_spike.c`,`components/app_js/` 现为正式运行时;选型已定 QuickJS-NG——用户当日拍板"听你的"）**

**目的**：回答"JS 引擎在这块板上吃不吃得消",给"天气 / 声音动画用 JS 做"定底座。两个候选同批对比——①MicroQuickJS（`makgordon/esp-mquickjs` 0.2.1,个人维护,ES5 严格子集,堆是创建时传入的一块固定缓冲）;②QuickJS-NG（`espressif/quickjs-ng` 0.14.0,乐鑫官方,完整现代 JS,默认分配器走 `malloc`）。

**探针做法**（`app_js_spike.c`）：开机 15s 后起一个任务,堆在 PSRAM、栈在 PSRAM（64KB;第 3 步最小界面绑定时改成 16KB,归档件就是这个版本）,两个引擎共用同一份 ES5 测试脚本——编译执行、C 调 JS（带状态连调两次）、`JSON.parse` 一份 ~2.5KB 的仿 Open-Meteo 天气数据 ×20、整数 / 字符串 / 数组三个基准（答案与 C 里算的核对）、造 3000 个对象后连做两次 GC、释放后看堆回不回基线。QuickJS-NG 另验现代语法、自己注册的 C 函数、async / Promise 任务队列。抓日志 = 烧录后用 PowerShell `System.IO.Ports.SerialPort` 读 COM9 45~55s。

**编译期占用**（对比 HEAD 基线 bin `0x2f3c00`:代码 843,960 / rodata 2,102,516 / DIRAM 191,663）:

| | MicroQuickJS `0x313f30` | QuickJS-NG `0x38d030` |
|---|---|---|
| 固件增量 | +131,888B | +627,760B |
| 其中代码 / rodata | +111,348 / +20,896 | +525,920 / +99,004 |
| 静态内部 RAM（DIRAM） | +420B | +3,172B |
| 分区余量 | 62% | 56% |

（分段数字量自第一版探针,定稿版只多了优先级改动与一行日志。两版自研代码零告警。）

**板上实测**（探针任务优先级 1;两个引擎各烧一次,基准答案都与 C 核对一致,释放后 PSRAM 都回基线。基线:内部空闲 158~161KB / 284~286KB,PSRAM 空闲 7,939,7xx / 8,388,608）:

| 指标 | MicroQuickJS | QuickJS-NG |
|---|---|---|
| 初始化 | 0.56ms | 22.0ms |
| 内部 RAM（全程最大占用） | 0.4KB | 0.5KB |
| PSRAM 堆 | 固定 256KB 缓冲,一次占满 | 初始化后 69KB;脚本 + 天气对象后 89KB（1,274 块） |
| 编译 + 执行 ~4KB 脚本 | 17.0ms | 41.5ms |
| `JSON.parse` ~2.5KB | 5.24ms / 次 | 6.65ms / 次 |
| 整数循环 100 万次 | 5,562ms | 2,691ms |
| 字符串拼接 1000 次 | 103ms | 33ms |
| 数组 push + 求和 1 万次 | 170ms | 105ms |
| 新建 3000 个对象 | 89ms | 499ms |
| GC（带垃圾 / 只走存活对象） | 2.85 / 0.95ms | 2.28 / 2.40ms |
| C 调一次 JS 函数 | 0.34~0.37ms | 0.32~0.40ms |
| 任务栈实际最多用了 | ≤2.5KB | ≤6.3KB |
| JS 跑着时的 flush perf | avg 40 / max 42ms | avg 40 / max 42ms |
| 现代语法 / async 任务队列 | 无（ES5 子集） | ✓（`ok 8-9-42-3-7`;Promise 0→5） |

**结论**：①**两个都过线**——引擎常驻内部 RAM 都不到 1KB（线是 20KB）、GC 停顿 ≤3.3ms、优先级放低后界面不受影响（flush 40ms 不变）,flash 也不是约束。②**建议选 QuickJS-NG**：整数循环快 2 倍、字符串快 3 倍,语言完整,运行期注册 C 函数是常规做法,乐鑫维护;代价 = flash 多约 480KB、初始化 22ms、新建对象慢 5 倍。MicroQuickJS 的长处是省（flash 132KB、堆定长不碎片、起来 0.5ms）,短处是只认 ES5 严格子集、**C 函数只能写进预编译标准库表**（加一个原生接口就要重新生成标准库）、回收时对象会移动（C 侧得走句柄）。③**速度口径**：这块板上 JS 大约每秒 18~37 万次简单循环,解析一份天气 JSON 要 5~7ms——做"取数 → 解析 → 规则 → 更新几个控件"够用,**每帧的重逻辑不能放 JS 里**（25fps 一帧才 40ms）。④"C 调一次 JS 函数 0.2~0.4ms"偏慢,原因未查,做界面绑定时专门量。

**踩坑**：探针最初用优先级 3——MicroQuickJS 版死循环把 `slow_tick` 饿了约 3s,里面读 RTC 的 I2C 超时 → `ESP_ERROR_CHECK` abort,板子进重启循环;同优先级的 QuickJS-NG 版没崩,但界面单帧从 40ms 涨到 771~934ms。降到优先级 1 后两版都稳、界面不受影响（PROJECT_MEMORY #101）。另:`JS_DumpMemory(ctx, 1)` 是逐对象打印,一刷上千行,抓满 55s 都没打完——探针里已去掉。

**第 3 步:最小界面绑定（2026-12-22,用户"听你的"定了 QuickJS-NG 之后做;MicroQuickJS 的依赖与 managed 组件已删,`dependencies.lock` 同步）**。先做了一版"JS 任务每次拿 LVGL 锁直接改控件"（3a）,上板发现界面一忙、每次锁交接都让显示任务画满一帧,连续改到第 19 轮 JS 就拿不到锁（200ms 超时）;改成"JS 只往队列里写要做什么,一个 LVGL 定时器在显示任务里按帧（30ms）统一应用"（3b,探针当前内容）,同样三项对照:

| 指标 | 3a 直接拿锁 | 3b 入队、显示任务应用 |
|---|---|---|
| C 调一次空 JS 函数（现查全局 / 提前存函数值） | 4.56 / 1.85µs | 4.35 / 1.87µs |
| JS 建 10 个 label | 328.69ms | 3.93ms（控件随后由显示任务创建,300ms 后核对已建好） |
| 每秒一轮:改 10 个 label + 挪 1 个（最小 / 平均 / 最大） | 5.56 / 14.40 / 56.78ms | 1.56 / 1.76 / 2.76ms |
| 连续尽快改 100 轮（最小 / 平均 / 最大） | 第 19 轮锁超时中止;前 18 轮 4.21 / 82.56 / 187.72ms | 100 轮全完成:0.89 / 1.84 / 2.61ms |
| 对照:只拼 10 段文字、不碰界面 | 1.29ms / 轮 | 1.71ms / 轮 |
| 队列 | — | 应用 1,176 条、丢 0 条;界面最终文字核对正确 |
| 期间的 flush perf | avg 40 / max 56ms | avg 40 / max 57ms |
| 任务栈（64KB → 16KB）最多用了 | — | ≤6.4KB |

**第 3 步结论**：①第 2 步记的"C 调一次 JS 要 0.2~0.4ms"是单次测量的噪声,连测 1000 次是 2~5µs,可忽略;②一轮"改 10 个 label"的时间几乎全是 JS 拼字符串（约 1.3~1.7ms,数字转字符串偏慢）,入队本身每轮只多 0.1~0.2ms;③**别的任务改界面必须走"入队 → 显示任务按帧应用",不能让 JS 任务自己去拿 LVGL 锁**（PROJECT_MEMORY #102）;④16KB 任务栈够用。当时屏幕上那块深色面板和 10 行字就是这步探针画的,测完自动删（板上早已换成正式运行时固件,不再有这块面板）。

**后续进度（2026-12-22 当天）**：
- ✅ 探针换成正式运行时 `app_js`（用户"提交推送,接着做第 1 项"之后做）:一个 `js` 任务（优先级 1 / PSRAM 栈 16KB / 引擎堆在 PSRAM、上限 256KB）跑全部 JS,别的任务只经作业队列叫醒它;原生接口五组 `console` / `sys`（事件、定时器）/ `net`（异步取网页）/ `store`（NVS 命名空间 `js`）/ `ui`（入队 → LVGL 任务按帧应用）;脚本 `/store/js/main.js` 优先、否则内嵌 `scripts/main.js`。探针源码归档 `tools/experiments/app_js_spike.c`。
- ✅ 接口文档 `设计/JS运行时与脚本接口.md` V0.1（线程模型、护栏、接口表、事件表、写法约束、待定项）→ 有网实测后升 V0.2。
- ✅ 架构升 V1.4（§3 / §5 任务表 / §7.2）、开发规范 §7 加"脚本层用 JS"的边界。
- ✅ 有网实测 + 板上脚本加载实测（用户开热点后）:接口文档升 V0.2,数据与改动见下面"有网实测"一段。
- ✅ 收工自查:代码审查翻出三个真 bug（同一事件重复订阅被顶掉、定时器清自己再重挂被误杀、未接住的 Promise 不记日志）等,已修并上板冒烟;八路逐章审计更正约 50 处文档（见下面"收工自查"一段）。运行时与实测随 `40ec58c` 提交,自查随 `2f2e2ed` 提交。
- ✅ 收工复核:HEAD `2f2e2ed` 全量干净构建重烧,`App version: 2f2e2ed`（无 -dirty）;开机 / 联网 / 对时 / 夜间层正常,内存数字与自查前一致（§8 顶行）。**板上现在就是这版。**
- ⏳ 待定项（接口文档 §7）要和用户定;天气 JS 版。

**正式运行时上板自检（2026-12-22,临时自检脚本,验完换回默认脚本）**:`pass 8 fail 0`——存储读空键 = null、异步写后读回、没网时 `net.fetch` 返回 false 且不发请求、坏 URL 抛异常、`ui.label` / `ui.show`、`setTimeout`、`setInterval`、Promise 微任务都通;界面每秒改 3 个 label 期间 flush perf 仍 avg 40 / max 42ms;`nightMode` 事件在 32.7s 送到脚本;自检后引擎堆 80.7KB / 1,193 块。**踩坑**:回调里 `clearInterval` 自己 → 当场把正在执行的函数释放 → `JS_Call` 里 LoadProhibited 重启;修法 = 回调执行期间被要求释放的,等调用返回再放（PROJECT_MEMORY #104）。

**有网实测 + 板上脚本加载实测（2026-12-22 傍晚,用户开了热点;临时自测脚本 + 临时 `__t.*` 自测接口,验完已换回默认脚本、临时接口已删）**：

| 测了什么 | 结果 |
|---|---|
| HTTPS 取 JSON（Open-Meteo 北京,`current=温度/湿度/天气码`） | 成功,正文 419 B,一次 5.1~6.9 秒;两个同时在途也都成功、数据正确 |
| 内部 RAM（连上网、对完时后空闲约 155KB） | 一个 HTTPS 连着时剩约 108KB（占约 47KB:任务栈与 HTTP 客户端约 15KB + mbedTLS 约 32KB）;两个同时剩 60~65KB;纯 HTTP 每个约 15KB;全部结束后回到 155KB,没漏 |
| 并发上限 | 第 3 个 HTTPS、第 5 个请求都被拒并抛异常（请求没发出去）;4 个慢请求同时在途 10 秒,JS 的 1 秒定时器一格没断 |
| 大页面 | 按 8192 字节截断并标记 truncated（JS 里 `body.length` 是字符数,中文多时是 8044,正常） |
| 404 / 明文 HTTP | 404 → `err = "http 404"`、不给正文;`http://www.baidu.com/`（明文,不带 s）→ 200、拿到 8KB 页面 |
| 域名不存在 | `request failed (ESP_ERR_HTTP_CONNECT)`,第一次 1.1 秒,之后一次只要 51 毫秒 |
| 连不上（192.0.2.x 测试地址） | 10.0~10.1 秒超时报错,三个并发各差 10 几毫秒 |
| `Date.now()` | 对时后是真实时间 |
| 界面 | 全程 flush perf avg 40 ms;两个 TLS 握手撞在同一时刻偶发单帧 45~48 ms |
| 板上脚本超限（33,002 B） | `W script /store/js/main.js too large (33002 B > 32768), using embedded`,开机照常 |
| 板上脚本正常（165 B） | 改跑它;脚本在顶层抛异常只记日志（带 `main.js:4:11`）,界面 / 联网 / 对时都不受影响 |
| 板上脚本自删 | 下次开机回到内嵌脚本（568 B） |

**实测中改的三处**:①`net.fetch` 原来允许 4 个 HTTPS 同时在途——4×47KB 远超空闲量,而且 TLS 的内存是任务起来之后才申请的、调用的那一刻拦不住 → 加"HTTPS 同时最多 2 个"的硬限制,第 3 个抛异常（PROJECT_MEMORY #105）;②运行时找 `/store/js/main.js`,但全工程没人建过 `/store/js`——`fopen("w+b")` 不建父目录,这条加载路径原来谁也放不进脚本 → `app_storage` 新增 `app_storage_dir_create()`,运行时开机先建目录;板上脚本超限时补一条告警（PROJECT_MEMORY #106）;③取网页失败时日志里的 `internal free` 没采样（显示 0）→ 成功、失败两条路径都采。**另一个发现**:写文件是整块载荷先拷进内部 RAM,33KB 的脚本在两个 HTTPS 在途时写入失败（`ESP_ERR_NO_MEM`）;挪到没取网页时一次写入成功（从开始拼字符串到写完约 0.3 秒）。**换回默认脚本后的正式固件**:bin `0x3c7b90`（3,963,792 B,比上一版 `0x3c7810` 多 896B;收工自查更正——原写成 3,963,536 B / 640B,是我把十六进制换算错了）,DIRAM 不变,分区余 53%;开机日志与上一版一致（568 B / 77,368 B,连上网后 `net state -> 2` 送到脚本,flush 40ms,零异常）。收工自查的代码改动合入后,**最终固件 = HEAD `2f2e2ed` 的全量干净构建**:bin `0x3c7fb0`（3,964,848 B,比 `0x3c7b90` 多 1,056B）,DIRAM 仍 195,439,分区余 53%;开机日志同上,复核明细见 §8 顶行。

**追问:HTTPS 的内存能不能改到 PSRAM（2026-12-22 傍晚,用户问;只查了配置和 IDF 5.5.4 源码,没上板实测）**。结论 = **能,是一个配置开关**。
- **现状**:`CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC=y`（IDF 默认）,mbedTLS 的所有分配都落内部 RAM（`components/mbedtls/port/esp_mem.c` 的 `esp_mbedtls_mem_calloc`）;`CONFIG_MBEDTLS_DYNAMIC_BUFFER` 没开,每个 TLS 会话固定占收 16KB + 发 4KB;`CONFIG_MBEDTLS_SSL_KEEP_PEER_CERTIFICATE=y`,握手后对端证书还留着约 4KB。所以"一个 HTTPS 占约 47KB 内部 RAM"的构成是:TLS 收发缓冲 20KB + 对端证书约 4KB + 握手过程的临时量约 8KB（这三块归 mbedTLS,共约 32KB）+ 任务栈 12KB + HTTP 客户端零碎约 3KB（后两块不归 mbedTLS）。
- **开关**:`CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`（menuconfig: Component config → mbedTLS → memory allocation strategy）。改后 mbedTLS 的分配全走 PSRAM、没有内部回退。按构成推算,一个 HTTPS 的内部占用从约 47KB 降到约 15KB;取网页任务栈也搬 PSRAM 后（§6.8 12-17 补充:HTTPS 不碰 flash 驱动,可搬）约 3KB——**推算,未实测**。
- **S3 的硬件加密支持缓冲在 PSRAM**（已核源码）:`components/soc/esp32s3/include/soc/soc_caps.h` 里 `SOC_PSRAM_DMA_CAPABLE=1`、`SOC_AES_SUPPORT_DMA`、`SOC_SHA_SUPPORT_DMA`;`port/aes/dma/esp_aes_dma_core.c` 和 `port/sha/core/sha.c` 对 PSRAM 缓冲有分块、对齐、cache 回写的处理,AES 那边的注释写"PSRAM 缓冲最坏仍有 4MB/s"。
- **代价**:①安全——IDF 的 Kconfig 说明写"推荐内部";S3 若开了 flash 加密（PSRAM 随之加密）放 PSRAM 也安全,本工程没开（`CONFIG_SECURE_FLASH_ENC_ENABLED` 未设）→ TLS 的密钥落在 PSRAM。对天气这类公开数据无所谓;真正敏感的 WiFi 密码本来就在没加密的 NVS 里,不算新增暴露面。②速度——加解密走 PSRAM 会慢,相对一次 5~7 秒的网络耗时预计可忽略,待实测。③读写 flash 期间 PSRAM 整体不可访问:硬件加密引擎正从 PSRAM 取数时撞上写 flash（比如正在存设置）是否安全,只读源码确认不了,要靠实测。
- **建议**:现在不急（天气脚本同时只要 1~2 个 HTTPS）,**语音阶段（S4）开始前做**——语音最吃内部 RAM,取一次网页能省约 30KB。做法 = 改一行 `sdkconfig.defaults`、全量重编、用上面的自测脚本重跑,量内部占用和耗时;好就保留并把 HTTPS 并发上限放宽,不好就改回去。已记入 §6.2 待办。

**收工自查（2026-12-22 晚）**——用户说收工后,八路只读审计（进度文档三段 / PROJECT_MEMORY / 架构 / 需求 + 交互规范 / 接口契约 + 天气 + UI 跟踪 / 代码审查）逐章对照代码,翻出的问题全部改掉:
- **代码（代码审查那一路找到的,临时冒烟脚本上板逐项验过,验完已还原默认脚本）**:①同一事件 `sys.on` 订两次,第二次悄悄顶掉第一次并漏两个句柄槽（总线按处理函数去重）→ 改成每个事件只能订一次,第二次抛异常（PROJECT_MEMORY #110）;②一次性定时器在回调里"清掉自己再重挂"会被当场杀死,脚本静默停摆 → 到期作业带代次、释放前认回调句柄（#111）;③Promise / async 里没接住的异常原来不记日志 → 装未处理拒绝跟踪,`JS_ExecutePendingJob` 返回 -1 也记（#112）;④`net.fetch` 的临时任务优先级 4 → 1（#108;复测握手那几帧 flush 最大值 44~45ms,只略好,按原则保留）;⑤取网页结果投回作业队列被丢会永久占槽 → 最多等 1 秒重投（#109）;⑥建 `js` 任务失败原来静默返回成功 → 记日志降级,init 失败时释放已分配的队列和表;⑦零碎:超长 URL 的报错文案、chunked 响应的截断标志、`ui.*` 吞掉"转数字"时的异常、启动定时器失败不回收槽位、三处死代码（没人投的作业类型、只加不读的计数器、存了不用的定时器句柄）;⑧`tools/serial_capture.ps1` 改成带状态的 UTF-8 解码。
- **冒烟结果**（临时脚本,一次开机全过）:重复订阅被拒 `on(netState): already subscribed`;清自己再重挂的定时器连跑 5 次、直接重挂 4 次、周期定时器自清 3 次都正常;两条没接住的 Promise 错误都有 `unhandled promise rejection` 日志,正常链路照常;超长 URL 报 `url too long (max 239 bytes)`;`console.log` 截到正好 159 字节;两个 HTTPS 并发 5.7 / 6.9 秒、超时那条 10.0 秒;全程零异常,flush perf avg 40ms。
- **文档（其余七路,合计约 50 处）**：①需求 / 交互规范 / 架构 11 处——电源键"开机 3 秒后才响应"按实况写成约 5 秒（任务上电约 2 秒才启动 + 保护期 3 秒）、导航"V1.0 定稿"实为 V0.9、小夜灯关系的指针、架构四层图 / 事件表 / tools 清单补 `app_js` 与它的动态订阅、"待定"补第 5 条;②PROJECT_MEMORY 8 处——#27 现状、#47 补 `js` 命名空间、#102 的 30ms / 33ms、背光约束补小夜灯例外、WiFi 静态 RX"4→2"应为 10→2（核 git 历史）、ISR 行补 JS 入队、SRAM 账本表补失真说明、`js` 行的空串删除;③接口契约 11 处——URL 约束、文字 47 字节截断、`ui.label` 队列满抛异常、闹钟 / 倒计时事件载荷给数字、"10 秒"是单次超时、`console.log` 159 字节、空串同步删除、显示任务归属、取网页任务优先级、重复订阅只能订一次、HTTPS 并发上限的来历;④进度文档 18 处——依赖表按 `dependencies.lock` 的版本并补两个间接依赖、组件数 23、`espressif__*` 7 个、§6.2 两条待办的真实状态、§6.3"窗口写已实现未烧录"的旧状态、§6.4 诊断页的现在时、§6.6 COM4 说明、§6.8"任务栈全在内部 RAM"的旧实况（现为 6 个任务 38KB 在 PSRAM）、§6.9 十九标题与两处叙事、§6.9 六末与 §6.2 合并层条目补 `js` 命名空间、`bin 0x3c7b90` 的十进制换算（我算错了 256 字节）、§7"计划外问题只报告不动手"的过期规矩、天气待办的"板上未测"。

---

## 7. 开发规范

**语言选择（2026-11-10 定）**

| 层面 | 规范 |
|---|---|
| **自研代码** | **一律用 C**（ESP-IDF C 风格）：main、全部 `app_*` 功能组件、`bsp_*` 板级封装。**2026-12-22 起有一个例外:跑在 `app_js` 上的业务脚本用 JS**（QuickJS-NG）——脚本只做"取到数据之后的解析 / 规则 / 决定显示什么"，系统能力（取网页、落盘、界面应用）仍由 C 以原生接口提供;运行时本体 `app_js` 是 C。分工与接口见 `设计/JS运行时与脚本接口.md` |
| **第三方库/SDK** | **现成 C++ 库/SDK 直接可用**，不重写（乐鑫组件、厂商库等） |
| **对接方式** | 若 C++ 库需深度集成，写一层 **C 封装接口**（extern "C"）供自研代码调用 |

**理由：** 维护者熟悉 C、不熟悉 C++——保证自研代码可读、可自主修改与排错；同时不放弃现成的 C++ 资源。

**文档同步三步规矩（2026-11-20 立,两次"记录不全"教训；2026-11-21 增第四步）**

任务收官时必做（缺一即账没平）：
1. **变更记录追加**——进度文档 §8 按日追加（一直在做,勿断）。
2. **状态区回扫**——进度 §5 大表行状态/日期、§6.2 待办勾销、各文档**版本号引用**（UI 跟踪头部与 §2 的"规范 V1.x/架构 V0.x"等）。变更记录是追加型,状态区是回填型——只追加不回填会累积陈旧（实测积压 5 天的"未开始"行）。
3. **关键词残留 grep**——用本次变更的核心词（如"竖放→翻转"）扫全部自有 md,表格行/概述条款最易漏。
4. **收工前全面自查**——用户说收工时,按当前进度检查**所有文档**是否同步（不只是本次任务涉及的;实现完成的要在架构组件树/跟踪 U 行/需求变更记录标注;临时方案的"临时"性质要在关键约束标注）。逐文档核对而非只查 PROJECT_MEMORY。**2026-12-08 补:逐文档 = 逐章节**——此前自查都是"围绕当天改动"扫关键词和相关状态区,12-07 自查后 12-08 通读仍查出 18 处从未对过代码的早期章节（PROJECT_MEMORY #80）。做法:每份文档按章节顺序过;设计稿性质的章节（架构 §11x/§13 风险表、需求各模块、规范各页）逐条对照代码标"实况/已消解/未实装/已作废";组件树/引脚表/任务表这类结构事实按实际目录与代码核。**回答"文档是否最新"必须基于内容核对——git 干净、mtime 新 ≠ 内容正确。**

**并：声称"已记录/记入教训"前必须已写入文件——说了不等于记了。**

**改文件前的确认范围（2026-11-23 立；2026-12-03 收窄；2026-12-11 再放宽）**

- **方案经用户点头后（"可以/听你的/开始吧"），方案内的代码/文档/注释改动直接做**，改完在总结里列清单，不再逐文件报原文；收工自查发现的不符同样直接改、总结里列出。
- **计划外发现的问题（不在当前任务范围的 bug / 不符）：2026-12-11 起同样直接处理**（用户当天明确"一切操作，不要再让我确认"，见 §8 12-11 行），改完在总结里单列"计划外改动"，让用户知道动过什么；只有下面这类破坏性操作仍先问。
- **仍须先问**：不可逆或影响硬件的操作——删文件、擦 flash、改 `partitions.csv`/`sdkconfig.defaults`、动屏配置寄存器的实验（PROJECT_MEMORY #57 铁律）。
- **提交 / 推送**：用户说"提交/推送/收工"时直接做（含 push），未提则不主动 commit。
- 背景：2026-11-23 WiFi 内存档案对账时未经确认就夹带改动了 PROJECT_MEMORY，被用户叫停——被叫停的是"夹带计划外改动"，不是改文件本身；原"任何改动先报原文"一刀切在长任务里产生大量无效往返，2026-12-03 用户要求提高自动化，按此收窄；2026-12-11 用户再给全授权。配套：`.claude/settings.local.json` 放行 Edit/Write 与构建烧录模板命令；Bash 规则是逐段匹配——多步可以串联，别用变量 / heredoc / `cd … &&` 开头，git 用 `-C` 加绝对路径（PROJECT_MEMORY #95）。

**听感类问题怎么定（2026-12-10 立,来自开头"啪"声）**

爆音/杂音/响度这类**只能靠耳朵判断**的问题，不要靠推理替用户下结论，也不要一版一版试：
- 把候选方案（开关顺序、等待时长、音量曲线…）做成参数，**一版固件里分段各放一次**，段与段之间用不同的响声次数区分（如"嘀嘀"两声一段、"嘀嘀嘀"三声一段）；
- 触发时机交给用户（如"到设置→声音面板拖一下滑条才开始"），别按开机时间自动跑——用户没在听就白跑了；
- 请用户回答"哪一段有问题"，一轮出结论；自检代码验收后删除。
教训来源：PROJECT_MEMORY #82。

**落地注意：**
- 厂商例程部分源码是 C++（如 08 例程 `main.cpp`、03 例程 `i2c_equipment.cpp`）——移植时改写为 C（代码量不大）或保留其 C++ 驱动并外包 C 接口
- 引入 C++ 组件时 C++ 运行时由 IDF 自动链接，体积略增，可接受
- 新建源文件用 `.c`；公共头文件做 C/C++ 双兼容（`extern "C"` 保护）
- 脚本文件用 `.js`，放 `components/app_js/scripts/`（内嵌默认脚本）或板上 `/store/js/main.js`；**哪些逻辑该进脚本**以 `设计/JS运行时与脚本接口.md` §1 的分工为准——脚本不直接碰文件系统、网络驱动和 LVGL，只走原生接口（2026-12-22）

---

## 8. 变更记录

| 日期 | 变更内容 |
|------|----------|
| 2026-12-22 | **收工复核**：提交 `2f2e2ed`（收工自查）后重建重烧——另起 `E:\_llclean` 全量干净构建（自研代码零告警;全量编译的告警均来自第三方:LVGL 段属性冲突 / `_ISOC11_SOURCE` 重定义、FreeRTOS `atomic.h` 未用函数）,bin `0x3c7fb0`（3,964,848 B,较自查前增量构建的 `0x3c7b90` 多 1,056B）,DIRAM 195,439 不变,分区余 53%;烧录 COM9,45 秒开机日志:`App version: 2f2e2ed`（无 -dirty）、Compile time 18:49:54;`storage_task` 1.44s → littlefs 挂载（used 16,384 B）→ `nav ready: 6 pages` 5.61s / UI ready 5.62s → `js` 任务 5.74s → `hello from LocalLife JS`、`ready: script embedded (568 B), engine heap 77368 B in 1112 blocks`;热点开着:2.8s 连上、5.9s 拿到 IP → 7.3s `SNTP synced` → `net state -> 2` 送到脚本;显示配置与音量原样读回（`normal 51 night 13, night on 15:00-08:00`、`vol sys 100 alarm 100`、`voice cfg ready: sens=mid`）;**32.7s `night mode on` → 32.9s `night layer shown`**;内部 RAM before-init **183,671** / after-init 155,771 / after-start 155,535（最低 153,715）/ got-ip 148,655（最低 144,535）,与自查前一致、较 12-14 干净构建各 −4,088B;LVGL 池 free 8,006,688/8,383,996;flush perf avg 40 / max 41~42ms;零 E / 零 Guru / 零 assert。**板上固件=仓库 HEAD**（本条记录提交仅改文档）;临时构建目录 `E:\_llclean` 与构建日志用后已删 |
| 2026-12-22 | **收工自查：JS 运行时三个真 bug + 八路逐章审计翻出的约 50 处文档不符（用户说"今天先收工"）**。**代码（代码审查一路找到,临时脚本上板冒烟全过）**:①同一事件 `sys.on` 订两次会悄悄顶掉第一次并漏句柄槽 → 每个事件只能订一次（PROJECT_MEMORY #110）;②一次性定时器在回调里"清掉自己再重挂"会被当场杀死 → 到期作业带代次（#111）;③Promise / async 没接住的异常不记日志 → 装未处理拒绝跟踪（#112）;④取网页任务优先级 4 → 1（#108,按原则,对帧抖动改善有限）;⑤取网页结果投回队列被丢会永久占槽 → 最多等 1 秒重投（#109,#109 是收工前自查发现的）;⑥建任务失败静默返回成功 → 记日志降级;⑦超长 URL 文案、chunked 截断标志、`ui.*` 吞异常、定时器启动失败不回收、三处死代码;⑧抓日志工具改成带状态的 UTF-8 解码。**文档**:八路只读审计逐章对照代码——需求 / 交互规范 / 架构 11 处、PROJECT_MEMORY 8 处、接口契约 11 处、进度文档 18 处（依赖表版本、组件数、过期规矩、换算错的 bin 字节数等）;另把用户问的"HTTPS 能不能走 PSRAM"核实成文（上一行）。明细见 §6.9 十九"收工自查" |
| 2026-12-22 | **调研:HTTPS 的内存能不能改到 PSRAM（纯文档,用户问"HTTPS 不能 PSRAM 吗"）**。核对本机 `sdkconfig` 与 IDF 5.5.4 源码:**能**,开关是 `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC`（现为 IDF 默认的内部）,S3 的硬件 AES / SHA 驱动支持缓冲在 PSRAM;一个 HTTPS 的 47KB 内部 RAM 里约 32KB 归 mbedTLS。代价 = 安全口径（本工程没开 flash 加密）、加解密稍慢、flash 读写时 PSRAM 不可访问（待实测）。**结论:现在不做,语音阶段前试**（已记 §6.2 待办）。明细见 §6.9 十九末尾 |
| 2026-12-22 | **运行时有网实测 + 板上脚本加载实测（代码随 `40ec58c` 提交;自查修正随 `2f2e2ed`）**：用户说"现在有网络了"。临时自测脚本（验完已换回默认脚本）把 `net.fetch` 逐项过了一遍:Open-Meteo 的 HTTPS 取回 419B JSON、一次 5~7 秒;404 / 域名不存在 / 连不上（10 秒超时）/ 大页面截断 / 明文 HTTP 都按接口文档的方式回报;JS 的 1 秒定时器全程没被取网页挡住;内部 RAM 一个 HTTPS 占约 47KB、两个同时剩 60~65KB、结束回 155KB 不漏;flush 仍 avg 40ms。**顺手补三处代码**:①`net.fetch` 加"HTTPS 同时最多 2 个"（四个槽位全开要约 190KB,不够;第 3 个抛异常,PROJECT_MEMORY #105）;②`app_storage` 新增 `app_storage_dir_create()`,运行时开机建 `/store/js`——原来这条"从 LittleFS 加载脚本"的路径因为没人建目录其实走不通;板上脚本超限加告警（#106）;③取网页失败时 `internal free` 没采样的日志修正。**板上脚本加载实测**:超限 33,002B → 告警退回内嵌;正常 165B → 改跑板上脚本;顶层抛异常只记日志、开机不受影响;脚本自删后回到内嵌。工具:新增 `tools/serial_capture.ps1`（抓日志不复位）;踩坑 esptool v5 没有 `chip-id`、复位用 `run`（#107）。接口文档升 V0.2;Open-Meteo 板上实测补进 `设计/天气数据源选型.md`。正式固件 bin `0x3c7b90`,53% free;当时板上就是这版（`App version c90d470-dirty`）。数据明细见 §6.9 十九。（**当晚收工自查又改了一版固件并重建重烧,现在板上是 HEAD `2f2e2ed` 的干净构建,见上面"收工复核"一行**） |
| 2026-12-22 | **`app_js` 正式运行时第一版（替换探针;代码随 `40ec58c` 提交）**：用户"提交推送,接着做第 1 项"。新增 `components/app_js/` 四个源文件——`app_js.c`（核心:`js` 任务优先级 1 / PSRAM 栈 16KB、引擎堆在 PSRAM 上限 256KB、作业队列、回调句柄表、`console.*` 与 `sys.on / setTimeout / setInterval / clearTimeout / clearInterval / heapUsed`、脚本加载与护栏）、`app_js_ui.c`（`ui.label / set_text / set_pos / del / show / hide`:只入队,LVGL 定时器每 33ms 在显示任务里应用）、`app_js_net.c`（`net.state / info / fetch`:异步 GET,临时任务内部栈 12KB,正文上限 8KB、10 秒超时）、`app_js_store.c`（`store.get / set / del`,NVS 命名空间 `js`）;内嵌默认脚本 `scripts/main.js`;探针 `git mv` 到 `tools/experiments/app_js_spike.c`;`main.c` 改调 `app_js_init()`。**上板**:临时自检脚本 `pass 8 fail 0`（存储、没网时 fetch、定时器、微任务、界面入队、事件）;换回默认脚本后开机 5.8s `ready: script embedded (568 B), engine heap 77,368 B`,`netState` 事件正常送到脚本,零异常。**占用**（对比加 JS 之前的 `0x2f3c00`）:bin `0x3c7810`,+867KB（QuickJS-NG 约 628KB + esp_http_client / TLS 约 240KB）,分区余 53%;DIRAM +3,776B;开机内部空闲 before-init 183,671 / after-start 155,535（各比 12-14 少约 4.1KB）;引擎堆空闲时约 77KB（PSRAM）。**踩坑** PROJECT_MEMORY #103（四个 API 名）、#104（回调里取消自己 → 当场释放正在执行的函数 → 重启;已改成延迟释放）。配套文档:接口契约 `设计/JS运行时与脚本接口.md` V0.1、架构升 V1.4（§3 / §5 / §7.2）、开发规范 §7 加 JS 边界。**未做**:`net.fetch` 有网时实测（热点没开）;接口文档 §7 待定项。当时板上是这版（`App version c90d470-dirty`）;**同日傍晚补测完、固件又更新了一版,见上面"有网实测"一行** |
| 2026-12-22 | **JS 引擎选型定稿 + 第 3 步最小界面绑定（代码随 `c90d470` 提交）**：用户"听你的"→ 选定 QuickJS-NG;删掉 `makgordon/esp-mquickjs` 的依赖与 managed 组件（`dependencies.lock` 同步,探针里的引擎开关一并去掉）。探针任务栈 64KB→16KB,加界面绑定:先做"JS 任务直接拿 LVGL 锁改控件"（建 10 个 label 329ms、每秒一轮 5.6~56.8ms、连续改到第 19 轮 200ms 锁超时,界面本身不受影响）,再改"JS 只入队、LVGL 定时器在显示任务里按帧应用"（建 3.9ms、每秒一轮 1.6~2.8ms、连续 100 轮全完成平均 1.84ms、应用 1,176 条丢 0、界面最终文字核对正确、flush 仍 avg 40ms）;C 调一次空 JS 函数连测 1000 次是 2~5µs（第 2 步记的 0.2~0.4ms 是单次测量的噪声）;16KB 栈实测最多用 6.4KB。**结论**:别的任务改界面必须走"入队 → 显示任务按帧应用"（PROJECT_MEMORY #102）;下一步见 §6.9 十九"待做"。**现在板上与构建目录里是这版探针固件**（bin `0x38d7b0`,`App version 7c1a31b-dirty`;开机 15s 后屏幕上会出现一块深色面板和 10 行字,约 8s 后自动消失）;架构文档头部加 12-22 补注、§3 组件树补 `app_js`（24→25 个,版本号不变）。**（这版探针固件同日稍后被正式运行时替换,现在板上是运行时固件,见上面"正式运行时第一版"一行）** |
| 2026-12-22 | **JS 引擎验证第 1 步（编译期部分;探针代码随 `c90d470` 提交）**：用户说"做 JS 引擎验证"。新增 `components/app_js/`（探针 `app_js_spike.c` + CMakeLists 选引擎）,`main` 开机起探针任务（PSRAM 栈 64KB,15s 后跑一轮测试脚本）;`main/idf_component.yml` 临时加两个候选依赖并拉取（`dependencies.lock`、`managed_components/` 各新增两个组件;esp-mquickjs 带的嵌套 `.git` 已删）。**结果**:两版都编过、自研代码零告警;对比基线 bin `0x2f3c00`（代码 843,960 / rodata 2,102,516 / DIRAM 191,663）——MicroQuickJS 版 `0x313f30`（+131,888B:代码 +111,348、rodata +20,896;DIRAM +420）;QuickJS-NG 版 `0x38d030`（+627,760B:代码 +525,920、rodata +99,004;DIRAM +3,172）;分区余量 62% / 56%。**结论**:flash 与静态内部 RAM 都不是约束。新坑 PROJECT_MEMORY #99（后台构建 exit code 为 0 不代表成功）、#100（managed 组件带嵌套 .git）。板子当时没接。**同日稍后板子接上（COM9）,第 2 步上板实测完成**:两版探针固件各烧一次——MicroQuickJS 版用优先级 3 时死循环把 slow_tick 饿了约 3s、读 RTC 的 I2C 超时 abort 重启,降到优先级 1 后两版都稳且界面不受影响（flush 40ms 不变）;实测数据与结论"**两个都过线,建议选 QuickJS-NG（待拍板）**"见 §6.9 十九,新坑 #101（JS 任务优先级必须低于业务任务）。**现在板上与构建目录里都是 QuickJS-NG 版探针固件**（bin `0x38d030`,`App version 7c1a31b-dirty`,开机 15s 后跑一轮测量,只打日志）,不是 `a66dad7`（稍后第 3 步又换了新版探针,见上一行） |
| 2026-12-22 | **JS 引擎候选核实（纯文档，无代码）**：查了组件注册页 `makgordon/esp-mquickjs` v0.2.1（JS spike 的首选候选）。**事实**：它是 Bellard MicroQuickJS 的 ESP-IDF 封装，MIT；只支持 ES5 严格子集（文档列出的扩展里没有 let / 箭头函数 / Promise / async，`Date` 只有 `Date.now()`）；堆是创建上下文时传入的一块固定缓冲（可整块放 PSRAM），官方称约 100KB ROM（ARM 平台数字）、10KB RAM 可跑；垃圾回收器会移动对象，C 侧须经 `JS_PushGCRef` / `JS_PopGCRef` 句柄持有 JS 值；支持 PC 预编译字节码嵌 ROM。**结论**：仍作 spike 首选，但脚本须按 ES5 子集写、绑定层须按句柄设计，记入 §6.2。JSON 支持未查，flash 增量与板上内存实测未做（**同日稍后:JSON 已核到支持,flash 增量已量,见上一行;板上内存实测仍待板子**）。**夜间模式触摸路径销账**：用户确认"电源键短按手动进 → 摸屏退 → 30s 后照常再自动进"已上板验证通过（12-14 起挂的待确认项，见下方 12-14 两行）。**环境更正**：曾把机器上的 COM5（`VID_303A&PID_1001`）误当成板子并改写 §2，用户指正那是别的设备、本板仍是 COM9，§2 已改回并加了提醒（PROJECT_MEMORY #98） |
| 2026-12-17 | **天气数据源调研（新建 `设计/天气数据源选型.md` V1.0，纯文档无代码）**：用户问"除了和风还有什么天气 API 可做备选"。查各家官方价目页 / 接口文档 + 本机直连实测（公司网络，`curl --noproxy '*'`）后成文。**事实**：和风天气类每月前 5 万次免费（之后 0.0007 元/次），新版实时接口按经纬度取数、JWT 鉴权、API Host 账号专属；高德天气个人认证仅 5,000 次/月（QPS 3，限非商业且只享 1 年），只有实况 + 3 天预报、无逐小时；Open-Meteo 非商用免费免 key（1 万次/天），一次请求同时拿实况 / 逐小时 / 逐日，但服务器在欧美；心知免费版只 3 项（实况两要素 / 3 天逐日 / 6 项生活指数），开发者套餐 99 元/年起才有逐小时 / 预警（限个人、不可商用）；彩云 0 元档是一次性 1 万次，分钟级降水不在低价档权益清单里；OpenWeather 免费档 100 万次/月。**实测**：国内四家 0.07~0.37s 且每次都通；Open-Meteo 1.8~3.8s（7 次都通），它的地理编码域名解析失败；OpenWeather 3 次里 1 次 12 秒超时。**结论（建议，待用户拍板）**：主用和风不变，高德做运行兜底，Open-Meteo 做开发期先行源。同步：§4 目录树、§6.2 待办、需求文档 §二.2 指针。板上连通性 / 耗时 / TLS 内存占用未测。**同日更正一处口径**（用户追问"HTTPS 为什么必须放内部 RAM 栈"）：核对 IDF 5.5.4 源码后确认 §6.8 的纪律只管"任务自己调 flash 驱动",HTTPS 常规路径不调（证书包是嵌入的常量数组）,取网页任务栈可放 PSRAM,首版保守用内部栈;详见 §6.8 的 12-17 补充 |
| 2026-12-14 | **收工复核**：提交 `a66dad7`（收工自查）后重建重烧——另起 `E:\_llclean` 全量干净构建（自研代码零告警;全量编译的告警均来自第三方:LVGL 段属性冲突、FreeRTOS `atomic.h` 未用函数）,再在提交版上增量重建,bin `0x2f3c00`（较 `9ff50f8` 的 `0x2f3bf0` +16B）;开机 `App version: a66dad7`（无 -dirty）、Compile time 20:15:13;`LocalLife boot` → storage_task 1.28s → `nav ready: 6 pages` 5.44s / UI ready 5.46s;`display cfg: normal 51 night 10, night on 16:00-08:00`、`vol sys 75 alarm 100`（用户下午拖动后落盘的值）、`voice cfg ready: sens=mid`;**32.5s `night mode on` → 32.6s `night layer shown`**（开机 30s 自动进入,删静音标志后自动路径正常;手动短按进→摸屏退→30s 再进这条触摸路径当时待用户确认,**2026-12-22 用户确认已验证通过**）;本次开机热点未开（`reason 201 (no AP)` → 退避重试）,无 got-ip 数字;内部 RAM before-init **187,759** / after-init 159,859 / after-start 159,623（最低 157,803）,较 12-11 干净构建各 +8B;LVGL 池 free 8,007,424/8,384,020;flush perf avg 39~40 / max 40~41ms;零 Guru/assert/看门狗。**板上固件=仓库 HEAD**（本条记录提交仅改文档）;临时构建目录 `E:\_llclean` 与构建日志用后已删。过程坑:干净构建两次"失败"实为输出管道被 `Select-Object -First` 截断留下的半成品目录（PROJECT_MEMORY #96）、照复核意见删"多余" include 编译才见错误码依赖（#97） |
| 2026-12-14 | **收工自查（四路并行只读复核 `9ff50f8` 全部代码 diff 与六份文档）**：**代码**：①`app_ui.c` `night_layer_press_cb` 补挂 `LV_EVENT_PRESS_LOST` 刷新活动时间（`lv_indev_wait_release` 拦截后松手不再发 indev 级 RELEASED，补记后空闲计时仍与其他触摸一致从松手起算）；②`app_voice/CMakeLists.txt` 去掉不再使用的 `app_event` 依赖；③`main.c` 启动/运行日志去掉过时 `(S1 skeleton)` 字样；④修正 8 处过期代码注释（`app_audio.h`、`ui_panel_display.c`、`app_ui.h`、`ui_page_hourglass.c/.h`、`app_power.c/.h`、`app_storage.h`、`app_net.c` 注明 `nvs.h` 仅用错误码 `ESP_ERR_NVS_NOT_FOUND`）。**文档**：更正四路复核翻出的 20 余处——三处“全天时段永久锁死”改准确（原逻辑改开关/时段可清，应为不出时段不会自动解除）、进度 §8 编号缺④/§1 需求行补声音迁入/§5 指针补 §8/§6.2·§6.9 已有 5 个键（加 `voice`）/§7 听感示例改“设置→声音面板”/§6.9 十六·十七·十八旧段补 12-14 修订注；交互规范头部版本补 12-14 补注、§2.1 去“声音页标题”、§7.5 补 `PRESS_LOST` 与立刻刷新、§10.1 补注；架构 §3“主页 v1”→“主页 v2”、§10 z 序补页点最先、§11d 自动进入表补“`night_en` 开 且”与去“声音页音量”；需求头部 V1.6 补迁入注与 §3 补语音灵敏度先落地；UI 跟踪 U10/§6 12-08 条补 12-14 修订注；PROJECT_MEMORY #47/#73/#81 同步。**自研代码零告警全量干净构建通过**（`E:\_llclean`，bin `0x2f3c00`） |
| 2026-12-14 | **声音调节迁入设置页 + 语音灵敏度（UI 跟踪 U10b）**：用户定稿将原一级声音页迁入设置页第 5 项、原「语音」占位改名「声音」并新增语音灵敏度设置——四项拍板：①移除原一级声音页（`ui_page_sound.c/.h` 删除），一级横滑 7→6 页（`主页→天气→沙漏→相册→提醒→设置`，沙漏索引 2 不变，将来做白噪音再加回）；②设置页第 5 项挂 `ui_panel_sound.c/.h`（470×149 三行，左 4 字标签 `x=10` 与右控件 `x=118..440` 宽 322 与显示面板对齐）；③系统音量/闹钟音量两根滑条去掉右侧数值、宽度拉满 322px（命中区外扩 10px），交互不变（拖动实时生效 + 200ms 试听、松手异步落 `ll/audio`）；④第 3 行新增「语音灵敏」三档按钮 `低 / 中 / 高`（各 102×34 间距 8，默认中，点选即异步落 `ll/voice`）。`app_voice` 实体化语音灵敏度配置与 NVS `ll/voice` 异步持久化（1B blob，同值不写，识别/TTS 仍待 S4）。**上板**：零告警构建，bin `0x2f3bf0`（较同日上一版 `0x2f3920` +720B），烧录 COM9 开机正常（`app_voice: voice cfg ready: sens=mid`、`nav ready: 6 pages`、内部 RAM before-init 187,639 / after-start 159,503、LVGL 池 free 8,007,448/8,384,024、flush perf avg 40 / max 41ms、零 Guru/assert）；用户上板一次目视验收 ✓（"可以了 页面不用调整了"）。六份文档（需求 §5·§四/交互规范 4.3·4.5·4.7·4.11·4.11.3/架构 §3·§7.2·§10/UI 跟踪 §1·§3·U10b·§6/PROJECT_MEMORY NVS 地图·#88/本文件）同步 |
| 2026-12-14 | **夜间模式手动退出规则调整（去掉 `s_night_auto_mute`）+ 夜间层两处小修**：用户反馈"夜间模式好像只有第一次设置才会进入"，进一步核对确认为"手动短按进夜间 → 摸屏退出后无法再自动进入"——根因是 12-08 U12b 按当时对话加的"本次时段静音"（`s_night_auto_mute`），在 16:00–08:00 长时段下按过一次电源键再摸屏退出就整晚 16 小时不会自动进，体验反直觉（时段设成全天时更是不出时段、要改开关/时段才清）。用户拍板改为：**手动进 → 摸屏退 → 在夜间时段内且开关开着时，30s 后照常自动进入**。①`app_power.c/.h` 删除 `s_night_auto_mute` 及其读写点（按函数计 4 处） ，`app_ui_nav.c` 同步注释；②`app_ui.c` 抽出 `night_time_refresh()`，`night_layer_show()` 复位 `s_last_sec` 与 `s_v1_last_min` 并立刻刷新时间（修再次进夜间头 1s 闪旧时间、跨整小时同分钟卡 1 分钟）；③`app_ui.c` 给 `s_night_layer` 挂 `LV_EVENT_PRESSED` 的 `lv_indev_wait_release()`（吃净退夜间那下按压的预防性加固，且挂在层自身不误伤其上响铃横幅停止按钮；同日收工自查又补 `PRESS_LOST` 补记活动时间，见上方收工自查行）。**上板**：零告警构建，bin `0x2f3920`（较 `0x2f39d0` −176B），烧录 COM9 开机正常（`display cfg: normal 51 night 10, night on 16:00-08:00`、内部 RAM before-init 187,631 / after-start 159,495 与前版一致、flush perf avg 40 / max 40~42ms、零 Guru/assert）；待用户上板实测"手动短按进 → 摸屏退 → 30s 后自动再进"（**2026-12-22 用户确认已验证通过**）。六份文档（需求 §7/交互规范 7.5/架构 §10·§11d/UI 跟踪 §3.3·U12b·§6/PROJECT_MEMORY #81/本文件）同步 |
| 2026-12-11 | **收工复核（二次自查后）**:提交 `8fb7989` 后重建重烧,开机 `App version: 8fb7989`（无 -dirty）、Compile time 18:13:44;`display cfg: normal 25 night 10, night on 16:00-08:00`（用户所设原样读回）;`power service ready (slow_tick 1s + key task, boot key ok)`、首测 7.48s、45 秒抓包里 39 行 `vbat=`（每秒一行,与定稿一致）;7 页导航 5.46s / UI ready 5.47s / got-ip 5.93s / SNTP 7.04s CONNECTED;内部 RAM before-init 187,631、after-start 159,495、got-ip 152,855（最低 148,271）、LVGL 池 free 8,004,748/8,383,824;flush perf avg 39~40 / max 41ms;零 Guru/assert/看门狗。bin `0x2f39d0`。**板上固件=仓库 HEAD**（本条记录提交仅改文档） |
| 2026-12-11 | **收工二次自查（用户"那收工";复核对象=今天新写进文档与代码的每一句）**。四路只读复核（进度/坑表、架构、需求·UI 跟踪·交互规范三份文档的增量行,以及代码 diff）。**代码**:①早就存在的 bug——电压采集的"5s 分频"从未生效（`app_power_tick` 里首测标志 `first` 从未清零,条件恒假）,从上线起实际就是每秒采集、每秒一行日志、每秒一个 `LL_EV_BATTERY_STATE`;板上插拔检测、阈值、抖动观察都是在这个节奏下做的 → **按实际行为定稿 1s**,删分频死代码和两个死宏,启动日志改 `power service ready (slow_tick 1s + key task …)`（#94;板上行为不变）;②`app_audio_set_vol` 改为返回 `esp_err_t`,声音页入队成功才更新"已保存值"（与亮度对称）;③更正十余处今天自己写错的注释（滚轮邻行露出量是 ~18px 不是 14px;滑条命中区"代码漏了"不属实,此前吃的是 LVGL 滑条默认外扩 7px;"开关拨回原位不写"不成立;"开机 1s 首检"不准;"五态/四态"残留 9 处;"落盘"误用等）。**文档**:更正二次复核查出的 40 余处——进度 8 处（bin 增量 +64→+128B、`AP_NOT_FOUND` 实名、那次开机是 DHCP 慢而非首扫失败、#93 口径、勘误位置表述、12-04 行"五态"）、坑表 17 处（#46/#83/#89/#92/#93 事实修正,新增 #94,索引表 10 行列数错位修复,内部 RAM 总账补 HEAD 数字,§1a 约束行补格）、架构 12 处（任务表补 `pwr_key`、`NET_STATE`/`BATTERY_STATE` 流向、`app_alarm_tick` 实名、联网档位表标设计稿、`bsp_exio` 引脚补 NS_MODE、头部"五态"、电压采集周期）、UI 跟踪 4 处（勘误条数 20→60 余处、U13 口径、命中区口径、§9 编号）、需求 1 处、交互规范 6 处（邻行露出量改回 ~18px、色表登记不穷举、"各页标题 x=18"、保存提示待做、电量数字变红）。**上板**:bin `0x2f39d0`（较 `0x2f39e0` −16B）;`power service ready (slow_tick 1s + key task, boot key ok)`、首测 7.49s、之后每秒一行 `vbat=`（与改前节奏相同）;显示配置原样读回;UI ready 5.47s / got-ip 5.87s / SNTP 6.56s;内部 RAM before-init 187,631、after-start 159,495、got-ip 152,859（最低 148,403）;零 Guru/assert |
| 2026-12-11 | **收工复核（亮度存储改动后）**:提交 `3f48512` 后重建重烧,开机 `App version: 3f48512`（无 -dirty）、Compile time 17:24:33;`display cfg: normal 25 night 10, night on 16:00-08:00`（用户所设原样读回）;7 页导航 5.46s / UI ready 5.47s / got-ip 6.92s / SNTP 8.76s CONNECTED;内部 RAM before-init 187,631、after-start 159,495、got-ip 152,871（最低 148,403）、LVGL 池 free 8,004,752/8,383,824;flush perf avg 40 / max 41~46ms;零 Guru/assert/看门狗。bin `0x2f39e0`。**板上固件=仓库 HEAD**（本条记录提交仅改文档） |
| 2026-12-11 | **亮度/显示配置的存储改成"异步写 + 值没变不写"**（用户问"亮度和声音松手后多久存、走哪个任务",我说明差别并建议对齐,用户"听你的建议"）。原状:两者都是松手即存、都由 `storage_task`（4KB 内部栈、core 1、prio 3、8 项队列,全工程唯一写 NVS 的任务）落盘;差别在亮度走同步接口（界面任务入队后原地等 storage_task 写完）且只点没拖也写,声音走异步接口且值没变不写。改动只在 `app_power.c` 的 `display_save()`:与最近一次已落盘的配置（`s_saved`,开机读到的即视为已在盘上）逐字节相同就直接返回;否则 `app_storage_nvs_set_blob_async`,入队成功才更新 `s_saved`（入队失败不更新,下次改动会再写）;滑条松手/夜间开关/时段滚轮三处入口共用。**上板**:临时自测钩子（init 里"改一次时段 → 改回 → 再写同值",验完已删）串口见两条 `async nvs write done: ll/display (5 B)`、第三条同值没有写;去掉钩子的正式固件重启读回 `display cfg: normal 25 night 10, night on 16:00-08:00`（用户所设,未被自测改动）;UI ready 5.48s,本次开机 2.8s 即关联、约 22s 后才拿到 IP（DHCP 慢）、24.6s got-ip、29.4s 对时,32.6s 进夜间;内部 RAM before-init 187,631、after-start 159,495、got-ip 152,547（最低 148,387）;零 Guru/assert。bin `0x2f39e0`（+128B）。文档:架构 §7.2 `display` 行与 §11d、PROJECT_MEMORY NVS 地图、交互规范 4.11.1、需求 §7、UI 跟踪 U12a.2 |
| 2026-12-11 | **收工复核**:提交 `43dcc57` 后重建重烧（另起 `E:\_llclean` 干净目录重建;同时让日常 `build/` 目录增量重建——两份 bin 各段长度逐段相同,逐字节只差 72B,即版本描述串与镜像末尾校验）;开机 `App version: 43dcc57`（无 -dirty）、Compile time 15:59:15;storage_task @1.28s / power service ready @1.98s（boot key ok）/ 7 页导航 @5.46s / UI ready @5.47s / got-ip 5.93s / SNTP 10.80s CONNECTED;内部 RAM before-init 187,751、after-start 159,615、got-ip 152,971（最低 148,387）、LVGL 池 free 8,004,748/8,383,824——与提交前干净构建的记录一致（got-ip 152,951↔152,971 是每次开机的正常浮动）;flush perf avg 39~40 / max 40~42ms;零 Guru/assert/看门狗;板上音量仍是 100/100（自测时只改的内存值没有落盘,符合 `set_vol_live` 设计）。bin `0x2f3960`。**板上固件=仓库 HEAD**（本条记录提交仅改文档）;临时构建目录 `E:\_llclean` 用后已删 |
| 2026-12-11 | **收工自查 + 提交**（用户："先收工，再提交"；中途授权"一切操作，不要再让我确认"）**。六份文档分 8 路逐章对照代码（3200 余行全文通读,可核实的陈述逐条到代码/配置里核）,翻出并改正**文档不符 60 余处**——需求状态残留 V1.5→V1.6、"五态机"系数错→六态、天气/提醒页与息屏/低电分级/贪睡/滚轮微调/编辑闹钟等未实装项补状态标注、架构事件表（TIMER_STATE 当前无订阅者/ORIENTATION 流向/BATTERY_STATE 载荷/`BUTTON_TIME_SET` 未定义）与任务表（实名 `LVGL`/`motion`,设计稿行标注）、设置页竖线 75%、两次 bin 增量算术（+53→+35KB、+49.6→+49.4KB）、花屏/ROT/栈搬迁/内存池等待办状态回填、NVS `audio` 每次写 96B、PSRAM 现状段、SNTP/测试闹钟/net 任务栈等过时口径;六份文档各留 12-11 勘误痕迹（版本号不变;需求/架构/UI 跟踪在头部或修订记录,交互规范是正文内联标注,坑表是新增行）。**代码与定稿不符 5 处,已修（UI 跟踪 U10a.7）**:①声音页拖动试听用的是松手前的旧音量 → 新增 `app_audio_set_vol_live`,拖动中即时生效、松手才落盘;②开机到 `bsp_codec_init` 之间功放常开（TCA9554 输出寄存器默认 0xFF）→ `bsp_exio_init` 设输出即拉低 + init 进来先关;③I2S 按双声道 init、首次出声前 DMA 占 7.5KB → 按单声道 + 左声道槽 init,开机起 3.8KB 常驻;④小夜灯"夜间冻结"漏了触摸路径 → `app_power_notify_activity` 补判断;⑤显示面板滑条命中区:规范与注释写 8px,代码吃的是 LVGL 滑条默认外扩 7px → 显式设成 8px。另修 20 余处过期代码注释（bsp_lcd/bsp_power/main/ui_home_cards/app_clock/app_event/ui_panel_network/ui_page_hourglass/sdkconfig.defaults/bootloader hooks/app_alarm/app_net.h 等）。PROJECT_MEMORY 新增 #88~#93。**上板**:自测固件（临时钩子,验完已删）开机 20s 小音量试听一声——`Open codec device OK` → `beep mode=2 slot=0 vol=30`,会话前后内部堆 155,851→155,851（首次出声 DMA 缓冲不再重分配）,零 E/Guru;最终代码**全量干净构建**（另起 `E:\_llclean` 从零编译,顺带验证 sdkconfig.defaults 与组件依赖在干净目录下可独立构建）后重烧:7 页导航 5.46s / UI ready 5.48s / got-ip 5.84s / SNTP 6.55s,零 Guru/assert/看门狗;内部 RAM before-init **187,751**（12-10 为 187,639）、after-start 159,615、got-ip **152,951**/最低 148,519（12-10 约 149.0KB,**+3.9KB = I2S 单声道 init 省下的 DMA 缓冲**）;LVGL 池 free 8,004,748/8,383,824;flush perf avg 39~40 / max 40~42ms;bin `0x2f3960`（较 `0x2f38b0` +176B）。**教训**:增量构建与干净构建的内存数字会对不上——带自测钩子的固件（`build/` 增量构建）before-init 读到 183,487,去掉钩子后的最终代码另起目录干净构建 187,751——只差十几行自测代码却差 4.1KB,原因没查实;提交后同一 `build/` 增量重建,各段与干净构建逐字节一致;记入文档的内存数字以干净构建为准（#93） |
| 2026-12-10 | **声音第一版（UI 跟踪 U10a;需求升 V1.6/交互规范升 V1.13/架构升 V1.3;详记 §6.9 十八）**:用户把范围收窄为"驱动调好 + 两根音量滑条（系统/闹钟）+ 一段嘀嘀声临时接闹钟和倒计时"。新组件 `bsp_codec`（I2S0 + ES8311,库 esp_codec_dev 1.3.6,自写约 120 行不搬厂商 codec_board;功放使能 = TCA9554 PP7）;`app_audio` 实体化（播放任务 + 请求队列、程序合成"嘀嘀嘀 嘀嘀嘀"、两档音量 NVS `ll/audio` 默认 100/100）;新事件 `LL_EV_ALARM_STOPPED`（`app_alarm_stop()` 里发）;声音页 `ui_page_sound` 两根滑条替换占位页。**开头"啪"声**:首版"codec 先上电再开功放"真机必响 → 做对比固件请用户听两段（"B、C 全干净"）→ 顺序定为"先功放后 codec、结束反过来",等待收到 200/300ms,复听"A 没有、B 可以"。资源:固件 +49.4KB（`0x2f38b0`）、内部 RAM −10.3KB、LVGL 池 −11.2KB、flush perf 不变。过程坑 PROJECT_MEMORY #82~#87;§7 新规矩"听感类问题怎么定" |
| 2026-12-08 | **收工复核**:HEAD `28d426a`（收工自查提交）重建重烧（首次烧录遇 COM9 busy,按 #21 重试即过）;esptool 触发复位后立即抓开机日志——`App version: 28d426a`（无 -dirty）、Compile time 10:44:41;storage_task @1.27s / power service ready @1.97s（boot key ok）/ 7 页导航 @5.42s / UI ready @5.44s / got-ip 5.74s / SNTP 7.72s CONNECTED;内部 RAM before-init 188,943、got-ip 159,335（最低 154,867）、LVGL 池 free 8,016,708——与 12-07 记录逐字相同（U12b 新增的两个 bool 不占内部 RAM）;flush perf avg 40 / max 41ms 同级;零 Guru/assert/看门狗。板上夜间开关=开、时段 18:00-08:00（用户测试所留）,上午不在时段、未自动进入,符合预期。bin `0x2e72f0`。**板上固件=仓库 HEAD 的代码（本条记录提交仅改文档）**。抓开机日志的可行做法留档:esptool `chip_id --after hard_reset` 触发复位后同一命令里立刻起 probe（复位后 COM 口消失 1~2s,probe 自带重试）,单独起 probe 会晚几十秒、丢掉开机头部 |
| 2026-12-08 | **收工自查（U12b 落地后逐章节回扫,改 4 处）**:①架构 §11a 小夜灯表"触发"行仍写 `key_task` 100ms 轮询 → 20ms + 开机 3s 保护期;②`app_ui.c` 文件头注释只写"时段内 30s 自动进入" → 补电源键短按手动进入;③`app_ui_nav.c` touch_cb 注释补"手动进入的退后本次时段内不再自动进";④需求 V1.5 修订记录"当晚上板验收"系笔误（实为上午）→"当天"。其余章节核对一致:六份文档版本引用（需求 V1.5/交互 V1.12/架构 V1.2）、短按口径（<800ms 进 / 2s 关机 / 中间死区 / 开机 3s）、手动进入规则、"短按=息屏"作废标注、UI 跟踪 U12b/§3.3/§6、PROJECT_MEMORY #81。代码改动仅注释 |
| 2026-12-08 | **电源键短按进入夜间模式（UI 跟踪 U12b;需求升 V1.5/交互规范升 V1.12/架构升 V1.2;详记 §6.9 十七）**:小雪说夜间页好看,用户想一键进入;先核对理解再做,两轮定稿——KEY1 短按（<800ms）立即进入、不看开关/时段;手动进的**只有触摸能退**（短按不退、时段/开关不踢、过了时段也不退）;触摸退后**本次夜间时段内不再自动进入**（用户纠正,原我按"照旧 30s 再进"理解）;按住 2s 关机不变、800ms~2s 松手不动作、**开机 3s 后才响应按键**（用户方案,替代我提的"等松手",顺带盖住"电池模式开机按久了被计成长按关机"的既有隐患）。实现只改 `app_power.c/.h`:夜间状态机加"手动来源"与"自动进入静音"两个状态、`night_set` 加 manual 参数、key_task 重写（20ms 轮询+消抖、短按/长按/死区、long_fired）。原"短按=亮屏/息屏"规划作废。上板:开关关+时段外状态 `KEY1 short-press (60ms)` → `night mode on (manual)`,一次通过;用户验收 ✓。bin `0x2e72f0` |
| 2026-12-08 | **文档全面核对（用户要求"再检查一遍";六份文档逐章通读 + 逐条对照代码核实,纯文档无代码改动）**——12-07 收工自查之后仍查出 20 处不符并全部改正,根因与整改见 PROJECT_MEMORY #80。①进度:头部需求版本 V1.2→V1.4;§3 `user_config.h` 路径 main/→components/bsp_common/、麦克风"待确认"→已确认（原与 §6.1① 自相矛盾）、`Rotated` 标为无引用死开关;§4 代码树按实况重画（main.c 不含 LVGL 移植层、components 23 个目录、app_ui 内平铺文件、补 tools/ 与三份文档）、开机图"当前 0 跳过"→已接入 =1。②UI 跟踪 §4 缺失稿表销账三行（新建闹钟页 ✅ U4 / 沙漏运行态 ✅ U5 / 夜灯页 🚫 U6）。③需求:§9 RTC 断电走时"需验证"→已通过（S2.1）、§1 卡片视觉"待设计"→三卡已定稿。④架构 11 处:§2 去掉已取消的"状态栏";§3 组件树重画（补 bsp_exio 与 app_ui 内各文件,ui_* 非子目录,bsp_i2c/bsp_bl 改名未执行,bsp_power USB 检测口径,空壳标注）;§4 TIME_SYNCED 载荷补 bsp_rtc_datetime_t;§5 net 栈 6KB→4KB 且不钉核（与 §9 对齐）;§7.2 补 `display` 键、`settings` 去掉已拆出项;§10 去"沿用 Rotated";§11b GPIO16"USB 在线检测"→电压沿（GPIO16 是 KEY1）;§11c/§12"局部刷新硬依赖"标实况不成立;§13 ⑬⑮ 标消解;头部补注按时间正序重排 + 12-08 补注。⑤交互规范 3 处:§3.1 加 `#E8EAED` 注（夜间页时间色=v1 遗留,用户定保留不改代码）、§4.1 开机页标"已由实物图定稿,淡入淡出作废"、§4.3 页点 z 序补夜间页。⑥PROJECT_MEMORY:#65 lv_mem.c→misc/lv_event.c,新增 #80。**核对通过项**:六份文档的版本引用（需求 V1.4/交互 V1.11/架构 V1.1）、夜间页口径、7 页顺序、内存数字、bin 号交叉一致 |
| 2026-12-07 | **夜间页电量显示:三版试做后停用（未采用;详记 §6.9 十六"当晚追加"）**。用户想加电量显示防忘充电:①左下角 16px 小字 → "看不到";②左右各 8 根中心对称电量柱（用户想法,先复述理解+确认细节再做）→ 改口径;③与时钟同色、从下往上、线性刻度的白柱 → "感觉不协调"。**最终夜间页仍只显示时间**;③的代码完整保留在 `app_ui.c` 的 `NT_BATT_BARS` 开关后（置 1 即恢复,已验证零告警）,定稿值留档交互规范 7.5。期间板子被拔去电池测试,COM9 消失属正常（插回即恢复）。bin `0x2e70f0`（夜间页内容与只显示时间版相同,零告警）;日志复核 5.4s 进主页 → 32.5s 进夜间,零异常。文档:需求 §7/交互规范 7.5 留档/架构 §10/UI 跟踪 §3.3·U12·§6/进度 §6.9 十六·本表/PROJECT_MEMORY #79。**收工自查**:六份文档逐份回扫,夜间页"只显示时间/电量柱已停用/开关恢复方法"口径一致,帧耗时与内存数字未变;查出并改正 3 处我自己写错的数——电压抖动范围原写"4179↔4222"（把两次不同时间的抓 log 混在一起）,按 17:57 那份日志改为"4179↔4188mV,满电线 4180"（PROJECT_MEMORY #79/§6.9 十六/app_ui.c 注释各一处）;改后重建,镜像 sha256 与板上固件完全一致（`d40c73f7…`,bin `0x2e70f0`）,无需重烧。**提交后 HEAD 重建复核**:提交 `44a92a2` 后重建重烧,开机 `App version: 44a92a2`（无 -dirty）→ `cred loaded` 6.7s 拿 IP → 8.2s 对时 CONNECTED → 5.5s UI 就绪进主页 → 32.6s 进夜间页,零 Guru/assert;bin 仍 `0x2e70f0`,**板上固件=仓库 HEAD** |
| 2026-12-07 | **收工自查（U12 定稿后逐文档回扫,纯文档无代码）**,改掉的陈旧/不符处:①需求 §四 姿态交互仍写"晃动板子打开小夜灯"（12-03 已取消）→ 划掉并注明;②交互规范 4.3 切页动画仍写"180～220 ms"（代码与 §6.1 均为 280ms+缓出）→ 对齐;2.3 字体规范补落地字号、6.3 特殊动画补"夜间页瞬时切换"、7.1 补夜间页;③进度 §2 `sdkconfig.defaults` 要点漏 `CONFIG_LV_USE_CUSTOM_MALLOC` 与颜色格式裁剪 → 补;push 命令补 `-c http.sslBackend=openssl`（#45）;补抓日志相对路径坑（#77）;§6.2"为语音腾内部 RAM"余量停在 128,107 → 补 189,111（12-04）/188,943（12-07）;§5 #14 剩余项漏 U3a/U8 天气页 → 补;§1 模块 7 补夜间主题页;④UI 跟踪 §2"交互设计规范 V1.6""页面切换 180~220ms""`#101418` 待统一"三项陈旧 → V1.11/280ms/已无残留;U1 行"2026-12-03 起 8 页"→ 7 页;U7.0"夜间模式将来做全屏再升级"补"已定覆盖层,无需升级";⑤架构 §11d 状态机表"在时段内 但 不在时段"笔误 → "在夜间 但 已出时段";§7.6 字体补落地清单;§1 资源约束补 12-07 复测;⑥PROJECT_MEMORY §1a"主页 v1 勿删"红线标注作废（依据用户 12-07 定稿）;内部 RAM 总账补 12-07 行;"拖动归属"约束补夜间页。未动代码,板上固件仍为 `0x2e70e0` |
| 2026-12-07 | **U12 夜间主题落地（UI 跟踪 U12;需求升 V1.4/交互规范升 V1.11/架构升 V1.1;详记 §6.9 十六）**:①`app_ui.c` 新增 `night_layer_*`——top layer 整屏夜间页覆盖层,进入夜间模式盖在当前页面上、触摸一下拿开原样恢复,亮度与页面同一时刻切换;订阅 `LL_EV_NIGHT_MODE` 挂/收 + 常驻 1s `night_poll` 自愈（事件拿锁失败最多滞后 1s）;夜间页吃触摸 + 拖动归属标;隐藏时 timer 挂起;②夜间页内容四轮真机定稿:只放一个居中的 160px 时间（`font_noto_num_160` 新字库,192px 版嫌大已删）,时/冒号/分三个定宽 label 防冒号闪烁抖动,y=11、冒号再抬 18px 对齐数字中心;原"主页 v1 深色版式作夜间基准"方案作废,日期/星期/闹钟/电池均不显示;③开机行为:先正常显示页面,30s 后进夜间（曾做"开机即夜间页",用户改回）;`app_clock_init` 末尾先读一次 RTC（主页开机首秒不再 `--:--`）保留;④`app_alarm_next()` 下一条闹钟按周几规则进引擎,主页时钟卡 🔔 行改用（修"周五晚上把工作日闹钟当下一条"）;⑤`tools/fonts` 工具链落档（便携 node+lv_font_conv 在 `.tools/` 不入库）。真机验收:开机→30s 进夜间→触摸退出→再进,flush perf 同级;夜间页版式用户目视通过（横幅/小夜灯盖在其上为 z 序推断,未单独目视）。bin `0x2e70e0`。**提交后 HEAD 重建复核**:提交 `c6859e6` 后重建重烧,开机 `App version: c6859e6`（无 -dirty）、`cred loaded` → 5.8s 拿 IP → 6.5s 对时 CONNECTED → 32.5s 进夜间,零 Guru/assert;bin 仍 `0x2e70e0`,**板上固件=仓库 HEAD**。提交前二次自查另修了 6 处过时的代码注释（app_ui 文件头/主页段/夜间层段、app_power.h、app_alarm.h、ui_home_cards.c——还写着"布局勿改/夜间基准样式/时钟卡与夜间层共用"） |
| 2026-12-07 | **配网收尾（UI 跟踪 U8p）**:①错密码→"密码错误"终态用户自测 ✓;②**LVGL 断言处理改 `abort()`**（用户定"改重启"）——`components/bsp_common/ll_lvgl_assert.h` 定义 `LV_ASSERT_HANDLER abort();`,顶层 CMake `idf_build_set_property(COMPILE_OPTIONS "-include;<头>" APPEND)` 全局强制包含,抢在 `lv_conf_internal.h` 的 `#ifndef` 之前（Kconfig 只有 `LV_ASSERT_HANDLER_INCLUDE`,处理函数本体没开口）;踩坑:全局 `-include` 连 `.S` 汇编也过预处理器 → 头里按 `__ASSEMBLER__` 跳过。反汇编 `lv_event_add`:原来 NULL 分支的 `j 自身` 变为调用 abort;③扫描列表释放后回看为空——用户定不改;④凭据读写保护组——向用户解释代价（整片 flash 加密+efuse 不可逆）,用户定**不做**（自用设备,明文可接受）。bin `0x2db8e0`,开机自动连正常 |
| 2026-12-04 | **U8 配网落地（UI 跟踪 U8.1~U8.6;需求升 V1.3/交互规范升 V1.10/架构升 V1.0）**:①`app_net` 重写为正式版——常驻 net 工作任务独占全部 `esp_wifi_*` 调用、`nvs_enable=false`、凭证唯一真相 NVS `ll/wifi_cred`（硬编码热点 WIFI_TMP_SSID/PASS 删除）、六态机（未配置/连接中/已连接/无网络/未连接/密码错误）、退避 10s→1min→5min→10min、认证类失败 3 次停（紧随其后的 205 连算）、拿到 IP 后 `esp_sntp_restart`、无网络 10 分钟重探、自断显式标志、扫描被"正在连接"拒绝时等 1s 重试;②设置→网络面板 `ui_panel_network`（主视图/扫描列表同面板切换,密码键盘为二级页,连接键右上角、密码明文无光标）+ 主页 WiFi 卡（替换天气占位,居中三行,24px 热点名,4 格信号柱常驻淡色）+ 六态文案/热点名截断/信号柱三个共用工具;③**LVGL 对象内存迁 PSRAM**（§6.9 十五:内置 64KB 池装不下列表+键盘 → `CONFIG_LV_USE_CUSTOM_MALLOC` + `bsp_lcd/lv_mem_psram.c`,内部 RAM +63.8KB,`-u lv_mem_init` 强制链接）;④`tools/fonts/symbol_check.py` 字形校验（纠正一次"返回箭头渲染不出"的误报）。真机验收:开机自动连/关热点 200→退避→重连 17s 闭环/扫描 15~20 AP/错密码→对密码→CONNECTED/重启 `cred loaded`→8.6s IP→13.2s 对时;flush perf avg 40ms 同级。坑表 PROJECT_MEMORY #65~#72、§1a 两条约束（WiFi 新契约、ISR 不碰 LVGL 堆）、§2 24~27 条。bin `0x2dbc50`。未上板项:错密码 15→205 连算的"密码错误"终态仅日志推演。bin `0x2dbca0`（提交后 HEAD 重建复核,板上固件=HEAD `e62817b`;本次复核仅文档改动） |
| 2026-12-03 | **U7 设置页开工:闹钟管理迁入设置,一级页面 9→8（UI 跟踪 U7.0~U7.5）**:用户提议"闹钟放一级横滑太突兀"并定稿——一级只留"一瞥即得"的内容页,闹钟列表/开关/新建归"设置 → 闹钟"分类;设置页按稿 09 左分类列表+右内容面板,去掉返回箭头（一级页横滑即回）,标题"设置"放左列上方,分类切换页内完成（160ms 滑动,记住上次选中）;"电源管理"分类去掉（全为自动行为）;**五轮目视调整定稿视觉**:分类 16px/项高 23、标题与分类文字同一左缘、列表与面板间 1px 淡蓝内缩竖线（75% 高居中）、右面板 470×149;标题白色不单独提亮（守主题规范,用户定）;新建闹钟仍为二级页,**nav 两级栈核实无需升级**。代码:新建 `ui_page_settings.c/.h`（5 分类+右面板,占位面板×4）;`ui_page_alarms.c` 面板化（列表行高 30 可滚动+空提示+添加按钮,新建页原样）;"+`app_ui.c` k_pages 去闹钟→8 页、设置换真页;`UI_PAGE_COUNT` 8;沙漏索引 3→2;CMake 加文件。构建 ✓ 零 warning,bin `0x2d6ee0`;**上板验收待板子插回**（烧录时 COM9 已消失,系统只剩另一项目的 MCU-Link COM8）。文档:需求升 **V1.0**（§四+变更记录）/交互规范升 **V1.7**（4.3 顺序与页点/4.5/4.11/页面清单）/架构（头部导航补注/组件树/§10）/UI 跟踪（头部/§1/§3.1/§3.2/U4/§6）/进度（头部与 §1/§3/§5 #3 #14 版本与状态）。预留"时钟卡 🔔 行点击直达闹钟列表"（用户:语音控制时代再议）。**上板验收 ✓（用户目视,串口日志零 Guru）**:8 页到头即停/分类切换/新建保存即刷新/横幅在非主页弹出并可停/复位不丢。**顺带（用户要求）**:响铃横幅从主页 screen 子对象迁到 **top layer**,全页面可见可停——原挂主页且靠主页 1s timer 轮询,离页既看不到也停不了;现 ALARM_FIRED 事件持锁即弹,常驻 1s 轮询收起（需求 §1 新条款 V1.0、交互规范 4.5、PROJECT_MEMORY #59）。最终 bin `0x2d6fc0` |
| 2026-12-03 | **收工自查（另一 agent 工作接力收官,逐文档回扫 18 处残留,纯文档无代码）**:进度 §2 依赖表/分区要点补 littlefs 与 storage、§4 代码树补 storage 分区与 littlefs 组件、§5 #6 补 RASET 结论/#11 余量更新到 128.1K、§6.2 "局部刷新复活"补六轮实验结论/"为语音腾内部 RAM"第④项改已收官（LVGL 已搬、swdraw 暂缓）/"统一 Flash 任务后续"LittleFS 勾销、§6.3 未决项方案 1 补 12-03 实验、§6.9 九余下可搬加后记/十加"预测已被十一修正"后记;PROJECT_MEMORY #38 补 LVGL 已搬、内部 RAM 总账按时间重排并补 LittleFS −1.7KB、数据地图分区表 storage 由"规划"改"已落地";架构 §1 资源约束/§5 ui_task 栈列/§6 内存约束三处余量更新到 128K/94.5K。**固件复核**:HEAD 重建 bin `0x2d6910` 与 LittleFS 落地时记录的 `0x2d6ce0` 差 976B,核对代码/sdkconfig 均无差异（中间状态所致）,已重烧使板子=仓库,启动日志全正常 |
| 2026-12-03 | **协作流程规矩收窄（§7"改文件前的确认范围",纯流程无代码）**:原"任何改动先报原文等点头"一刀切 → 方案点头=改动授权、计划内直接做、总结列清单;计划外发现只报告;删文件/擦 flash/改分区表与 sdkconfig.defaults/屏寄存器实验仍先问;用户说提交才 commit+push。配套 `.claude/settings.local.json` 加通配 allow（Edit/Write、构建烧录模板前缀、读类命令）替代 166 条精确规则零覆盖的现状。#57 事故链作为"不全自动"的依据入档 |
| 2026-12-03 | **LittleFS 大文件接口落地（§6.9 十四,存储第二阶段收官）**：partitions.csv 加 storage 分区（3M @ 0xC10000,架构 §7.4 布局兑现）;`joltwallet/littlefs ^1.23.1` 依赖引入;`app_storage` 扩展 `/store` VFS 大文件接口（write/read/delete/size,全经 storage_task 内部栈,flash 纪律不破,单次上限 512KB）;挂载时序修正（init 返回=NVS+FS 双就绪,消除窗口）;上板自测五判据 ALL PASS;**内存代价实测仅 ~1.7KB**;bin `0x2d6ce0`（+35KB）。JS 脚本/静态资源/相册的板载存储就绪 |
| 2026-12-03 | **屏幕异常事故与恢复（§6.9 十三）**：RASET 实验把屏 Gamma 打花（竖纹）→ 恢复 v1 部分见效 → v2 拼凑 Deep Standby 进入序列（手册未给字节）把屏挂进深度待机 → 叠加背光宏用反+复位方式用错两轮误导 → **整板断电救回,屏正常**。四条铁律入 PROJECT_MEMORY #57（实验收尾带恢复/手册没给不拼凑/目视为准/宏含义必查）。最终用户确认正常显示,板上正式固件 `0x2ce0d0` |
| 2026-12-03 | **RASET 六轮实验复盘（§6.9 十二,悬而未决）**：官方手册 V0.5（乐鑫镜像）P21 标注 RASET/PTLAR 支持 QSPI;乐鑫 issue #666 官方"欢迎实验反馈"。裸屏实验 v1~v6 拿不到干净判据:RAMRD/RAMRDC 读回全 FF（rx_param 的 quad 读走单线屏不响应,手册读命令列不含 QSPI,#56）;视觉判据被显示异常污染。**结论悬而未决**——S1.7 旧结论置信度同步下降。重启前置:逻辑分析仪/厂商参考时序/DSPI 接口。手册 PDF 入库 tools/;教训 #55（异步 tx_color 与命令交错竞态,#API 返回 OK≠屏收到正确序列） |
| 2026-12-03 | **修正:S3 无 PPA,2D-DMA 旋转卸载不可行（§6.9 待办区,教训 #54）**：此前口误"S3 有 2D-DMA 可硬件旋转"——查证 soc_caps:PPA 是 P4 外设,S3 的 AHB GDMA v1 纯搬运;S3 真有的是 JPEG 硬解码器（只帮图片解码不帮刷屏,独立优化线）。待办"2D-DMA 旋转卸载"划掉。教训:跨芯片外设能力必查 soc_caps,不能凭印象 |
| 2026-12-03 | **刷新率优化路线落档并暂缓（§6.9 待办区,纯决策文档）**：帧率当日验收基线 25fps（flush avg 39~40ms）与搬栈前一致,瓶颈定位=PSRAM→内部 22KB×10 中转拷贝+15ms CPU 旋转（纯传输 11ms 已重叠,非瓶颈,#41）。"屏幕传输直传 PSRAM"待办条扩充执行纪律（msync 回写/flash 撞窗复测——#39 实测场景不含 PSRAM 源 DMA/命令流照抄/连同 REFR_PERIOD 调整/判据与花屏预案）。用户拍板理由:性能优化非功能缺口,核心顾虑直传后与其他任务冲突面扩大;触发条件=实测滑动不跟手或 JS 卡片动画需求。SPI 提频与 2D-DMA 旋转作为辅助/进阶杠杆一并入档 |
| 2026-12-03 | **swdraw 搬栈暂缓 + 任务栈搬 PSRAM 主题收官（§6.9 十一,纯决策文档）**：主任务 PSRAM 栈与 swdraw 内部栈混跑正确性当日实证（协作全走共享区不经任务栈）;swdraw 8K 不搬,vendor 补丁风险消失,稳态定档 129.8KB/最大连续块 94.5K;激活条件=语音实测缺口,补丁纪律三件套入 PROJECT_MEMORY #53。待办区任务栈项勾销收官 |
| 2026-12-03 | **小夜灯改按键触发,夜灯页取消（U6,#13,一级 8→7）**：用户提议用板上未用的 **BOOT 键（GPIO0）长按 2s** 开/关夜灯,任意页面生效。`bsp_power` 配 GPIO0 输入上拉（开机日志 `boot key ok`,空闲读高）;app_power `key_task` 轮询长按（一次按下只切一次,开机读低则禁用告警）;`bsp_lcd_set_brightness_max()`=PWM 极限 duty 0（用户定:不是 100% 档）;UI top layer 整屏白层,建在响铃横幅之前（横幅在上可停——验收时闹钟恰响,验证通过）,可点击无回调吃掉触摸+拖动归属标挡 indev 级手势翻页（复查发现）;角落"长按关闭+箭头"提示随 BOOT 键物理位置换边（USB 右→右上↑/左→左下↓）;夜间模式灯亮冻结、低电先关灯、重启不恢复;晃动取消。需求升 V1.2/交互规范 V1.9/架构 §11a 重写。上板验收 ✓,bin `0x2d8040` |
| 2026-12-03 | **显示面板 + 夜间模式亮度逻辑落地（U12a,#13 由未开始→进行中）**：`bsp_lcd_set_brightness(pct)` 统一背光口径,真机标定 **duty 0=最亮、可用区间 30~155**（原线性假设错,PROJECT_MEMORY #60）;`app_power` 增 `ll_display_cfg_t`（NVS `ll/display`）+ 1s tick 夜间状态机（时段内无操作 30s 进入/触摸·关开关·时段外退出）+ 事件 `LL_EV_NIGHT_MODE`;`ui_panel_display` 挂设置页"显示"（两档亮度滑条/夜间开关/起止小时滚轮,一页全含;用户四轮目视定稿:24px 字体/行标签两端对齐/开关挪时段行右侧）;**设置页首次进页默认落"显示"**。预览规则用户定:拖动都实时预览,松手 2s 后按当前模式恢复。**拖动归属契约** `ui_gesture_owner_mark()`（USER_1+PRESS_LOCK）解决拖滑条翻页——根因两轮定位:LVGL 9 默认 GESTURE_BUBBLE 致 indev 级 GESTURE param 恒为 screen（PROJECT_MEMORY #62）;另修滚轮 UTF-8 缓冲溢出死机、滚轮高度按旧字体算、松手清预览标志不恢复（#61/#63）。上板验收 ✓。需求 V1.1/交互规范 V1.8/架构 §11d+§4+§10 同步;bin `0x2d7d20` |
| 2026-12-03 | **LVGL 主任务搬 PSRAM 栈,钉核保持（§6.9 十一）**：`bsp_task` 新增钉核变体 `bsp_task_create_psram_stack_pinned`（回退也保核）,`bsp_lcd.c` LVGL 任务（8KB,core 0）改走它——搬栈不改调度,防将来语音上 core 1 与 LVGL 抢核。上板:稳态 +9,392B（before-init 120,211→129,603）,flush perf 39~40ms 同级,零异常。堆布局探针（量完即撤）:最大连续块 **48K→94.5K 翻倍**,LVGL 栈洞与尾部大块合并,推翻 12-02"洞不相邻"预测,三档手段暂不需要。探针踩坑 #52:heap_caps_walk 回调里 printf→持锁内 malloc 失败→abort,改先收集后打印。撤探针重建重烧 bin `0x2ce0d0`。余下仅 swdraw 8K 可搬〔同日稍后改为暂缓,见下条与 PROJECT_MEMORY #53〕 |
| 2026-12-02 | **内存后续讨论备忘入档（§6.9 十,纯文档无代码）**:搬 LVGL 主任务+swdraw 后稳态内部空闲约 130KB 的预算、语音占用粗算（90~120K,够用不宽裕）、最大连续块被永久块切碎的机制（当前 114K 空闲整块仅 48K,搬走两栈的洞不相邻）、三档手段（布局探针/顺序设计/预留占位）;明日计划=搬 LVGL 栈+同次打堆布局探针。§6.2 待办补指向 |
| 2026-12-02 | **闹钟列表变更通知修复（用户报:增删闹钟后时钟卡"🔔 下一条闹钟"要等一会才更新）**：根因为既有设计——时钟卡（`ui_home_cards.c` `card_clock_refresh`）与主页 v1（`app_ui.c` home_timer）为省重绘按"分钟跳变才重算闹钟行",而 `app_alarm` 增删改不发任何通知,回主页卡片又不重建 → 最长滞后到下一分钟（0~59s 随机,恰跨分钟则"立即"）;与同日搬栈无关。**修法（用户定:用优雅方式）**:事件表补 `LL_EV_ALARM_CHANGED`（无载荷）,`app_alarm` add/remove/update 与 fire 单次自删处广播;`app_ui` 新增 `on_alarm_changed` 回调**只置脏标志**（v2 经 `home_cards_set_alarm_dirty()`,v1 复位文件级 `s_v1_last_min`）,真正重读仍在各自 1s timer（LVGL 任务锁内）做——不持锁不碰 LVGL,规避 sys_evt 栈余量 660B 与锁不可重入（#36）;时钟卡 refresh 见脏即复位 `c_last_min`,≤1s 更新。备选"seq 轮询"被否:事件让 app_alarm 契约完整,将来语音/提醒改闹钟任何订阅者受益。上板（COM9）:用户 6 次增删,日志 6 条 `alarm list changed` 与 `ui_alarms` 增删行同时间戳,用户目视回主页 ≤1s 更新 ✓,零 Guru/assert;板上闹钟已清空。bin `0x2cdf70`。PROJECT_MEMORY 新增 #51;架构 §4 事件表/UI 跟踪 §6 同步。顺带发现并改正 `app_event.h`"在调用者上下文同步分发"注释（实现为 esp_event_post 异步投递到 sys_evt 任务） |
| 2026-12-02 | **任务栈搬 PSRAM 第一步落地（省内存第④项,§6.9 九）**：新建公共 helper `components/bsp_common/bsp_task.c/.h`——栈 `heap_caps_malloc(MALLOC_CAP_SPIRAM)`、TCB 静态内部 RAM、`xTaskCreateStatic` 不钉核、PSRAM 失败回退内部栈不 abort,头注释写死零 flash 红线;`main.c` slow_tick 3K / `app_motion.c` motion 3K / `app_power.c` pwr_key 2K 三处改走 helper,app_motion/app_power CMake 加 bsp_common 依赖。上板（临时探针挂 slow_tick 前 10 拍,量完即撤）:稳态内部堆 105,671→**113,907**（+8,236B）、最大连续块 43,008→49,152、PSRAM −8,204;三行 `stack in PSRAM @0x3c30…`;flush perf 39~40ms 同级;用户验收翻转/时钟 ✓。顺带校准 storage_task 净开销≈4.8KB（12-01 110,443 − 今日基线 105,671）,§6.9 五挂账销账。构建插曲:头文件须自给自足先 include FreeRTOS.h（PROJECT_MEMORY #50）。探针已撤、还原 bin `0x2cdec0`（随后与闹钟修复合并烧录为 `0x2cdf70`）。余 LVGL 主任务 8K/swdraw 8K 未搬;IDF 系统任务 ~13.3KB 不可搬。文档同步:进度 §6.2/§6.9 三/九/本节,PROJECT_MEMORY 总账/#38/#50/§1a,架构头部/组件树/§4/§5 任务表/11-28 注;另更正架构 §5 任务表 slow_tick/motion 核列"1/0"→"任一核（不钉核）"——实现为 `xTaskCreate`/`xTaskCreateStatic` 不钉核,11-21 合并时起的文档偏差,纯更正不升版本。**收工自查（逐文档）**:进度 §6.8"现有任务栈全部在内部 RAM/没有 xTaskCreateStatic"现状句按实补注、§5 #11 与 §6.1③ 补第④项余量、§6.9 可省项表任务栈行标落地;架构 §5 `ui_task` 优先级 4→2（实现值）、`alarm_tick`/`batt_task` 两行设计稿残留加删除线并入 slow_tick;代码注释"淡入 150ms"→"滑动切换 160ms"两处（`app_ui.c`/`ui_home_cards.h`,11-23 文档对齐时漏改）、`ui_home_cards.h`/`app_alarm.h` 头注释补新路径——代码改动均纯注释,bin 不变 |
| 2026-12-02 | **app_storage 启动顺序提前 + NVS 工具状态位修正（§6.9 八）**：`main.c` 把 `app_storage_init()` 提到 `app_main` 最前,`storage_task` 成为 app 层首个任务（上板 @1244ms,早于 LVGL @1873ms / app_net @1963ms）;#27 复核通过（heap 120211→96679,无 0x101,WiFi/phy/闹钟/flush 全正常）。`tools/nvs_scan.py` 补条目状态位图过滤,修正 `st_test` 误报——实测该键早在 §6.9 五自测结束时已 erase、4 条残骸状态位 `0b00`(Erased),逻辑清除完成、物理残骸待 GC;有效键回归 30 个,重读 dump 三方数据完好。零临时代码、bin `0x2cdd80`;文档同步 PROJECT_MEMORY #49/数据地图、架构 §5、进度 §6.9 七补注与本节 |
| 2026-12-02 | **NVS/Flash 数据地图实测建档（§6.9 七,纯文档+工具,无固件改动）**：esptool 读出 nvs 分区实物 + 逆向条目格式（权威出处 nvs_types.hpp）→ 复测工具 `tools/nvs_scan.py`;分区地址（分区表 0x8000 / nvs 0x9000 24KB / phy_init 0xF000 / factory 0x10000 8MB + 预留 4MB）与三方 registry（ll: alarms 32B + st_test 残留;phy: cal_* 三键、cal_data 1904B 大头;WiFi 闭源库 26 键;misc 无数据键）落档 PROJECT_MEMORY"存储 / NVS·Flash 数据地图",架构 §7.2 补指向;WiFi 驱动任务实测地址 0x3fcd9854。另:07:15 测试闹钟用户已 UI 删除并复位（日志 0 enabled + dump 全零双证据）,§6.9 六 remove 路径闭合收官〔2026-12-02 补注:本条中"st_test 残留"系初版脚本未解析状态位图的误报,该键实已 Erased,见 §6.9 八与 PROJECT_MEMORY #49〕 |
| 2026-12-02 | **文档同步（WiFi 审计结论落档,纯文档无代码改动）**：①架构 §5 任务模型新增 2026-12-02 注——WiFi/PHY 组件内部 NVS 为系统例外（闭源硬编码默认分区 "nvs" 与 `ll/alarms` 共用 24KB 分区,不可改道/不可换分区,可关但代价开机全量校准暂不做）;WiFi 内存三层归属（栈与硬件静态池必须内部 SRAM;动态 RX/lwIP pbuf/内部队列自动优先 PSRAM;PSRAM 到硬件恒有一次拷贝）;任务间数据交互四条契约（传值不传 PSRAM 指针/事件载荷 ≤16KB/PSRAM 大数据入队前拷内部 RAM/回调轻转发 + PSRAM 栈任务零 flash API）;②架构 §7.4 补系统例外一句;③进度 §6.2 待办与 §6.9 六末——合并层"同值跳过 + 同键合并"复议后暂缓,三动机已灭（寿命余量千万次/单 key 无批量收益/同步写 1ms 级）,降级为条件触发备选;④PROJECT_MEMORY #47 与 WiFi 内存全景补记。现有 app 层代码经审计全部满足四条契约,零代码改动;无需构建烧录 |
| 2026-12-02 | **统一 Flash 任务第二阶段：app_alarm NVS 改道完成并上板验证（§6.9 六）**：只改 `app_alarm.c/.h` + `CMakeLists.txt`——不再 include `nvs.h`，load/save 全部改走 `app_storage_nvs_*`；`fire()` 单次自删走异步（1s tick 不阻塞），UI 增删改走同步（返回即落盘），两者均为整份数组快照由 storage_task 串行落盘。静态验收：全工程直接 `nvs_*` 调用仅剩 `app_storage.c`，`main` 零匹配，app 层唯一 Flash 写入者收口。上板用 init 内临时自测（空表跑 add/update 同步写 + 每次启动一次与 fire 同路径的异步写），复位判据全中：`before=1`、`async nvs write done: ll/alarms (32 B)`、`alarm engine ready (1 enabled)`；自测已撤、bin 回 `0x2cdd80`、重烧后零 `ST:` 残留。**发现并记录 `ALARM_TEST_MIN_AFTER` 测试机制已失效**（init 早于 slow_tick，app_clock 无缓存，PROJECT_MEMORY #46，注释已补）。自测残留一条 07:15 每日闹钟，由用户 UI 删除以验证真实 remove 路径。另：合并层设计定调——数据按丢失代价分三类、默认 RAM、JS 只给显式保存接口；静默窗口不做，后续仅做零风险"同值跳过 + 同键合并" |
| 2026-12-01 | **收工二次自查补账（第一阶段落地后全仓回扫）**：架构 §7 总原则"可再生的媒体资源放 SD/Flash FAT"与 §13 开放问题⑦"factory 12M 后剩余 ~3.9M 是否立即建 FAT 分区 / 先保留不用,S6 再定"两处旧字样,与 12-01 已拍板的 LittleFS 决策冲突——前者改为"SD（FAT）或板载 storage（LittleFS）"并加决策补注,⑦ 划掉旧问题、改为已拍板状态指向 §7.4。其余文档（进度 §6.2/§6.9 五/§8、PROJECT_MEMORY §1a/#44/总账、架构头部/组件树/§5/§7.1/§7.2/§7.4）经回扫均已同步,需求/UI 跟踪/交互规范/tools README 不涉。纯文档补注,无二进制影响,无需构建烧录。另:push 首试 schannel 握手失败,换 `http.sslBackend=openssl` 后成功,入 PROJECT_MEMORY #45 |
| 2026-12-01 | **统一 Flash 任务第一阶段落地（`storage_task`,仅改 `app_storage.c/.h`）**：为 §6.9 第⑤项前置和 JS 零 flash 接触铺路。4KB 静态内部 RAM 栈、core 1、prio 3、8 项请求队列,`nvs_flash_init()` 移入任务;新增同步 get/set/erase（5s 超时,处理超时竞态）与异步 set（入队前复制数据）。NVS 实际读写缓冲统一内部 RAM,调用方栈/数据可在 PSRAM,读回在 Flash 操作完成后才拷回;单 blob 上限 4096B。临时 PSRAM 栈任务上板 6 项全 PASS/0 failures（调用方栈 0x3c302832,storage 栈用 1976/4096B,内部堆前后 102,635B 无泄漏）,flush 40ms 级,无崩溃/断言/复位;临时 `st_test` 键删除且未触碰 `alarms`。自测已撤、固件重建重烧还原（最终 bin 0x2cd990,零 `selftest` 日志）。首次 build 因临时 `esp_timer.h` 未声明组件依赖失败,改用 FreeRTOS 静态清理任务,未改 CMake。**本阶段不迁移 app_alarm、不引入 LittleFS/OTA、不动分区表**;文档同步：§6.2 后续待办、§6.9 三/五、§8 本条,PROJECT_MEMORY §1a/#44/内部 RAM 总账,架构头部/组件树/§5 任务表/§7.1/§7.2/§7.4（补记 LittleFS 与分区布局设计决策,均未落盘）;UI 跟踪/需求/交互规范/tools 文档经 grep 不涉,未改 |
| 2026-12-01 | **收工自查补账（省内存①落地后逐文档回扫,并清掉 11-28 挂账的"注释/档案与实测不符"）**：①进度 §6.1③ 标题与资源占用行补 12-01 补注（"内部 RAM 不够/只剩 11~16KB"系 11-27 查证时状态,现缺口已补平）;②PROJECT_MEMORY #40 补注、512KB 账本 IRAM 代码段 ~204KB→~122KB 并注明为 11-21 口径、结论行"200KB 待腾"改为"第①项已落地 +95.1KB、余约 100KB 视语音实测决定";③按 §6.9"顺带发现"清单逐项销账:`bsp_lcd.c` 第 65/153/440~442 行三处注释按实测更正（纯注释,增量 build 通过、零报错,无二进制影响无需重烧）,§6.8 实测记录、11-27 变更记录、PROJECT_MEMORY #39 三处"DMA 缓冲在 PSRAM"半对说法补全为"旋转缓冲在 PSRAM,但 esp_lcd 发送时 SPI 驱动仍在内部 RAM 中转 22.5KB";④UI 跟踪/需求/交互规范/tools 文档经回扫确认不涉,未改。体例:历史条目保留史实,以补注方式更正 |
| 2026-12-01 | **省内存①落地：关 7 个用不到的 LVGL 软件混合颜色格式（§6.9 五项清单第 1 项收官）**：`sdkconfig.defaults` 固化 7 个 not set + sdkconfig 同步直改 + reconfigure（保留 RGB565〔屏幕〕/ARGB8888〔透明变换中间层〕/RGB565A8〔图片旋转缩放〕/A8〔阴影〕）。map 实测 IRAM 211,200→124,672 字节（−86.5KB,比预估 62KB 多 24.5KB——格式裁剪让 gc-sections 连带回收失引用辅助代码）;上板实测（临时探针挂 flush perf 打点,量完即撤、固件已还原）：稳态内部堆 15,307→**110,443 字节**（+95.1KB,比 map 差值还多 10KB,含静态数据/对齐回收）、最大连续块 10,240→**49,152**（48KB）;flush perf 交互态 avg 40ms/max 44ms（11-28 自动翻页口径 38ms 同量级,场景不同）;零 unsupported color format 告警;9 页全翻+沙漏动画+切页动画+触摸,用户目视验收 ✓。**语音内部 RAM 缺口（65~78KB）就此补平**（余约 33KB 给 I2S DMA 缓冲与语音任务栈,引入时实测确认）。§6.9 勾销第 1 项并新增验收记录节;§6.2/§5 #11 同步;PROJECT_MEMORY 总账更新+LVGL 表第 18 条;架构文档资源约束/内存约束两处更新。纪律注在 defaults 注释:引入新素材类型时同步检查对应格式开关 |
| 2026-11-28 | **收工自查补账（逐文档核对 11-27/11-28 两天预研与实测后的表述）**：进度 §2 串口复位表述更正、§4 显示管线缓冲位置与耗时更新、§5 第 6/11 行与 S1.7 行补状态、§6.2 补"为语音腾内部 RAM"待办与页点重绘待查项、§6.3/§6.8 加现状注;PROJECT_MEMORY 内部 RAM 总账换成实测值、512KB 账本的 .data+.bss 构成与结论按 map 校准、WiFi 任务栈 6.6K→3.5K、#2/#26 加注;架构文档资源约束、任务表注、音频输入内存约束各补一条;UI 跟踪 flush 预算补实况、变更记录加实测条目。版本引用核对一致（需求 V0.9/架构 V0.9/交互规范 V1.6）;需求文档无内存条款,未改 |
| 2026-11-28 | **内部 SRAM 摸底：静态排查 + 基线实测（为语音腾内部 RAM 的第 1 步）**：map 排查发现 LVGL 占 IRAM 103KB、LVGL 内存池 64KB 与沙漏画布 32KB 在静态区;临时探针上板实测——屏幕 SPI 传输在内部 RAM 常驻 22.5KB 中转块（发一条命令令其回收,余量 63,863→86,395）,稳态内部空闲 15.3KB、最大连续块 10.2KB;新发现 LVGL 绘制线程 swdraw 另占 8KB 栈;量了全部任务栈水位、LVGL 池用量（稳态 24.7KB、峰值 30.3KB）、刷新基线（每帧约 38ms）。探针已撤、固件已还原、sdkconfig 未动;只摸底,未改任何正式代码或配置。结论、可省项和下一步见 §6.9,PROJECT_MEMORY #41~#43 |
| 2026-11-27 | **资料查证入档：音频/语音哪些内存必须在内部 RAM**（只查源码与官方文档,未上板）——I2S 驱动自己的 DMA 缓冲只能内部 RAM（默认约 3~6KB 一路）,交给 I2S 读写的数据缓冲可放 PSRAM;ESP-SR 除 PSRAM 外另需内部 RAM 约 65~78KB（AFE 链 49~60KB + MultiNet 16~18KB）,当前内部 RAM 只剩约 11~16KB。§6.1③ 资源占用一行按现行官方文档更正;PROJECT_MEMORY #40。另:写 flash 撞屏幕刷新已获用户目视复核（无花屏、无黑屏、无重启） |
| 2026-11-27 | **生死线实验第 ② 项通过 + 写 flash 撞屏幕刷新实测（搬迁前第 1 步收官）**：用存档代码的内部栈任务写分区表外空白扇区（全天七十多次擦写,读回核对一致）——核 0 写、核 1 写、不管屏幕、掐在界面正忙时写四种写法下,PSRAM 栈任务最长被停 28ms,数据与栈守卫完好,界面不卡不崩。屏幕 DMA/旋转缓冲在 PSRAM（2026-12-01 补:此处只说对一半,esp_lcd 发送时 SPI 驱动仍在内部 RAM 中转 22.5KB,见 §6.9）,与写 flash 相撞时传输不出错,被撞的帧慢约 26ms 后恢复（用户目视复核:无花屏、无黑屏、无重启）。数字与原始日志入 §6.8 实测记录;PROJECT_MEMORY #38 补充、新增 #39、§1a 补实测说明;测试代码已撤出固件并烧回干净固件,存档 `tools/experiments/psram_stack_test.c` 更新为实跑版本（含两种跑法开关） |
| 2026-11-27 | **JS 方案生死线实验 ①③ 通过（PSRAM 任务栈可用）**：临时测试任务钉在 core 1、不耦合业务——PSRAM 栈任务（16KB）与内部栈对照任务跑同一份负载,结果逐位相同;负载耗时慢约 1%（7340/7315 vs 7269/7276 ms）,栈峰值 ~3.1KB,任务切换往返 30µs 与内部栈无差别,不崩、界面照常。看门狗告警 2 次系测试负载占满 core 1 饿死 IDLE1,与 PSRAM 栈无关。数字、原始日志与附带发现入 §6.8"实测记录",PROJECT_MEMORY 加 #38;②flash 并发、④XIP from PSRAM、PSRAM 水位探针未做。测试代码已从固件移除（重新编译烧录,开机日志干净）,源码存档 `tools/experiments/psram_stack_test.c` |
| 2026-11-27 | **flash 操作与外部内存机制查证入档（§6.8,ESP32-S3 开发资产）**：JS 方案"生死线实验"动手前,用户逐轮追问把机制讨论透——写/擦 flash（及经 flash 驱动的读）期间两核缓存关闭,flash 与 PSRAM 同不可访问;PSRAM 栈任务不得调用任何走 flash 驱动的 API（读也不行）,别的任务写 flash 时它只是被暂停;flash 芯片无"XIP/写"模式切换。新增 §6.8 档案（速查表/五步机制/官方原文/源码出处）,PROJECT_MEMORY 关键约束增一行。**新发现**：`CONFIG_SPIRAM_XIP_FROM_PSRAM` 文档称可让写 flash 期间不关缓存,若属实则上述约束解除——未实测,列为 JS 实验第 ④ 项 |
| 2026-11-26 | **时钟卡 WiFi 叹号开机常驻修复 + 滑动卡片死机修复（"硬件回来后"待办第 1 项收官）**：①**开机叹号**（用户报，验收 ✓）：开机日志定位 got ip 4.3s 早于 UI ready 5.4s,NET_STATE 无人订阅即丢失,s_wifi_ok 停在 false;修复=app_ui_init 订阅后调 `app_net_is_connected()` 补初值（app_ui 组件新增 app_net 依赖）。首版修复失效教训（PROJECT_MEMORY #36）:补初值代码里再拿 LVGL 锁,而 app_ui_init 全程由 main 持锁调用,自己等自己 200ms 超时后静默跳过——日志"nav ready"与"net state init"相差正好 200ms 即铁证;去掉多余拿锁后两行相差 1ms,用户确认开机无叹号 ✓。②**滑动卡片有概率死机**（用户报;修复后用户简单测试未复现,按通过处理,未做长时间压测）:时钟卡被滑走销毁后静态控件句柄悬空,home_cards_set_net 仍会写它——WiFi 连不上时每 2.4s 重试一次、每次发 NET_STATE,恰逢时钟卡不在槽即写已释放对象;修复=卡片注册表增 destroy 钩子,时钟卡销毁前清零句柄（仅当句柄确属被删卡片层,PROJECT_MEMORY #37）。③on_net_state 拿不到锁时不再静默丢弃,打 DROPPED 警告（遗留未做补送,PROJECT_MEMORY #34）。④已知未修:开机电量可能短暂显示红色 0%（上报早于界面订阅,≤5s 自愈;用户定暂不处理）。编译 ✓、烧录 COM9 ✓ |
| 2026-11-26 | **内存水位探针校准档案（"硬件回来后"待办第 2 项收官）**：现板连上临时热点,四点齐全——before-init internal=38883 → after-init 15223（init 占 23660,无更深瞬时下探）→ start 最低 13167 → got-ip 最低 11231、回升至 16495;全链路峰值=27652 字节（27.0 KiB）,11-25 未连 WiFi 的两次为 29148~29320（28.5~28.6 KiB）——**记忆值 51K/40K 不成立**。发现:init 占用在启动间相差 3432 字节,原因未查。PROJECT_MEMORY"WiFi 内存全景"增实测一条+索引 #33;§6.2 该项勾销。另:SNTP 对时在现板全通;打开 COM9 会使板子复位（USB_UART_CHIP_RESET） |
| 2026-11-26 | **收工自查补账（11-25 自查结果当日未报出）**：逐文档核对 11-25 的阈值调整/换板/串口/代理——需求 §1、交互规范 §八、UI 跟踪仅文字描述、不涉数值，无需改；补齐 3 处不一致：①架构任务模型表 `motion_task` 行按实现更正（200ms 轮询/栈 3KB，原写"中断驱动/4KB"，S1.5 起的偏差）；②架构风险表 ② 补实况（无滞回区间、阈值 0.50g、零偏余量，指向 PROJECT_MEMORY #31）；③§6.2"硬件回来后"小节标注 11-25 起换板开发，并记入现板内存探针 3/4 点读数（峰值≈29KB，缺 got-ip，未校准档案）。架构文档不升版本（属更正，非设计变更）；§6.6 标题的串口标注经用户确认不做 |
| 2026-11-25 | **换板后方向切换难 → 阈值 0.70→0.50**：换用另一块板子（串口 COM9）后 USB 朝右要倾斜很多才切。排查：阈值逻辑自 S1.5 未动且两方向对称（git 历史确认）；根因=**芯片个体零偏**（QMI8658A 数据手册 Table 7：初始零偏容差 ±100mg、温漂 ±1mg/°C）叠加 0.70g 阈值余量不足（后仰 45° 时余量仅 0.007g）；当日 monitor 日志实证：USB 朝右后仰约 31° 时 ay=−0.86 正常切，后仰约 45° 时 ay=−0.70 判 flat 不切、约 1s 后立直才切（该板零偏值未测得，日志无 USB 朝左读数）。**修复：`AXIS_LONG_THR_G` 0.70→0.50**（app_motion.c 一行；可切范围后仰 ≤45°→≤60°，45° 时余量 0.2g；短边轴阈值 0.40 不动）。编译 ✓（仅重编 app_motion）、烧录 COM9 ✓、启动日志正常；**手感验收 ✓**（用户实测，USB 朝右可正常切换）。未做：逐板零偏校准（芯片支持 `CTRL_CMD_ACCEL_HOST_DELTA_OFFSET`，偏移掉电丢失需开机重写，可存 NVS），阈值仍不够时启用。⑵环境入档（§2）：当前串口 COM9、push 需走系统代理；PROJECT_MEMORY 增 #31/#32，#21 标注现板串口 |
| 2026-11-23 | **WiFi 内存档案对账校准（上下文重建后逐项核对代码/sdkconfig/git）**：①PROJECT_MEMORY 裁剪定稿块删 RX_MGMT=2（sdkconfig 有值但 defaults 未固化,上次结论对内存无感）;②内部 RAM 总账改"≈ 大头项"并注明相加 75.8K、约 40K 未列（系统任务栈/NVS/碎片）,精确值待真机;③新增"未砍候选项:IPv6 仍开,先不动,真不够再关";④代码注释校准（app_net.c "延时 1s"→实际 50ms,删"40KB/~25KB/~12KB"无据数字;main.c 同）,纯注释不改行为;⑤开发规范新增"改文件前先确认"。**esp_wifi_init 瞬时峰值（用户记忆 51KB/注释曾写 40KB）未入档,待真机复核**;⑥收尾:倒计时卡 11-21 三次微调入档;时钟卡重建后网络图标状态修复（**未真机验收**,下次烧录时验:连 WiFi 后时钟槽切走再切回,叹号应保持消失）;ui_home_cards 重复声明清理;⑦文档"淡入 150ms"→"滑动切换 160ms"与代码对齐（用户定稿:卡片切换=滑动,与其他交互一致）;⑧版本引用回扫:交互规范升 **V1.6**（4.2 两处动画改滑动）;现状型旧版本号更新——UI 跟踪头部/§2"规范 V1.4→V1.6、架构 V0.8→V0.9",进度头部与 §4 树"需求 V0.1→V0.9",§5 #5"架构 V0.8→V0.9",架构依据行"需求 V0.2→V0.9",需求"当前阶段说明"V0.2→V0.9（历史记录行里的旧版本号保留为史实）;⑨头部"代码基线"说明更正（厂商原始代码已被自研组件全面替换,原始版见仓库初始提交）;⑩app_net 加内存水位探针（log_heap×4：before-init/after-init/after-start/got-ip），min=开机以来内部堆最低水位即真实峰值；口径与 esp_get_free_internal_heap_size 一致（8BIT|DMA|INTERNAL，只统计可 DMA 的内部堆）；**板子已送外测、未实测**，回来后读日志校准峰值（51K/40K）与总账；编译 ✓；⑪**JS runtime 方案预研+网络查证（畅想转预研）**：技术路线=QuickJS 系引擎+PSRAM 堆/PSRAM 栈+专用 SPIRAM 分配器（不动全局 malloc 路由）；内存账初评（SRAM 11.4K→~7K、PSRAM ~1MB、flash ~1.1MB,全为估算待实测）；**官方文档+真实案例确认:PSRAM 栈任务自己调 flash/NVS 必崩**（flash 写期间 cache 禁用→PSRAM 不可访问）→设计纪律=脚本任务零 flash 接触（NVS/文件走 C 侧内部栈,ESP_LOG 走 UART 不写 flash）；意外收获=官方组件注册表已有 makgordon/esp-mquickjs（Bellard MQuickJS 的 ESP32-S3 IDF 封装）可作 spike 首选；栈实验通过才进引擎 spike,方案细节文档同步到 §6.2 待办 |
| 2026-11-21 | **WiFi STA + SNTP 对时全链路打通（9 轮内存战役,用户两条关键建议定乾坤）**：app_net 实体化——硬编码热点(WIFI_TMP_*)→连→SNTP(ntp.aliyun.com)→`LL_EV_TIME_SYNCED`→app_clock 写 RTC;时钟卡 WiFi 图标钩子连通(连上叹号消失)。**内存战役**（内部 RAM 116KB 装 LVGL+WiFi+多任务,差 ~48KB）：①DMA 中转缓冲→PSRAM(用户建议,+11KB);②删背光空转任务+clock/alarm/timer/power 四任务合并 slow_tick(用户建议,+13KB);③WiFi TX 静态缓冲 16→6(esf 池大头,+16KB);④RX/mgmt/lwIP/保留池全链裁剪(+8KB);⑤WiFi 最先启(esf 须堆完整时拿大块)+所有任务降级兜底(失败≠abort)。**9 个坑入 PROJECT_MEMORY #24-#30**（含 WiFi 内存全景 27.4KB 常驻账/sdkconfig 裁剪定稿/reconfigure 纪律/iPhone 热点最大兼容性=2.4G）。真机验收：连热点→got ip→SNTP 对时→时钟准 ✓ |
| 2026-11-21 | **切页动画悬疑破案（历时半下午,5 轮假设-实验循环）**：现象=触摸切页零动画,但①自动切页(无触摸)每次有动画 ②用户"等 3s 页点消失后滑有动画"。**根因：单缓冲 DIRECT 下 screen 动画自身的 invalidate 唤不醒渲染定时器,而其他动画(页点淡入/卡片滑动)的 invalidate 可以唤醒**——"等3s"场景正是页点淡入(150ms)伴生渲染了切页前半段。**修复=切页动画期间 33ms"渲染心跳"**（立即首拍+周期 invalidate 两屏,动画结束自停;首版 invalidate 3 屏全屏曾把 LVGL 任务打爆饿死触摸——教训:kick 只踢激活屏+目标屏）。中间排除的假设：占位页视觉(内容页间也无动画)/sync 漏拷复燃/OVER 替代 MOVE(单屏动画同样 0 帧,反证非双屏机制)/双缓冲回归(用户观察推翻)/静置首滑丢失(臆断,用户否认,撤回)。另本日：手势阈值 50→30(短划更灵敏)、时钟卡三轮设计迭代(状态行 flex/闹钟行尾/WiFi叹号蓝牙隐藏钩子/切卡去重复位)、LVGL vendor 首处正式修改(scr anim 加 ease-out 曲线,带 LocalLife 注释) |
| 2026-11-21 | **U3 主页两阶段推进（用户方案升级：三栏→三槽卡片）**：①上午按设计稿完成三栏版真机验证 ✓;②用户提出**三槽摘要卡片**新方案——三等分、每槽独立上下滑循环换卡、自由组合,当晚完成**架构落地**（用户只要架构,卡片视觉由其亲自设计后填充）:新增 `ui_home_cards` 组件（槽位/卡片注册表 create-refresh 插件接口/滑动切换 160ms（原误写"淡入 150ms",11-23 对齐代码）/同卡不重复占用）;nav 层增竖向手势转发钩子（仅主页注册,其他页零影响）;现役 4 卡临时样式：时钟卡2（时间/日期/下一条闹钟+状态行🔋⚡📶蓝牙——状态合并入卡,右上角独立电量取消）、天气占位、倒计时摘要（app_timer 实数据）、提醒占位;v1 旧版式经样式三件套表保留为夜间（U12）。文档同步：需求 §1/§四 V0.9 增补、交互规范 **V1.5**（4.2 重写:卡片模型+清单+待设计标注）、架构 **V0.9**（§10+组件树）、跟踪 U3 拆 U3/U3a（U3a=卡片视觉,等用户设计）。真机验收：三槽独立切换/循环/跳过重复卡/左右滑不受扰 ✓ |
| 2026-11-10 | 创建文档；梳理厂商例程结构、环境依赖、硬件引脚；确认代码为未修改原始状态 |
| 2026-11-10 | 新增 LocalLife 需求文档 V0.1（`需求/需求文档.md`），项目定位由 TPMS 显示验证调整为本地优先的智能桌面生活终端；更新项目概述、进度规划、待办清单与技术预研项 |
| 2026-11-10 | git 仓库初始化（初始提交含厂商原始代码 + 需求/进度文档）；首次 `idf.py build` 编译通过（产物 bin 801KB），记录本机 EIM 构建环境；待烧录验证 |
| 2026-11-10 | 依赖 vendor 化：`managed_components/` 全量入库（lvgl 9.5.0 等 6 组件，约 180MB / 4780 文件），仓库共 4798 文件，clone 后可离线构建 |
| 2026-11-10 | 烧录验证通过，进度 #4 完成。首次修改厂商代码：widgets demo profile 页个性化（头像换为 open_picture.jpg 圆形裁切 ARGB8888、名字 XiaoXUE、简介 "This is a gift from HangZhou, to XiaoXue"），提交 f792132 / 1fad4ea |
| 2026-11-10 | 技术预研（语音与音频方向）完成：确认 ES7210 双 MIC + ES8311/NS4150B 音频硬件、esp_codec_dev 链路移植方案、ESP-SR 与 esp-tts 可行性及资源占用；结论见 §6.1，#6 转 🔶 |
| 2026-11-10 | 需求文档经六轮讨论迭代 V0.2→V0.6（横屏+IMU 方向自适应、小夜灯、今昨温度对比+穿衣提醒、电源与电池、功耗档位+沙漏+手势页面限定+导航返回）；软件架构文档同步演进至 V0.6（新增 §11a 小夜灯 / §11b 电源档位 / §11c 沙漏 + 局部刷新列入 S1）；新增开发规范（§7：自研代码用 C，C++ 库可直接用）；审核通过后一并提交（2755b2b），**#5 架构设计完成** |
| 2026-11-10 | **S1.7 显示+触摸全链路修复定稿**（历时一天的多轮真机排查）：①二分定位 AXS15231B QSPI 驱动仅支持顺序流写（RASET 无效、0x3C 续写），S1.3 的脏区条带刷是花屏根因；②flush 重写为前缀刷 + tile 旋转 + 乒乓 DMA（148ms→~20ms/帧）；③触摸四角实测标定，read_cb 改供物理坐标（LVGL indev 层自动旋转，手动映射属二次旋转）；④关闭屏上 perf monitor（sdkconfig.defaults 固化）——其自刷新循环是空载持续重绘根源；⑤LVGL 集成五条隐藏机制沉淀入项目记忆。诊断页两方向（90/270）显示+触摸验证通过，**S1.7 完成**；教训：LVGL 移植层改动必须先读源码确认机制，不可只抄厂商补丁 |
| 2026-11-10 | **S1.5 bsp_imu + app_motion 方向自适应完成**：新增 bsp_imu 组件（QMI8658 寄存器级纯 C 驱动：软复位→WHO_AM_I→加速度计 ±2G/低功耗 11Hz，不走 SensorLib C++ 库）；app_motion 实体化——200ms 轮询、横放判定（长边轴 >0.7g 且短边轴 <0.4g）、3 次防抖、持锁切旋转 + 广播 LL_EV_ORIENTATION。**轴映射真机标定**：屏幕长边 ∥ IMU Y 轴，ay>0=USB 左横→ROTATION_90、ay<0→ROTATION_270。IMU 硬件失败静默降级不阻塞整机。真机验证：来回翻转画面 ~1s 内稳定跟转、平放不动、事件总线发布/订阅链路通、旋转后触摸正确。**S1.5 完成**，S1 骨架仅剩 S1.6（电源） |
| 2026-11-13 | **触摸读取策略定稿（§6.4 档案）**：真机定位触摸芯片为低频/边沿式报点（按住静止不报、拖动 200~400ms/帧）；定稿方案=10ms 采样+空报文 30ms 去抖判抬起。过程中排除一个隐藏 bug：空报文立即判 RELEASED 造成按下状态高频振荡→LVGL indev 状态机进入异常子状态、后续点击被吞数秒（"点一下等几秒才响应"）。GPIO8(TCA9554 INT)门控方案实测失败（保持型中断不清不复位），失败原因档案化。10Hz label 迟滞归因显示管线帧预算（60ms/次），留 S2 真实 UI 验收，根治靠 §6.3 局部刷新复活 |
| 2026-11-13 | **S1.6 bsp_power/app_power 完成,S1 骨架 7/7 收官**：①原理图确认电源架构（USB 强制上电/KEY1@GPIO16 硬件使能电池 MOS/SYS_EN@EXIO6 自锁/VBAT 200K:100K 分压→GPIO4）;②ETA6098 STAT 飞线 GPIO5（充电中=低,兼作 USB 在线检测）;③VBAT 链路两轮标定——先发现 2.5dB 衰减高档饱和（>3.9V 钳制）,换 6dB+可调电源九点标定系数 1008（±12mV）;④低电保护 ≤3.30V 屏显提示 3s 强制关机（开机 1s 首检,充电豁免）;⑤KEY1 长按 2s 关机/短按开机真机验证通过;⑥诊断页临时电量屏显（S16_BATTERY_LABEL 开关,标定后可移除） |
| 2026-11-13 | **开机体验（V0.7）**：修开机花屏——LVGL 启动前向面板直发全屏黑色再点亮背光（此前背光亮起时面板 RAM 为上电随机数据）;新增开机图接口（app_ui `BOOT_LOGO_ENABLE`/`BOOT_LOGO_IMG` 编译开关,显示 3s,持锁绘制+让锁延时不饿死刷新任务）,素材规格 640×172/RGB565/小端 C 数组 ~214KB,当前 NULL 跳过待素材接入。需求 V0.7 + 架构 §10 启动时序 + 进度文档同步更新 |
| 2026-11-18 | **S2.4+S2.5 完成,S2 时钟阶段 5/5 收官 🕐**：UI 主页 v1 替换诊断页（时间 48px 冒号闪烁/日期星期/电池图标 4 档+⚡/响铃横幅 STOP）;真机验收：闹钟 18:30 精确触发+横幅弹出+触摸 STOP 停铃（正式 UI 触摸首战）;测试闹钟归零。**踩坑记录（§6.7 后 LVGL 又一坑）：label 的 transform_scale 放大走图层渲染路径,每帧 malloc 大缓冲+全量重绘,LVGL 任务占满 core0 饿死 IDLE0 触发看门狗——放大文本须用自定义字体文件（§7.6）,勿用 transform**。优化：日期/星期按分钟跳变才重绘 |
| 2026-11-18 | **S2.3 app_alarm 完成**：闹钟引擎实体化（NV 存储断电不丢/单次触发自动禁用/每日重复/同分钟去重/LL_EV_ALARM_FIRED 事件/30s 无操作自停铃）;app_storage 实体化（NVS 初始化,namespace "ll"）。真机验证：测试闹钟（开机+2min）精确触发、事件链路（app_ui 订阅日志）、自动停铃、单次禁用落盘全部通过 |
| 2026-11-18 | **S2.1+S2.2 完成（bsp_rtc + app_clock）**：PCF85063 纯 C 驱动（BCD/Zeller 星期/OS 有效性检测）+时间服务（1s 读缓存/编译时刻自动校时/统一校时入口）。真机验证：走时精度对比手机通过（±20ppm 档内）;**断电走时实测通过——风险⑮ 消解：PCF85063 断电保持走时,关机后闹钟可用的前提成立**。SNTP 对时归 S5 |
| 2026-11-13 | **电量满格门槛按供电状态双门限定稿**：充电中（CV 被顶在 4.2V）≥4180 才显 100%（真满）,4100~4179 显 90%;电池供电（充满拔线回落 ~4.1x）≥4100 保持 100%,4000~4099 显 90%。其余八档两态共用,曲线单调。此前单门槛 4200 会在拔线瞬间从 100% 掉档。S2 UI 沿用 `ll_battery_state_t.percent` 不受影响 |
| 2026-11-20 | **沙漏增补：DONE 态再次翻转=重来**（on_orientation 状态过滤放开 DONE,翻转即 cancel+同时长再启;运行/暂停仍只转屏）;真机验收 ✓。需求 §8/交互规范 4.9/架构 §11c/跟踪文档同步 |
| 2026-11-20 | **U5 沙漏页完成（含显示管线两项定稿变更,全天 6 个真机 bug）**：①app_timer 实体化（IDLE/RUNNING/PAUSED/DONE 四态+FIRED/STATE 事件,引擎独立 UI 隐藏照跑）;②ui_page_hourglass：canvas 自绘沙漏（黑底白描边白沙,上下盖板+收腰,下腔锥形圆头堆积）+档位 2×3+右上竖版按钮三态切换+翻转启动;③**交互定稿（用户驱动三轮）**：启动手势由竖放改**横放掉头翻转**（复用方向自适应事件,物理隐喻"翻转沙漏"）;沙量规则=初始平铺 60%/启动上腔 60% 起/下腔锥形封顶 60% 圆头 R2/DONE 保持;需求 §8/§四+交互规范 4.9 同步。**真机 bug 六连修**：(a) 下腔三角画反（倒三角→腰窄底宽）;（b) canvas RGB565 直写网页色 0x080A0E 截断成深蓝（须位域转换,白色碰巧正确掩盖）;（c) 锥堆行数 off-by-one,heap_h=4 时除零复位（addr2line 解析 backtrace 定位）;（d) lv_refr_now 在 esp_event 任务执行复位（跨上下文限制）;（e) 主题 80ms transition 曾关 0 修按键闪（后确认闪烁真因是 sync 漏拷,已恢复）;（f) **双缓冲 sync_areas 漏拷→陈旧像素闪烁,根治=改单缓冲 DIRECT+前缀刷统一全量**（档案 §6.3 增补）。另：**横滑切页加 350ms 手势冷却**——触摸芯片拖动报点间隔(200~400ms)超过去抖窗口(30ms),一次长滑被拆成多次手势连切多页。真机验收：翻转/按钮启动、暂停继续取消、重来返回、两方向无闪烁 ✓ |
| 2026-11-19 | **页点自动隐藏（用户建议）+ 触摸假点回绕 bug 修复**：页点改为"触摸淡入 150ms,3s 无操作淡出,二级页隐藏,程序切页点亮"（top layer 容器+anim opa+500ms 空闲检查;触摸感知=indev 级 PRESSED/RELEASED 事件）。实现中真机暴露 **S1.7 潜伏 bug：去抖计数器 uint8 回绕**——静置时每 2.56s 一个假 PRESSED（残留坐标）,页点计时被清零永不隐藏;证据链=tap 日志零输出（无真报文）+假点间隔与 256×10ms 精确吻合。修复=计数钳位一行（档案 §6.4 补充,附教训"计满保持语义必须钳位"）。真机验收：静置 3s 淡出/触摸淡入/切页显示/二级页隐藏 ✓ |
| 2026-11-19 | **U4 闹钟页完成（首个真功能页+二级页机制）**：①nav 扩二级页 push/pop+**左边缘(40px)右滑返回**——起点判定因 lv_indev_t 结构体 LVGL9 私有化,改订阅 indev 级 PRESSED 事件自记按下点;②`ui_page_alarms`：列表（时间+重复文案+开关+🗑删除）+新建页（时/分滚轮+4 档重复胶囊 2×2+保存即 pop 刷新）;③app_alarm 扩 4 档重复（WORKWEEK/MON_SAT 触发按 weekday 过滤,0=周日）+**get_with_ids 修槽位错位 bug**（get_all 压缩序号≠槽位,空洞时开关改错条目）;④需求 §1+交互规范 V1.2 同步 4 档定稿。**字体坑 ③**：半角 ASCII 经 --symbols 传参丢字符（':' '/'）→ 冒号方框,改 --range 0x20-0x7E 全量（tools/fonts 档案）。真机验收：新建/开关/删除/边缘返回/**NVS 重启不丢**/响铃触发链路 ✓ |
| 2026-11-19 | **U2 中文字体完成**：思源黑体（Noto Sans SC）三档字体——16/24px GB2312 一级 3755 字+全角符号+**60 个 LVGL 图标合并**（FontAwesome woff 取自 lvgl 包,图标+中文单 label 混排）、64px 数字等宽（adv_w 全 568,时间跳动不抖）。工具链：便携 Node+lv_font_conv 1.5.3,生成脚本入库 `tools/fonts/`（字体源 8.3MB 不入库,URL 在脚本注释）。主页时间 48→64px、日期星期中文、占位页中文名。bin 1.04→2.10MB（factory 8MB 余 75%,音频扩分区时重估）。**真机两坑修复**：①64px 缺空格 glyph→冒号闪烁时缺字方框（数字字体也须含空格）;②LV_SYMBOL 图标不在中文字库→FontAwesome 按码位段合并。真机验收：中文渲染/等宽/冒号闪烁/图标混排 ✓ |
| 2026-11-19 | **U1 横滑导航框架完成**（UI 跟踪 U 系列）：新增 `app_ui_nav` 组件（9 页注册表/indev 级手势订阅/MOVE 切页 200ms 防重入/top layer 页点指示器/占位页工厂）;app_ui 主页 v1 **布局零改动**挂为第 1 页+生命周期钩子（离页暂停 1s timer）;bsp_lcd 暴露触摸 indev。**源码级确认三条机制**（写入头注释）：GESTURE 事件不冒泡到 screen（订阅 indev 级）、MOVE_LEFT=新屏从右滑入、滚动控件消费滑动时不触发手势（"滑动控件优先"由 LVGL 天然保证）。真机验收：往返 8 连切全命中、到头不越界、动画 avg 18ms/帧 max 30ms、**低频报点下手势判定可靠（担忧解除——单点大位移易累计超 50px 阈值）**。另：Git Bash 一条龙编译命令入档（§2,PowerShell Bypass+删 MSYSTEM） |
| 2026-11-19 | **UI 导航模型定稿（横滑切换）+ UI 跟踪文档建立**：引入设计稿 `XueDING_UI_640x172_PNGs/`（9 页 PNG+交互规范 V1.0→V1.1）;盘点后**取消功能导航页**——一级页面平级左右滑动直接切换（GESTURE 触发+MOVE 动画 200ms,线性不循环）,二级页左边缘右滑返回,相册页切页改上下滑;开机图实物定稿不再改。需求 V0.9（§四）/架构 V0.7（§10 页面与导航重构）/交互规范 V1.1 三文档同步修订;新建 `UI设计开发跟踪.md`（页面总表+缺失稿清单+U1~U13 任务序列,U1 横滑框架/U2 中文字体为公共前置）。设计稿缺口：新建闹钟页、沙漏运行态（★★）等,见跟踪文档 §4 |

---

## 9. 长期测试观测（慢变量记录）

> 记录需要长时间积累的指标：关机/待机掉电率、各工况功耗、电池健康等。
> 格式：日期 + 场景 + 原始数据 + 初步分析；结论随数据点积累更新,不急于下定论。
> 测试要点：记录"起始电压"时最好静置片刻（充电后电压有弛豫回落）,口径统一用屏幕/串口读数。

### 9.1 关机静态掉电（KEY1 关机后的电池压降）

| 日期 | 场景 | 起始电压 | 结束电压 | 时长 | 压降 |
|---|---|---|---|---|---|
| 2026-11-13→14 | 充满拔线,KEY1 长按关机,室温放置 | 4128mV（充满拔线后读数） | 4101mV（开机稳定后读数） | 9h | 27mV |

**初步分析**：27mV/9h ≈ 3mV/h。其中含**充电后电压弛豫回落**成分（电池充满断电后端电压本就会缓慢回落几~几十 mV）,未必全是真实漏电——KEY1 关机后 SYS_EN 释放、电池 MOS 断开,理论关机电流应接近零。
**下一步分离变量**：再次关机放置 24h 后读数——若电压趋平（日降 <10mV）则为弛豫主导 ✓ 无忧;若继续 ~3mV/h 线性下降则存在真实关机漏电（需查电池 MOS 关断/外围电路）。

### 9.2 待机/运行功耗（待积累）

（S2 实现息屏/浅睡后开始记录：电池供电息屏待机电流、亮屏运行电流、播放音频电流等）

### 9.3 开机功耗（待积累）

（记录开机峰值电流/一次开机的电量消耗,需电流表或电量差值法）

**——以下 2026-11-14~15 实验与推导——**

**方案 B 首版实施与失败**：
- 实现链路打通：项目根 `bootloader_components/my_boot_hooks/`（官方 EXTRA_COMPONENTS 机制,钩子组件编译链接进 bootloader;`bootloader_hooks_include` 空函数满足链接器 -u 强制符号;组件需 REQUIRES hal soc esp_rom）。**构建坑**：新增 bootloader_components 后必须清 `build/bootloader`+`build/bootloader-prefix` 并 reconfigure,否则子工程用旧 CMake 缓存不吸收新组件
- 实验1（IO42 拉低）：钩子执行有日志,背光不灭——**实测推翻"IO42 低=背光灭"**（该假设源自对 07 例程 pwm_off_early 的误读:其真实意图是 LEDC 初始化前钳住调光脚防悬空漂移,非关屏）
- 实验2（IO42 拉高,FB 反驱动假设）：同样无效
- 电路认知修正：**CTRL(EXIO1)=AP3032 真正开关**（TCA9554 上电高阻期被 100K 上拉顶高→芯片常使能）;FB(IO42)=亮度反馈调节,拉高拉低都不改变使能态。EXIO1 上电默认态=TCA9554 复位后全口输入(配置寄存器 0xFF)=高阻
- 对照实验：烧厂商 07 例程同样开机花屏 → 板子固有行为
- 网络查证佐证：Reddit 同板同问题帖（按 boot 键 1 秒垃圾图像,社区结论=硬件改线背光控制）;官方文档确认该板背光引脚有版本变更史

**用户 RC 分析与新方案 A'''**：
- CTRL 网络 = 100K 上拉 × 1μF 到地,τ=100ms → 上电 V(t)=3.3(1-e^(-t/τ)),充到 AP3032 VIH(估 1.2~1.5V)需 **40~60ms** → 上电确有黑窗但人眼无感,花屏主体为其后 ~950ms
- **A'''：1μF 并联 10μF** → τ=1s → 黑窗 0.6~0.9s,正好盖住 bootloader 期。关背光场景已验算安全：TCA9554 推挽直驱(几Ω)充放 10μF 为 μs 级,息屏/亮屏无延迟;断电时背光随电源塌落自然灭且更平滑;无静态功耗（对比 A'' 10K 下拉背光开时漏 0.33mA）
- A''（EXIO1 加 10K 下拉,非 100K——100K 对 100K 分压得 1.65V 不确定区）亦可选

**方案 B''（纯软件,时间账成立,用户思路）**：
- bootloader_before_init 钩子 @ t≈20-25ms,裸写 I2C（2 事务×0.3ms + 引脚配置 ≈2ms）→ ~27ms 完成,**赶在 RC 窗口关闭(40-60ms)前**把 EXIO1 拉低 → 零硬件根治
- 注意 after_init(t≈100-150ms)已出窗——B 首版失败的另一原因
- 代价：before_init 环境极裸(BSS 未清禁用全局变量/SPI flash 未初始化/无日志),GPIO47/48 IO MUX+矩阵+I2C 控制器命令链纯寄存器级 ~100 行,调试手段少;写错寄存器可能挂 bootloader(esptool 可救)

**当前三选一（决策中）**：B''（纯软件,风险中,先试 2 轮不成止损）vs A'''（并 10μF 电容,确定性 100%）vs A''（10K 下拉）。代码现状：bootloader_components/my_boot_hooks 留存（IO42 拉高实验版）,转 A''' 时应移除。

### 6.6 USB-Serial-JTAG 查证档案（2026-11-14）

**本板 USB 的本质**（2026-11-14 那块板的口号是 COM4;现板 2026-11-25 起是 COM9,机制相同）：ESP32-S3 内置 USB-Serial-JTAG 控制器（引脚 GPIO19=DM / GPIO20=DP，USB-C 直连无桥接芯片），**三合一共享一根线、同时在线互不干扰**：

```
USB-Serial-JTAG（→ 电脑虚拟 COM 口）
├── Serial（虚拟 COM 口）
│    ├── 日志输出 ← ESP_LOG（idf monitor / PuTTY / 任意串口终端均可,不必走 IDF）
│    └── 烧录 ← esptool 经 COM 口令芯片进 ROM 下载模式写 Flash
└── JTAG ← 断点/单步/变量调试（OpenOCD / IDE 调试器）
```
- 烧录走 **Serial** 不是 JTAG;COM 口同一时刻仅一个程序可打开（串口天然属性,非功能冲突）。
- 本项目 console 当前走 UART0（GPIO43/44）,日志经 monitor 转显;如需单 USB 线方案可改 `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG`（暂不动）。

**DP/DM 电平检测 USB 插入：不可行（查证结论,勿再尝试）**
1. GPIO19/20 被 USB-Serial-JTAG 外设占用,强行 gpio_config 接管会毁掉烧录/调试/日志通道;
2. 电平语义不可靠:未插入时芯片侧悬空（读数不定）;插主机后 D+ 仍高（设备 1.5K 上拉）,D- 被主机 15K 下拉;充电器行为不一（有的短接 DP/DM、有的全悬空）;
3. **USB-Serial-JTAG 模式下芯片不暴露 VBUS 状态寄存器**（查 `usb_serial_jtag_reg.h` 无 vbus 位;OTG 模式 GOTGCTL 有 vbusvalid 但切 OTG 即失去 Serial-JTAG,因小失大）。

**定论（2026-11-14 修订,最终）**：采用**电池电压沿检测**（用户提出,零硬件）：插入 USB 瞬间充电电流抬升端电压 +0.1V 级跳变、拔出瞬间回落（满电时最弱 ~0.03V）、正常放电缓变（≤2mV/5s 采样周期;2026-12-11 复核:当时实际就是每秒采样,#94）——以相邻采样差值的阶跃沿判定插拔,阈值 +50/-25mV、连续 2 次确认去抖（防大负载瞬变的内阻压降假沿）；实现后细化为"候选 + 一拍验证"：超阈值拍记为候选，下一拍反向回落 ≥15mV 判假沿丢弃，否则确认。**STAT 飞线（GPIO5）弃用**,相关代码移除,飞线存量可不拆;不做多信号协同（单一路径纯软件推断,用户决策）。开机初值：首测电压 ≥4100 判外电在线。残余边界：满电插拔沿最弱,偶发漏检时显示状态滞后,由后续插拔或跌破 4100 自愈,无功能损害。
