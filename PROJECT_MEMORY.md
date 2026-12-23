# PROJECT_MEMORY — LocalLife 全局坑与教训

> **定位**：项目级"踩坑总账"。新人/新会话接手**先读此文件**，再按指针深入。
> **规则**：修完一个坑 → 在 §索引 加一行（日期/一句话教训/详情指针）；同类坑只补差异。
> 与其他文档的关系：进度文档 §6 是**完整技术档案**（本文件只做索引）；AI 助手的私有记忆（如有）不得作为唯一载体——**一切教训以本文件与 §6 为准**。

---

## 1. 索引（按类别）

### 硬件契约 / 显示管线

| # | 日期 | 坑 | 一句话教训 | 详情 |
|---|---|---|---|---|
| 1 | 11-10 | AXS15231B QSPI 只支持从 y=0 顺序流写（RASET 无效,0x3C 续写） | 任意窗口直写必花屏——驱动契约先实测再设计 flush | 进度 §6.3 |
| 2 | 11-10 | 整帧 PSRAM 列式旋转 148ms/帧 | tile 16×16 转置+DMA 乒乓 → ~20ms/帧（2026-11-28 复测约 38ms/帧,见 #41） | 进度 §6.3 |
| 3 | 11-20 | LVGL 双缓冲 DIRECT 的 sync_areas 漏拷 → 随机闪旧像素 | flush 同步等 DMA 时双缓冲零收益,直接单缓冲根治 | 进度 §6.3 |
| 4 | 11-20 | 270 方向短前缀与 90 行为不对称 | 前缀刷统一全量 10 块,~10ms 代价换一致性 | 进度 §6.3 |
| 5 | 11-13 | bootloader 期 ~1s 花屏（背光 CTRL 硬件上拉） | app 软件无法触及,三方案挂起中 | 进度 §6.5 |
| 60 | 12-03 | 背光调光范围真机标定（U12a.1）:LEDC 50kHz 8bit,**duty 0 = 最亮、255 = 灭**,不是线性感知——duty 30 以下与 30 无差别、155 以下看不清,可用区间 **30（最亮）~155（最暗可读）**,用户目视定稿;映射 `duty = 30 + (100−pct)×125/90`（pct 10~100）。原理:GPIO42 PWM 经 RC 进 AP3032 FB 脚（基准 0.6V）,duty 越小反馈电压越低、恒流环输出越大 → 反直觉"低 duty=亮"（与 #57 ④"宏含义必查"同源）。 | **调光类外设的有效区间必须真机标定,两端死区裁掉后再做用户映射** | bsp_lcd.c `bsp_lcd_set_brightness`;UI跟踪 U12a.1 |

### 触摸 / 输入

| # | 日期 | 坑 | 教训 | 详情 |
|---|---|---|---|---|
| 6 | 11-13 | 触摸芯片低频/边沿式报点（按住不报,拖动 200~400ms/帧） | 10ms 采样+空报文 30ms 去抖;空报文≠抬起 | 进度 §6.4 |
| 7 | 11-13 | 空报文立即判 RELEASED → 状态振荡 → 点击被吞数秒 | 去抖窗口必须够长 | 进度 §6.4 |
| 8 | 11-19 | 去抖计数器 uint8 回绕 → 静置每 2.56s 假 PRESSED（可致误点击） | "计满保持"语义的计数器必须钳位 | 进度 §6.4 |
| 9 | 11-20 | 拖动报点间隔>去抖窗口 → 一次长滑拆成多次手势连切多页 | 手势层加 350ms 冷却（一滑一页） | nav 代码注释 |

### 传感器 / IMU

| # | 日期 | 坑 | 一句话教训 | 详情 |
|---|---|---|---|---|
| 31 | 11-25 | 换板后 IMU 个体零偏 → USB 朝右要倾斜很多才切（0.70g 阈值余量仅 0.007g） | 判定逻辑两方向对称时先查器件个体差异;阈值须留 ≥0.1g 余量盖住芯片零偏容差（±100mg,数据手册 Table 7） | 进度 §8 11-25 |

### 事件 / UI 状态

| # | 日期 | 坑 | 一句话教训 | 详情 |
|---|---|---|---|---|
| 34 | 11-26 | 界面忙时（等 LVGL 锁超过 200ms）网络状态更新被丢弃，叹号偶发不更新且无从查起 | 事件回调里"拿锁失败就放弃"等于静默丢状态；已加 DROPPED 警告日志。**遗留**：未做补送，彻底解决要缓存待更新的状态、由界面一侧重试 | app_ui.c on_net_state |
| 35 | 11-26 | 开机 WiFi 先于界面连上（got ip 4.3s / UI ready 5.4s），网络状态事件无人订阅即丢失 → 时钟卡叹号常驻，滑走滑回也不消 | 事件驱动的界面状态必须"先订阅、再主动查一次初值" | 进度 §8 11-26;app_ui.c app_ui_init |
| 36 | 11-26 | 在界面初始化里又去拿界面的锁：自己等自己 200ms 超时后悄悄跳过，日志打了"已连接"，初值却没写进去 | 界面初始化全程由 main 拿着锁调用，里面不能再拿同一把锁；日志只能证明"查到了"，是否"写进了"要看两行日志的时间差或看屏幕 | app_ui.c app_ui_init;main.c |
| 37 | 11-26 | 时钟卡被滑走销毁后静态控件句柄未清零，home_cards_set_net 仍写已释放对象 → 滑动卡片有概率死机 | 持有控件句柄的卡片必须有 destroy 收尾：删除前清零句柄（仅当句柄确属被删卡片层）；跨模块推送状态的钩子要按"目标可能已不存在"设防 | 进度 §8 11-26;ui_home_cards.c card_clock_destroy |
| 51 | 12-02 | 闹钟页增删后,主页时钟卡"🔔 下一条闹钟"最长滞后 59s 才更新（用户报;既有 bug,与同日搬栈无关） | 时钟卡/主页 v1 为省重绘按"分钟跳变才重算闹钟行",而 app_alarm 增删改不发任何通知——**"只在时间跳变时刷新"的省重绘门控必须配一条变更通知路径**。修法=事件表补 `LL_EV_ALARM_CHANGED` + `on_alarm_changed` 回调只置脏标志、各 1s timer 里重算（回调不持锁不碰 LVGL:规避 sys_evt 栈余量 660B 与锁不可重入 #36）;create 时 `c_last_min=0xFF` 必重算一次,天然满足 #35"主动查初值"。备选 seq 轮询被否:事件让 app_alarm 契约完整,将来语音/提醒改闹钟任何订阅者受益 | app_ui.c on_alarm_changed;ui_home_cards.c card_clock_refresh;进度 §8 12-02 |
| 59 | 12-03 | 闹钟响铃横幅挂在主页 screen 内、显隐靠主页 1s timer 轮询——用户滑到别的页时闹钟响了既看不到也停不了（主页 timer on_hide 暂停,连检查都停）;用户验收设置页时发现 | **全局提示（横幅/Toast）必须挂 top layer + 常驻 timer 或事件驱动,不能寄生在某个页面的对象树/timer 里**——页面级 timer 随 on_hide 暂停,是"页面私有状态"的机制,不是全局状态的载体。修法:横幅 `lv_layer_top()` 单例,ALARM_FIRED 事件持锁即弹,不随页面暂停的 1s 轮询收起 | app_ui.c banner_create_top/on_alarm_fired;需求 §1 V1.0 条款 |
| 61 | 12-03 | 显示面板与夜间模式落地（U12a,2026-12-03 用户验收 ✓）:配置 `ll_display_cfg_t`（normal/night pct 10~100、night_en、起止整点）存 NVS `ll`/`display` blob;状态机在 app_power 1s tick:时段内+夜间开+无操作 30s+非预览 → 进入;触摸/关开关/时段外 → 立即退出;进入退出广播 `LL_EV_NIGHT_MODE(bool)` 供 U12 主题切换订阅。**顺带修 bug**:松手 `app_power_set_brightness` 原来直接清预览标志、只在"档位==当前模式"时重新应用 → 白天拖夜间亮度松手后屏幕**一直停在预览值不恢复**（2s 恢复逻辑因标志已清永不触发,用户报"调夜间时当前亮度也变"）。定稿规则:两根滑条拖动都实时预览,松手后预览再保持 2s,由 tick 统一按当前模式恢复 | **清除"临时态"标志必须与"恢复动作"配对出现**——标志一清、恢复条件就没了,等于把临时态固化;恢复逻辑只写一处（tick）,入口只负责置标志+续时。 | app_power.c night_tick/app_power_set_brightness;架构 §11d |
| 73 | 12-07 | **夜间主题=覆盖层（U12,用户验收 ✓）**。用户定义:夜间模式是覆盖所有页面的主题——进入后整屏夜间页盖住当前页面、亮度同步切夜间档,**触摸一下拿开、底下页面原样恢复**;日间主题=现有页面不动。我最初理解成"每页各换一套深色配色"并抛调色板重构选项表,被用户叫停。实现:`app_ui.c` `night_layer_*` 挂 top layer,订阅 `LL_EV_NIGHT_MODE` 持锁显隐;**拿不到锁丢弃 + 常驻 1s `night_poll` 读 `app_power_is_night()` 自愈**——开机那次事件若撞上 WiFi 连接期必 `DROPPED`,实测 260ms 后自愈到位（#34"事件丢状态"的界面侧解法:状态以 1s 快照轮询为准、事件只加速）;夜间页可点击（当时无回调,2026-12-14 起挂 PRESSED→`lv_indev_wait_release` 与 PRESS_LOST→补记活动时间,作预防性加固）吃掉退出那一下触摸 + 拖动归属标（#64 两条纪律原样适用）;z 序=创建序:夜间页最先建,小夜灯白层/响铃横幅在其上;隐藏时 1s timer 挂起、显示时复位秒门控必刷;底层页面 timer 不停,拿开即最新数据 | **按用户描述的机制做最简实现,不要把一句话需求升级成框架/选项表**;"盖住所有页面、触摸就拿开"=top layer 覆盖层,不是主题系统。开机行为("听你的"项)来回一次,教训见 #78 | app_ui.c night_layer_*;进度 §6.9 十六;交互规范 7.5 |
| 102 | 12-22 | JS 引擎探针里让 JS 任务（最低优先级）每次改控件都去拿 LVGL 锁:界面一忙,每次锁交接都让显示任务画满一帧（40ms）——建 10 个 label 要 329ms、每秒改一轮 5.6~56.8ms、连续改到第 19 轮 JS 拿不到锁（200ms 超时）;界面本身没受影响,难受的只有它自己 | **别的任务要改界面,走"入队 → 显示任务里按帧统一应用",别让它自己去抢 LVGL 锁**:低优先级任务拿锁 = 和显示任务来回交接,每交接一次付一帧,还可能被饿到超时。改成环形队列 + 按帧应用的 LVGL 定时器（探针里 30ms,正式实现 `app_js_ui.c` 是 33ms）后,同样一轮从 5.6~56.8ms 降到 1.6~2.8ms,连续 100 轮不丢不堵 | `tools/experiments/app_js_spike.c` `uiq_push`/`uiq_flush_cb`（正式实现见 `components/app_js/app_js_ui.c`）;进度 §6.9 十九 |
| 103 | 12-22 | 写 `app_js` 正式运行时时连踩四个 IDF / QuickJS-NG 的 API 名:①`esp_timer_start` 在 IDF 5.5 叫 `esp_timer_start_once`;②`EMBED_TXTFILES "scripts/main.js"` 生成的符号只带文件名 `_binary_main_js_start`,不带目录,且数据末尾补的 NUL 算在长度里;③QuickJS-NG 的 `JS_IsError(v)` 只收一个参数（没有 ctx）;④`ESP_ERR_NVS_NOT_FOUND` 要 `#include "nvs.h"`——`nvs_get_blob` 原样返回它,不是 `ESP_ERR_NOT_FOUND` | 别的引擎 / 别的 IDF 版本的写法不能照抄:内嵌文件先用 `nm` 看生成目标文件里的符号名;判"键不存在"同时认两个错误码 | `components/app_js/app_js.c`、`app_js_store.c`;进度 §8 12-22 |
| 104 | 12-22 | 脚本在定时器回调里调 `sys.clearInterval(自己)`:C 侧当场 `JS_FreeValue` 了这个回调函数,而它还在 C 栈上执行——返回时踩空,`JS_Call` 里 LoadProhibited,板子进重启循环（自检第 6 次触发时必现） | **"正在执行的回调"不能当场释放**:句柄记一个执行层数,执行期间收到释放请求只打标记,等调用返回再放。凡是"C 持有 JS 回调 + 脚本可以自己取消"的模型都有这个坑（#102 同源:都是没把"谁还在用"想清楚） | `components/app_js/app_js.c` `app_js_cb_call` / `app_js_cb_release`;进度 §6.9 十九 |
| 105 | 12-22 | `net.fetch` 的槽位上限定成 4 个、不分 HTTP / HTTPS——有网实测才量出来:一个 HTTPS 取网页在正文读完那一刻占约 47KB 内部 RAM（任务栈与 HTTP 客户端约 15KB + mbedTLS 约 32KB）,连上网后空闲共约 155KB:两个同时剩 60~65KB（能跑,flush 仍 40ms）,四个全开要约 190KB,根本不够;而且 TLS 的内存是任务起来之后才申请的,调 `fetch` 的那一刻查空闲量拦不住（那时只扣了栈）。第一轮自检没撞上只是因为没开热点 | **给"每个实例吃一大块内存"的操作设并发上限,先实测单个占用、再按空闲量算个数,别按功能拍脑袋**;上限要按"个数"限,不能按"调用那一刻的空闲量"限——内存是异步申请的。定稿:总槽位 4、其中 HTTPS 同时最多 2 个,第 3 个 HTTPS 直接抛异常让脚本错开再来;纯 HTTP 不建 TLS,每个约 15KB。**2026-12-23 更新**:mbedTLS 与取网页任务栈先后改道 PSRAM 后,一个 HTTPS 只占约 5KB、纯 HTTP 约 3KB,HTTPS 上限放到 4 个、按 `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC` 自动切（#114、#117） | `components/app_js/app_js_net.c` `NET_FETCH_HTTPS_MAX`;`设计/JS运行时与脚本接口.md` §8;进度 §6.9 十九 |
| 106 | 12-22 | 运行时开机找 `/store/js/main.js`,但全工程没有任何代码建过 `/store/js`——`app_storage_file_write` 是 `fopen("w+b")`,不会自动建父目录,`app_storage` 也没有建目录的接口:就算有往板上传脚本的工具,写进去也只会得到 `ESP_ERR_NOT_FOUND`。接口文档写"文件存在就跑它",实际谁也放不进去,这条路径从落地起就没通过（第一版自检只验了"文件不在时退回内嵌"）。另:写文件是**整块载荷先拷进内部 RAM**再交 storage_task——自测时 33KB 的脚本撞上两个 HTTPS 在途,得到 `ESP_ERR_NO_MEM`（当时空闲约 65KB,推断是被 TLS 会话切散后凑不出 33KB 连续块,没单独量）;挪到没取网页时一次写入成功 | **"从文件加载"这类契约要连同"文件怎么才会存在"一起验**:只测"文件在的时候能读"不算通,得真的把文件放进去过一次。写新目录下的文件前先 `app_storage_dir_create()`（2026-12-22 新增,已是目录视为成功）;大文件写要避开取网页的时段,或失败后重试 | `components/app_storage/app_storage.c` `app_storage_dir_create`;`components/app_js/app_js.c` `load_script`;进度 §6.9 十九 |
| 79 | 12-07 | **夜间页电量显示:三版试做后停用（未采用）**。用户"夜里会忘充电"要加电量:①左下角 16px 灰字 `🔋 87%` → 夜间亮度 10% 下"看不到,太小了";②用户提的想法"两侧各 8 根柱子竖直排列"——我先复述理解（中心对称点亮、越低越亮）并列出 5 个待定细节让他逐条定,再做;从日志发现插电 CV 期电压 4179↔4188mV 在"满电"线 4180 上每秒抖（读数 4179 判 90%、4182~4188 判 100%,电量每秒翻）,加了迟滞防柱子闪;③用户改口径（与时钟同色不变色、从下往上点亮、线性刻度、只剩 1 根=还有 10%）→ 做完看真机"感觉不协调"→ **停用,夜间页仍只显示时间**。停用方式:控件/快照/刷新函数/建柱循环包进 `app_ui.c` 的 `#if NT_BATT_BARS`（关时留一个空的 `night_batt_refresh()`,两处调用点不动）,置 1 即恢复,已实测开关=1 零告警 | ①**夜间页（10% 亮度）上的辅助信息,"小字+灰字"等于没放**——要么够大够亮,要么不放,别凭白天页面的经验估可见度;②**用户的设计想法先复述理解、把待定细节列出来让他逐条定,再做**（"你先说下你的理解"是用户明确要的流程;这次三版都是看了实物才改主意,不是理解错,没返工）;③**电量百分比的档位边界会随电压抖动每秒翻**（满电线、各 10% 档线）,任何按百分比分档的显示都要防抖（亮根数连续 3 秒不变才切换）;线性刻度下别用"降档要多掉一档"的迟滞,会让显示滞后一档;④**停用整段代码用 `#if` 编译开关,不用块注释**——嵌套 `/* */` 会提前闭合,恢复还得逐行去注释;开关关时给空实现,调用点保持不变 | app_ui.c NT_BATT_BARS/night_batt_refresh;进度 §6.9 十六"当晚追加";交互规范 7.5 留档 |
| 81 | 12-08 | **电源键短按进入夜间模式（U12b,用户验收 ✓,一次通过）**。 | 设计记录（非故障）:①同一状态有多种进入来源且退出规则不同——手动进的只有触摸能退,自动进的开关关/时段外都退——用"来源标志"（`s_night_manual`）区分,不复制状态机;②~~"手动退了就是退了,本次时段内不再自动进"用静音标志（`s_night_auto_mute`）实现,静音标志必须有明确解除条件~~ **2026-12-14 修订（用户实测取消）**:16:00-08:00 长时段内按过一次电源键再摸屏退出,整晚 16 小时不会自动进,用户反馈“夜间模式好像只有第一次设置才会进入”（时段设成全天时更是不出时段、要改开关/时段才清）→ 用户拍板删掉 `s_night_auto_mute`,改为退后若在时段内且开关开着照常 30s 再自动进。教训:**长时段/跨夜型状态机里加"本次时段静音"类隐式禁用标志要慎用**——用户记不住几小时前按过一次键,回头看就像功能坏了;③**短按必须在松开时判定、长按按住到点即触发、中间留死区（800ms~2s 不动作）**——否则"想关机但手早松了"变成误触发;长按已触发过关机（USB 关不掉）后本次按压不再当短按;④**按键轮询粒度要匹配最短事件**:原 key_task 100ms 轮询对 60~300ms 的短按不够,改 20ms + 连续 2 次一致消抖,实测 60ms 短按准确命中;⑤开机保护用"任务开头睡 3s"（用户方案）而不是"等按键松手"——按键任务在上电约 2s 处启动,加 3s≈5s 保护期,顺带盖住既有隐患（电池模式开机按久了被计成长按关机）;⑥用户提出新交互时要求"你先理解我们再聊"——复述理解 + 列待定细节逐条定,核对中被纠正一处、用户优化一处（开机 3s）,没有返工 | app_power.c key_task/night_tick/night_enter_manual;进度 §6.9 十七;需求 V1.6 §7/§9 |

### LVGL 9.5 集成（全表见 §2）

| # | 日期 | 坑 | 教训 |
|---|---|---|---|
| 10 | 11-10 | indev 自动旋转坐标 | read_cb 给物理坐标,手动映射=二次旋转 |
| 11 | 11-10 | 屏上 perf monitor 自刷新循环 | 关掉,用串口统计 |
| 12 | 11-10 | label transform_scale 饿死 IDLE 看门狗 | 放大文字用字体文件,勿用 transform |
| 13 | 11-20 | lv_event_t/lv_indev_t 结构体私有化 | 只用公开 API;拿不到的字段靠事件自记 |
| 14 | 11-20 | lv_refr_now 在 esp_event 任务调用→复位 | 仅 LVGL 任务上下文可调 |
| 15 | 11-20 | canvas RGB565 直写网页色→错色（深色变蓝） | 逐像素写必须位域转换 |
| 62 | 12-03 | 拖亮度滑条翻页（U12a.4 真机,两轮定位）:①LVGL 9 给**一切带父对象的对象默认置 `GESTURE_BUBBLE`**（lv_obj.c 构造函数 `if(parent)` 给 flags 置 `GESTURE_BUBBLE` 位）,`indev_gesture` 沿父链冒到 screen 才发 indev 级事件——**indev 级 GESTURE 的 event param 永远是 screen,不是手指按的对象**（诊断日志:active=slider 而 param=设置页 screen）;②无 `PRESS_LOCK` 的对象 LVGL **每次读点都重新查找手指下的对象**,手指抖出 10px 高的滑条 → 按下对象变面板容器（滑条收 PRESS_LOST 停止跟随,手势目标也无标） | 判"手势起于谁"用 `lv_indev_get_active_obj()`（=indev 处理中的当前对象）,不用 param;拖动归属控件（滑条/滚轮）必调 `ui_gesture_owner_mark()`=`USER_1` 标 + `PRESS_LOCK` 两件套（app_ui_nav.h 契约,nav 手势回调沿父链见标即 return）。§2 第 4 条"GESTURE 走 indev 级最干净"仍对,但目标判定要按本条（app_ui_nav.c gesture_cb;app_ui_nav.h UI_FLAG_GESTURE_OWNER） |
| 63 | 12-03 | 显示面板三连坑:①滚轮选项串用 121B 静态缓冲 sprintf 拼 "00时…23时",按 ASCII 算 5B/项,实际"时"UTF-8 **3 字节**共 143B → 溢出 22B 踩坏相邻 .bss 指针,点"显示"即死机;②`lv_roller_set_visible_row_count()` 按**调用当时**的字体算高度,先算后换 16px 中文字体 → 盒子 32px 装不下两行,下半截被裁;③默认主题给滚轮套 `card` 样式（阴影+行距 6+内边距 10）,3 行实高 78px 超出面板被裁,"阴影只剩上半截" | ①运行时拼接的字符串缓冲按 UTF-8 字节数算,固定选项直接写字串常量;②滚轮先设字体/行距/边距再算高度,或 `lv_obj_set_height` 直接给;③塞进小面板的控件显式压掉主题的阴影/行距/内边距,不依赖默认值（ui_panel_display.c make_roller） |
| 64 | 12-03 | 小夜灯改按键触发（U6）:BOOT 键=**GPIO0,板上唯一未用按键**,运行期普通输入（strapping 只在复位采样）,开机读高 ✓;整屏白层挂 top layer "吃掉触摸"=LVGL 按下对象查找的天然结果（sys→top→screen 层序,子对象倒序、先查孩子;对象带 CLICKABLE 且点在范围内才命中,命中即停,屏幕不再被查;HIDDEN 直接跳过）,白层只要**可点击+无回调**;横幅后建故在上、其"停止"按钮先被命中。**但 indev 级 GESTURE 不经对象查找**——白层上横滑仍会翻页（页面在白层底下悄悄翻,关灯后已换页）,复查发现,补打 `ui_gesture_owner_mark()` | **全屏遮挡层的两条纪律**:①对象级触摸靠"可点击+无回调"吃掉,但 indev 级事件（GESTURE/页点计时/活动通知）照发,要挡必须走手势契约;②建在需要保持可见的全局提示（响铃横幅）之前,z 序=创建序。app_ui.c nightlight_layer_create |
| 65 | 12-04 | **LVGL 对象内存迁 PSRAM（U8 配网第二天,用户点名详记）**。现象:扫描列表→点热点名进键盘页,一点就卡死、偶发重启。定位链:串口 5s 后 `task_wdt: IDLE0 did not reset`、CPU0 运行 LVGL → `addr2line` 解回溯停在 `lv_event_add`（misc/lv_event.c:178 `lv_array_push_back`;原误记 lv_mem.c,2026-12-08 更正）→ 反汇编 `42023ee0: j 42023ee0` 自跳 = `lv_malloc(12)` 返回 NULL 后 `LV_ASSERT_NULL` 的默认处理 **`LV_ASSERT_HANDLER=while(1)`**。根因:LVGL 对象吃的是 **LVGL 自己的内置 TLSF 池,不是系统堆**——池 `CONFIG_LV_MEM_SIZE_KILOBYTES=64`,可用 61,028B,静态 .bss 在内部 RAM。实测账:开机 7 页 UI 31,016B;扫描列表 12 行 18,004B（≈1.5KB/行:每行 4 对象 + 锁图标 2 个小矩形）;键盘页 31 键 ≈19.5KB（每键=可点击 label 约 600B,button+label 要翻倍）;31+18+19.5=68.5KB > 61KB。临时止血:开键盘前 `lv_obj_clean` 释放列表行（余量只剩 ~10KB,后面天气/蓝牙页必再撞）。**决策（用户拍板方案 A）**:lv_malloc 全走 PSRAM;否决方案 B（内置池加大到 128KB,仍占内部 RAM）——会挤掉后面蓝牙协议栈要的 ~50KB 内部 RAM。实现:`CONFIG_LV_USE_CUSTOM_MALLOC=y`（**sdkconfig 不入库,同步写 sdkconfig.defaults**）+ `components/bsp_lcd/lv_mem_psram.c` 外部实现 `lv_mem_init/deinit` + 5 个 `*_core`;`heap_caps_malloc_prefer(SPIRAM, INTERNAL)` PSRAM 用尽退内部;`heap_caps_realloc(p,size,MALLOC_CAP_8BIT)` 跟随原块所在堆;自带 s_used/s_max_used 记账（`lv_mem_monitor().max_used`=LVGL 自身峰值,其余字段=PSRAM 堆整体,与绘制缓冲/任务栈共用,不是 LVGL 独占）。**验收**:内部 RAM `heap[before-init]` 125,299→**189,111B（+63.8KB）**、WiFi 启动后 101,615→165,427B;LVGL 可用 30KB→8MB;flush perf avg 40/max 41ms 同级（全屏翻页压测十几趟）;完整配网流程/重启自动连零异常。**风险四条（说准不夸大）**:①对象元数据在 PSRAM 多 cache miss——实测无感,加重绘页面（动画/大图/天气）时继续盯 flush perf;②**ISR 禁碰 LVGL 堆**:flash 写/擦期间 PSRAM 不可访问,ISR 里碰了会 `Cache disabled but cached memory region accessed` 复位——已查本项目 lv_tick 走 esp_timer **任务**回调、flush ISR 只给信号量,无暴露面,入 §1a 硬约束;③慢性泄漏:8MB 下漏一点几天才现,靠分配器记账 + 三处日志（开机/建列表/建键盘）看趋势;④配置复现靠 sdkconfig.defaults | **新页面/列表/键盘先算池账再上板**（label 300~400B、button+label 翻倍、每对象约 15 次小分配各带 8B 块头）;**LVGL 内存不足的表现是卡死不是重启**（断言 while(1) + 任务看门狗只打印不复位）——"LVGL 任务饿死 IDLE0"先查 `lv_mem_monitor().free_size`;`LV_ASSERT_NULL` 的 while(1) **2026-12-07 已改 abort()**（用户定"改重启":`bsp_common/ll_lvgl_assert.h` 定义 `LV_ASSERT_HANDLER abort();`,顶层 CMake 对全部编译单元 `-include` 它抢在 lv_conf_internal.h 前面——LVGL 的 Kconfig 没给处理函数开口;头里按 `__ASSEMBLER__` 跳过,否则 .S 汇编炸）（bsp_lcd/lv_mem_psram.c;bsp_lcd/CMakeLists.txt;bsp_common/ll_lvgl_assert.h;进度 §6.9 十五） |
| 66 | 12-04 | LVGL 9.5 自定义分配器落地四坑:①只实现文档列的 5 个 `*_core` 函数 → 链接失败 `undefined reference to lv_mem_init`（它和 `lv_mem_deinit` 定义在 builtin 文件里,`lv_init` 引用,CUSTOM 模式要自己给空实现）;②`bsp_lcd` 组件排 lvgl 之前且 `bsp_lcd.c` 不引用新文件符号 → 静态库单遍扫描,`liblvgl` 解析 `lv_malloc_core` 时回不去扫 `libbsp_lcd.a`;③IDF 5.5 的 `heap_caps_realloc` 是 3 参 `(p,size,caps)`（2 参编译错）;④`lv_txt_get_width` 在 9.5 **不存在**——`lv_api_map_v8.h` 把它映射到不存在的 `lv_text_get_width`,编译报 implicit declaration | ①第三方库"外部实现 X"的 Kconfig,先 grep 实现方要求的**全部**符号（含 init/deinit）再写;②静态库反向依赖用 `target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_mem_init")` 强制拉入;③caps 给 `MALLOC_CAP_8BIT` = 普通 realloc 语义,原块在哪个堆就留哪个堆;④算文本宽度用 `lv_text_get_size()` 取 `.x`（bsp_lcd/CMakeLists.txt;ui_panel_network.c text_width） |
| 67 | 12-04 | 查字库有哪些图标字形时把 `unicode_list_N[]` 的值当码位,误判 `LV_SYMBOL_LEFT/RIGHT/BACKSPACE` 不存在,还错报"新建闹钟返回箭头渲染不出"（用户纠正:有）。实际 LVGL 9 字体 cmap 稀疏表存的是**相对 `range_start` 的偏移**（本项目 4 段:ASCII 32.. / 176.. / 36129..17 个 / 36148..,图标全在第 4 段） | 字形有无一律跑 `tools/fonts/symbol_check.py [16/24]`,不肉眼 grep;实际只缺 `LV_SYMBOL_BULLET/FILE`;**没有 lock 字形**（扫描列表锁图标用 2 个小矩形拼）、没有"→"（去向提示用 `LV_SYMBOL_RIGHT`）（tools/fonts/symbol_check.py） |
| 74 | 12-07 | 夜间页 160px 时间冒号每秒闪成空格——若用一个居中 label:冒号 adv 44.5px、空格 35.8px,文本宽度每秒变 9px → 整串时间左右抖 ±4.5px（64px 时代差值小看不出） | **大号数字的冒号闪烁必须拆定宽盒**:时/冒号/分三个 label,盒宽 ≥ 各自文本宽（186/48/186）,时右对齐、冒号居中、分左对齐,三盒关于屏幕中线对称;每秒只 `set_text` 冒号,时/分按分钟重绘。`lv_label` 固定宽度 + `LV_TEXT_ALIGN_RIGHT/CENTER/LEFT` 对单行文本有效（内容宽 < 盒宽时按对齐方式排,与键盘按键同一用法）（app_ui.c night_time_label;§2 第 28 条） |
| 75 | 12-07 | 夜间页冒号在数字里显得"低"（用户目视）:Noto 的冒号是正文排法,下点贴基线——160px 下冒号墨迹 −2~85、数字墨迹 −2~120（相对基线）,墨迹中心差 18px;另外几何居中（y=25）用户连说两次"再上移一点" | 大数字时钟里冒号要**单独抬到与数字墨迹中心齐平**（冒号 label y−18）;抬完后 label 盒顶越出父对象（y=−7）不影响绘制——LVGL 按父区域裁剪,墨迹在父内即可。**几何居中 ≠ 视觉居中**,位置类参数留给真机目视定稿（app_ui.c NT_COLON_RISE/NT_TIME_Y;§2 第 29 条） |

### 字体

| # | 日期 | 坑 | 教训 | 详情 |
|---|---|---|---|---|
| 16 | 11-19 | 64px 数字字体缺空格 → 冒号闪烁缺字方框 | 字符集按功能审查（闪烁=' '+' :'） | tools/fonts/README |
| 17 | 11-19 | --symbols 传半角 ASCII 丢字符 | 半角一律 --range 0x20-0x7E | tools/fonts/README |
| 18 | 11-19 | LV_SYMBOL 不在中文字库 | FontAwesome（lvgl 包自带 woff）按码位合并 | tools/fonts/README |
| 19 | 11-19 | 生成文件 include 路径编译错 | CMake 加 LV_LVGL_H_INCLUDE_SIMPLE | tools/fonts/README |
| 76 | 12-07 | 夜间页时间字号取舍:192px（行高 146,占屏高 84%）时 `HH:MM` 宽 480、两侧各剩 80px,侧边文字贴着数字,用户"太大不协调";改 160px（行高 122,占屏高 70%,整串宽 400）。字库工具链:本机 Node 不在 PATH,用便携版装在 `tools/fonts/.tools/`（node v22 + lv_font_conv 1.5.3 + NotoSansSC,经代理 npm/GitHub 下载;**目录已 gitignore 不入库**,换机重建约 5 分钟） | 字号先算"整串宽 + 两侧余量"再生成字库,别只看高度;新字号的数字字体同样要含空格（#16）;生成命令见 gen_fonts.sh 末尾注释;用不到的 .c 字库文件就删（192 版已删,用户点头）,别留在 fonts/ 里 | tools/fonts/README「工具链」;gen_fonts.sh |

### 音频 / 功放（2026-12-10 S3 第一版）

| # | 日期 | 坑 | 一句话教训 | 详情 |
|---|---|---|---|---|
| 82 | 12-10 | 功放/codec 上下电顺序反了 → 每次出声开头"啪"一声。首版按"codec 先上电、稳定后再开功放"做（以为是防上电冲击的正序）,真机必响:NS4150B 一开,内部偏置要从 0 跳到电源的一半,而 ES8311 输出已偏在 1.65V,落差经功放放大;是直流瞬态,不经过音量档,滑条调到多小都一样响 | 顺序固定:**先开功放 → 等一截 → codec 上电 → 等一截 → 发声**,结束反过来（codec 掉电 → 等一截 → 功放关）;真机两段对比干净。拿不准的听感别靠推理定——做一版对比固件让用户听,一轮出结论 | 架构 §6/§13⑰;进度 §6.9 十八 |
| 83 | 12-10 | 厂商 08 例程的 codec_board 搬不过来:近 3000 行多板型解析,且 `codec_init.c` 无条件 `#include "driver/i2c.h"`——IDF 5.5.4 已删该头文件（只剩 i2c_master.h/i2c_slave.h/i2c_types.h） | 只照它的 init 流程写本板专用 ~120 行;库用例程锁定的 `espressif/esp_codec_dev ==1.3.6`;`sdkconfig.defaults` 只开 `CONFIG_CODEC_ES8311_SUPPORT`（库 Kconfig 共 12 个 codec 开关、默认开 10 种） | `bsp_codec.h` 头注释 |
| 84 | 12-10 | 功放使能脚不是 GPIO:NS4150B 的 CTRL = TCA9554 PP7（网络名 NS_MODE）。`bsp_exio_set_ns_mode()` 一直存在但 12-10 前从未被调用,`bsp_exio_init` 的方向掩码里一直含 NS_MODE（输出）,只是没设电平——TCA9554 驱动建句柄时把输出寄存器写成 0xFF → NS_MODE 一直是高,功放从开机一直开到 `bsp_codec_init` 结束。**2026-12-11 修**:`bsp_exio_init` 设输出即拉低 + `bsp_codec_init` 进来先关（出错早退分支也不留开着的功放） | esp_codec_dev 的 `pa_pin` 管不到扩展器上的使能（置 -1）,由 bsp_codec 经 bsp_exio 开关;开机先显式关、出声前才开 | `bsp_codec.c` |
| 85 | 12-10 | esp_codec_dev 的 `open` 每次都先 `i2s_channel_disable` 再重配;通道若是关着的,IDF 驱动每次打一条 `E i2s_common: the channel has not been enabled yet`（功能无碍,但每次出声一条,污染日志、收工复核会误报） | open 前先 `bsp_codec_i2s_wake()` 把通道使能一下（送静音）,库的 disable 就成功 | `bsp_codec_i2s_wake()` |
| 86 | 12-10 | 单声道数据格式想当然会算错:库把 `channel=1` 自动改成"双声道时隙 + 只填左声道槽",应用给的仍是**单声道** 16bit（一帧 2B）;IDF 的 DMA 缓冲大小按 `帧数 × 活动声道` 算——单声道每段 480B,不是双声道的 960B | 动手前先读库的 `audio_codec_data_i2s.c::_i2s_data_set_fmt` 与 IDF 的 `i2s_get_buf_size`/`i2s_channel_write`,再算内存与缓冲时长（现为 8×240 帧 = 120ms / 3.8KB 内部 RAM;2026-12-11 起 init 即按单声道时隙分配、常驻,此前按双声道 init,首次出声前是 7.5KB,库首次 reconfig 才缩成 3.8KB） | 架构 §6 |
| 87 | 12-10 | 试听与自检的两处设计失误:①拖动时每 200ms 发"一轮"提示音,后一轮会把前一轮截断、首尾相接变成长音;②自检钩子在播放任务里"先发一声 → 睡 3 秒 → 再发一声",结果两声挤在一起 | ①试听单独做成"一声嘀 + 100ms 间隔",并定优先级 闹钟循环 > 倒计时一轮 > 试听（试听不打断提示音）;②自检别在播放任务里睡眠,让请求走正常队列 | `app_audio.c` |
| 88 | 12-11 | 声音页拖滑条试听:拖动全程试听都是**松手前的旧音量**——试听请求不带音量,播放任务读的配置只在松手时才改 | 新增 `app_audio_set_vol_live`（只改内存不落盘）:拖动每一步先调它,松手才 `app_audio_set_vol` 落盘;试听用所拖那一档的音量;"已落盘值"由面板自己记（`s_saved_vol`）,只点没拖不写 flash | `ui_panel_sound.c`（原 `ui_page_sound.c`,12-14 迁入设置）/ `app_audio.c` |
| 89 | 12-11 | 开机到 `bsp_codec_init` 结束之间功放一直是开的:TCA9554 驱动建句柄时把输出寄存器写 0xFF,`bsp_exio_init` 只把 NS_MODE 设成输出、没设电平 → 方向一改成输出就是高 | 设输出即拉低,`bsp_codec_init` 进来先关功放（出错早退也不留开着的功放）;#84 当时的推断到此更正 | `bsp_exio.c` / `bsp_codec.c` |
| 90 | 12-11 | I2S DMA 缓冲按"活动声道数"分配:通道按双声道 init 时 8×240 帧占 7.5KB,esp_codec_dev 首次 open 把时隙改成单声道才释放重分配成 3.8KB | init 就按库的最终配置建（单声道 + 左声道槽）,开机起 3.8KB、常驻不释放 | `bsp_codec.c` |
| 91 | 12-11 | 小夜灯的"夜间冻结"只做在了 1s tick 里（`night_tick`）,漏了触摸路径（`app_power_notify_activity`）→ 灯亮时摸屏会退夜间,关灯回到正常亮度而不是夜间档 | 补一行判断（`if (s_nightlight) return;`）。规律:**"冻结/屏蔽"类规则要把所有入口数一遍（tick、触摸、按键、事件回调）** | `app_power.c` |
| 92 | 12-11 | 交互规范和代码注释都写了"滑条命中区外扩 8px",代码里没显式设过——吃的是 LVGL 滑条默认外扩 `LV_DPX(8)`（本工程 `CONFIG_LV_DPI_DEF=130` → 7px） | 显式 `lv_obj_set_ext_click_area(sl, 8)`（7→8px）。规律:**收工自查也要核"注释/规范写了具体数字、代码靠的是默认值"这类对不上** | `ui_panel_display.c`;交互规范 显示面板 |
| 93 | 12-11 | 带自测钩子的固件（`build/` 增量构建）读到 183,487,去掉钩子后的最终代码另起目录全量干净构建读到 187,751（差 4.1KB;堆起始地址差 1.8KB）,原因没查实;提交后同一 `build/` 增量重建,各段与干净构建逐字节一致,只差版本描述串 | **记入文档的内存数字以全量干净构建为准**（另起短路径目录 `idf.py -B E:\_llclean build`,用完删除;别建在 `build/` 里面——Windows 路径过长会让 bootloader 的 .d 文件写不出来而编译失败） | 进度 §8 12-11 |
| 94 | 12-11 | 电压采集的"5s 分频"从未生效——`app_power_tick()` 里首测标志 `first` 从未清零,`!first` 恒假,从上线起实际每秒采集、每秒一行日志、每秒一个 `LL_EV_BATTERY_STATE`;板上插拔检测、阈值、抖动观察都是在这个节奏下做的 | 按实际行为定稿 1s,删分频死代码与两个死宏（`POWER_POLL_PERIOD_MS`/`POWER_BOOT_DELAY_MS`）,启动日志改 `power service ready (slow_tick 1s + key task, boot key ok)`。规律:**"首测即测"这类标志位必须有明确的清零点;行为以实测日志为准,不以注释为准** | `app_power.c`;进度 §8 12-11 |

### 工具链 / 流程

| # | 日期 | 坑 | 教训 | 详情 |
|---|---|---|---|---|
| 20 | 11-19 | Git Bash 直接跑 idf.py 被 MSYSTEM 拒 | PowerShell 包装一条龙（现成命令） | 进度 §2 |
| 21 | 11-19 | 烧录偶发 COM 口打开失败（旧板 COM4,2026-11-25 起的板子为 COM9） | 直接重试即过,勿排查 | 进度 §2 |
| 98 | 12-22 | 核对环境时 `GetPortNames()` 只列出 COM5（`VID_303A&PID_1001`,另一台 Espressif 设备）,当时 COM9 没出现——误当成"板子换了口号"并改写了进度 §2;用户指正 COM5 是别的设备,本板一直是 COM9 | 机器上不止一台 Espressif 设备,**认板子以 COM9 为准**;串口列表与记录对不上时先问用户,别据此改 §2 | 进度 §2 |
| 99 | 12-22 | 后台跑 `idf.py build`（输出重定向到日志文件）,构建失败时任务通知仍报"exit code 0"——12-22 探针第一次编译 11 个 error,通知却显示成功 | **后台构建的 exit code 不可信,成功与否只认日志**:grep `FAILED` / `error:` / `Project build complete`,别只看通知 | 进度 §6.2 JS 引擎验证 |
| 100 | 12-22 | 组件管理器拉下来的 `makgordon__esp-mquickjs` 带嵌套 `.git` 目录（整包是 git 克隆,别的组件是 zip 解包没有）,直接 `git add` 会被当成内嵌仓库 / gitlink,源码进不了库（该组件当天验证完已移除,规矩留着） | 新增 managed 组件后先看有没有 `.git`,有就删掉再提交;组件管理器认 `.component_hash`,不认 `.git` | managed_components/;进度 §2 依赖管理策略 |
| 101 | 12-22 | JS 引擎探针任务用优先级 3（高于 slow_tick / 按键的 2）跑死循环基准:MicroQuickJS 版把 `slow_tick` 饿了约 3s → 里面 `bsp_rtc_get_time` 读 I2C 超时 → `ESP_ERROR_CHECK` abort,板子进重启循环;同优先级的 QuickJS-NG 版没崩,但界面单帧从 40ms 涨到 771~934ms。降到优先级 1 后两版都稳,flush perf 仍是 avg 40 / max 42ms | **解释型 / 脚本型任务只能用别人让出来的 CPU 时间:优先级必须低于全部业务任务,并在引擎的中断回调里定期让出（喂看门狗）**。饿死别人时最先倒下的往往是别的任务里带超时的总线操作（这里是 I2C）,现象看着像驱动坏了。"每 100ms 让出 1ms"不够——关键不是让多久,而是别人随时能抢回来 | `tools/experiments/app_js_spike.c`（原在 components/app_js/）`app_js_spike_start()`;进度 §6.9 十九 |
| 107 | 12-22 | ①想"只复位不重烧"抓开机日志,照旧版写 `esptool.py … chip-id`——IDF 5.5 带的 esptool v5 没有 `chip-id`,报 invalid choice,板子没复位,抓到的是一段平常运行日志（看到 `App version` 行和运行秒数才发现）;改 `esptool.py --chip esp32s3 -p COM9 --before default_reset --after hard_reset run` 即过;②在 Git Bash 里拼 PowerShell 命令用了 `ForEach-Object { $_.Line }`:双引号里的 `$_` 被 bash 先展开成上一条命令的最后一个参数,PowerShell 收到的是 `extglob.Line` | **esptool v5 的命令名变了:复位板子用 `run`**（进 bootloader 再硬复位,不擦不写;抓日志占着串口时要先停）。bash 里拼 PowerShell 命令**别写 `$_` / `$变量`**（会被 bash 先吃掉）——筛日志不要写在命令里,落盘后用 Grep 查;抓日志用现成的 `tools/serial_capture.ps1` | 进度 §2 |
| 108 | 12-22 | `net.fetch` 的临时取网页任务给了优先级 4（比界面任务的 2、网络 / 音频的 3 都高）。它绝大部分时间阻塞在网上,但 TLS 握手时的加解密是 CPU 活,会排在界面任务前面:握手那几帧 flush 的最大值从平时的 41~42ms 涨到 45~48ms。写的时候只想着"短命任务、赶紧做完",没按 #101 的道理想 | **给脚本发起的重活建任务,优先级同样要压到最低——短命也不例外**;判断标准不是"活多不多",而是"它跑起来时会不会挡别人"。阻塞型 I/O 任务给低优先级不损失吞吐。**但要如实说**:降到 1 后复测,握手那几帧的最大值是 44~45ms,只略好——这点抖动主要不是优先级造成的（原因没查实）,降是按原则做,别指望它治卡顿 | `components/app_js/app_js_net.c` `NET_FETCH_TASK_PRIO`;进度 §6.9 十九 |
| 109 | 12-22 | 取网页的临时任务做完后把结果投回 js 任务时没看 `app_js_post` 的返回值。作业队列（32 条）满时这一条被丢,而槽位、回调、正文缓冲都是在 js 任务那边收回来的——丢了就永远收不回:漏一次少一个槽,漏两次 HTTPS 就再也发不出去（脚本只看到"too many https fetches in flight"）。定时器 / 事件被丢只是漏一次,没事;结果回传被丢是资源泄漏。当时没测出来,是因为队列从没满过 | **"队列满了就丢"只适用于可丢的消息;带资源的回传消息必须有退路**——要么重投,要么给接收方留一个"事后回收"的兜底。写完一条"投递"要问自己:这条丢了,谁负责收尸?定稿=最多等 1 秒重投,仍失败打错误日志 | `components/app_js/app_js_net.c` `fetch_worker`;进度 §6.9 十九 |
| 110 | 12-22 | 同一事件 `sys.on` 订两次:第二次返回成功,却只是把第一次的上下文顶掉——第一个回调从此收不到事件,句柄槽和订阅槽各漏一个。原因:所有 JS 订阅共用同一个分发函数去 `app_event_subscribe`,而 esp_event 的旧式注册按"处理函数"去重（IDF 5.5.4 `esp_event.c` `handler already registered, overwriting`）。自检脚本每个事件只订一次,没测出来;收工自查的代码审查翻出来的 | **多个订阅共用一个分发函数时,先查底层总线 / 回调表按什么去重**;拿不准就在自己的表里查重、明确拒绝,别让底层"静默覆盖"。定稿=每个事件只能订一次,第二次抛异常（契约 §4）;要支持多订阅者得改用按实例注册的接口 | `components/app_js/app_js.c` `sys_on` / `ev_handler`;设计/JS运行时与脚本接口.md §4 |
| 111 | 12-22 | 定时器到期作业只带"下标":一次性定时器在回调里 `clearTimeout` 自己再 `setTimeout`,新定时器复用同一下标,回调返回后"一次性到点即放"把**新**定时器杀了——脚本静默停摆;另一条路是排队中的旧到期作业把同一下标上的新定时器提前触发。#104 的延迟释放只管住了"回调自己",没管下标复用 | **队列里的消息只引用"槽位下标"时,槽位一复用就会张冠李戴**——要么带代次（下标 + 第几次占用）,要么用不会被复用的句柄。释放前认一下"还是不是我"（回调句柄相同才放）。定稿=作业带 {下标, 代次},代次不符即作废;释放前比对回调句柄 | `components/app_js/app_js.c` `timer_fire` / `timer_add` / `handle_job`;与 #104 同源 |
| 112 | 12-22 | Promise / async 里没接住的异常一声不响:`then` 的回调里抛错、async 函数的返回值没人 await,作业在引擎看来正常跑完（只是把衍生 Promise 置为 rejected）,宿主不装"未处理拒绝跟踪"就没人知道。契约写着"脚本抛的异常只记日志",对 async 写法不成立 | **承诺"异常都记日志"的宿主,要把 Promise 的未处理拒绝单独接出来**（`JS_SetHostPromiseRejectionTracker`）;别以为 Eval 和回调里的 `JS_GetException` 覆盖了全部。定稿=装跟踪器记 `unhandled promise rejection`;`JS_ExecutePendingJob` 返回 -1 也记 | `components/app_js/app_js.c` `promise_rejection_tracker` / `drain_promise_jobs`;设计/JS运行时与脚本接口.md §6 |
| 113 | 12-23 | JS 运行时给引擎的栈上限只有 10KB（任务栈 16KB）:写测试脚本时"函数里返回数组、数组里再放回调"套了六七层,**脚本一行没跑**就报 `script (embedded) failed to run` + `RangeError: Maximum call stack size exceeded`。原因:QuickJS 解析套着的表达式是 C 栈递归,`next_token` 每读一个 token 查一次栈——JS 栈上限同时是"表达式能套多深"的上限,每套一层约吃 1.5KB。12-22 的自检脚本恰好都是平铺写法,"16KB 栈最多用 6.4KB"只对平铺写法成立 | **给解释型引擎定栈上限,不能只量"跑起来用多少",还要量"源码能写多复杂"**——解析期的递归深度也算这份栈。量法:平铺脚本用 `eval` 二分试嵌套层数与递归层数。定稿=`js` 任务栈 96KB / JS 栈上限 64KB（PSRAM,不占内部 RAM）:括号 5 → 56 层、函数套函数 2 → 24 层、递归 22 → 165 层;加任务栈水位日志（默认脚本只用 6.1KB,故意压到极限 70.4KB） | `components/app_js/app_js.c` `JS_TASK_STACK` / `JS_ENGINE_STACK_BYTES` / `log_stack_hwm`;进度 §6.9 十九 12-23 追记 |
| 114 | 12-23 | mbedTLS 默认把内存全放内部 RAM（`CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC`）:一个 HTTPS 取网页连着时占约 47KB 内部 RAM,其中约 32KB 是 mbedTLS 的（收 16KB + 发 4KB 固定缓冲、对端证书、握手临时量）。改 `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y` 后全走 PSRAM、没有内部回退,同一个 HTTPS 只占约 17KB（剩的是取网页任务的 12KB 内部栈 + HTTP 客户端零碎）;两版固件同一天对比:1 个时内部空闲 108.7 → 138.9KB、2 个 64.3 → 121.3KB、4 个 87.4KB（同日下午取网页任务的栈也搬进 PSRAM 后:1 个 149.9KB、4 个 135.8KB,每个只占约 5KB,#117）,耗时看不出差别,取着 HTTPS 让 `storage_task` 写 150 次 NVS 没出问题（写 flash 的仍是 `storage_task`,脚本只是入队——"PSRAM 栈任务不自己调 flash 驱动"的纪律没破;测的是别的任务写 flash 时 TLS 的缓冲正在 PSRAM 上）。代价:TLS 密钥落在没加密的 PSRAM | **凡是"IDF 默认放内部 RAM 的大块缓冲"（mbedTLS 的收发缓冲这类）都值得问一句能不能进 PSRAM**——一行配置,每个连接省约 30KB 内部 RAM。验证要同一天同一网络下两版固件跑同一份脚本才看得出差别;"写 flash 时 PSRAM 不可访问"这条只验到"取 HTTPS 时写 NVS 没出问题",没证明绝对安全。并发上限要跟着这种配置走（`NET_FETCH_HTTPS_MAX`） | `sdkconfig.defaults`;`components/app_js/app_js_net.c`;进度 §6.9 十九 12-23 追记 |
| 115 | 12-23 | ①烧录后串口有一阵打不开:flash 报 `Could not open COM9`,紧接着抓日志报"COM9 不存在",过一会儿口子自己回来了;抓日志工具一失败就白等一整轮。②同一版本串（如 `93a370b-dirty`）下连着构建烧录好几次,开机日志的 `Compile time` 一直是第一次那个时间——版本描述对象只在版本串变化时重编 | ①抓日志 / 开串口的脚本要**带开口重试**（`serial_capture.ps1` 最多等 10 秒,计时从打开后起）;烧录失败重跑即可,别排查。②确认板上是不是刚烧的那版:`App version` 相同时 `Compile time` 不可信,看行为（脚本字节数、日志行）;提交后版本串变了才可靠 | 进度 §2;`tools/serial_capture.ps1` |
| 116 | 12-23 | 写 flash 时 CPU 一侧没有风险:两个核都被软件停住——发起写的任务先自查栈在内部 RAM,经 IPC 把另一个核叫进 IRAM 空转,确认两边都停好才关 cache（`components/spi_flash/cache_utils.c` `spi_flash_disable_interrupts_caches_and_other_cpu` / `spi_flash_op_block_func`）。**管不住的是 DMA 主机**:硬件加密引擎、屏幕 SPI、SD 这类外设不跑在 CPU 上,停核停不了它们;数据缓冲在 PSRAM 上时,写 flash 的那一刻它可能正搬到一半。以前碰不上,是因为放进 PSRAM 的都是 CPU 访问的东西,屏幕的 DMA 中转也在内部 RAM;mbedTLS 改道 PSRAM 后第一次出现"加密引擎直接对 PSRAM 缓冲做 DMA"（用户当天预判"以后会遇到这个坑",要求记档）。实测取 HTTPS 时写 150 次 NVS 没出问题,但从源码确认不了总线怎么仲裁,只算"没出过问题" | **"整机冻结"只冻 CPU,不冻 DMA。以后凡是让 DMA 外设直接从 PSRAM 收发数据（最近的候选:屏幕 SPI 直传优化;语音阶段的新外设）,都要单独验"它搬数据时别的任务写 flash"**;别拿 #38"PSRAM 栈任务不怕别人写 flash"那次实测当依据——那测的是 CPU 的栈,不是 DMA。目前可接受的现状:只在取 HTTPS 的那几秒里有这层风险,最坏是那一次取失败或重启 | 进度 §6.8"CPU 之外:DMA 不受这套机制管";架构 §13 ⑱;#114 |
| 117 | 12-23 | 把 `net.fetch` 的临时任务栈（12KB）搬进 PSRAM 时,删除怎么做卡了三下:①`xTaskCreateStatic` 配 PSRAM 栈的任务**不能自删**——静态分配的栈 idle 任务不回收,自删就漏 12KB 栈 + TCB（`bsp_task` 辅助件因此没有回收接口,只适合常驻任务）;②IDF 现成的自删版本 `vTaskDeleteWithCaps(NULL)` 每次要另起一个临时任务来收尸,创建失败还 `abort()`;③链进删除路径后开机内部空闲少了 768B——`vTaskSuspend` / `eTaskGetState` / `xTaskGetStaticBuffers` 被链进固件,本工程没开 `CONFIG_FREERTOS_PLACE_FUNCTIONS_INTO_FLASH`,FreeRTOS 的函数在 IRAM,而 S3 上 IRAM 代码与数据堆共用内部 SRAM:代码段涨 664B、堆少 768B | **短命任务用 PSRAM 栈:让"消费它结果的任务"来删**——`xTaskCreateWithCaps()` 建（TCB 仍在内部 RAM）,任务收尾后 `vTaskSuspend(NULL)`,消费方 `vTaskDeleteWithCaps(handle)` 当场删并回收栈和 TCB;别自删,也别用 IDF 的自删封装。验证"没漏"看回收后的 PSRAM 空闲连取多次回不回原位（日志 `psram free`）。**链进一个新内核函数前想想它在不在 IRAM**:在的话内部堆就少一截。定稿实测:一个 HTTPS 的内部占用约 17KB → 约 5KB,连取 21 次 PSRAM 回原位,取网页栈最多用 3.4KB | `components/app_js/app_js_net.c` `fetch_worker` / `app_js_net_fetch_done`;`components/bsp_common/bsp_task.h`;进度 §6.8、§6.9 十九 12-23 追记 |
| 22 | 11-20 | 文档"变更记录"与"状态区"两类更新不同步（积压 5 天） | 收官三步：追加记录+状态区回扫+关键词 grep | 进度 §7 |
| 23 | 11-20 | "已记录"未落文件 | 说了≠记了,先写文件再声明 | 进度 §7 |
| 32 | 11-25 | git push/fetch 直连 github.com 443 超时 | git 不读 Windows 系统代理;push 加 `-c http.proxy=http://127.0.0.1:7897`（系统代理端口,仅本次命令生效） | 进度 §2 |
| 44 | 12-01 | 临时自测 include `esp_timer.h`,但 `app_storage` 组件未声明 `esp_timer` 依赖 → build 报 No such file | 组件内新增头文件依赖必须同步 `REQUIRES`/`PRIV_REQUIRES`;本阶段为保持只改两个文件,改用静态 FreeRTOS 清理任务绕开该依赖 | 进度 §6.9 五 |
| 45 | 12-01 | 带 `-c http.proxy=http://127.0.0.1:7897` push 仍失败:`schannel: failed to receive handshake, SSL/TLS connection failed`;但 `curl -x http://127.0.0.1:7897 https://github.com` 返回 200、直连超时 → 代理本身通,是 git 默认 Windows SSL 后端 schannel 与代理 TLS 隧道握手不兼容 | push 加 `-c http.sslBackend=openssl`（与 #32 的代理参数叠加）:`git -c http.sslBackend=openssl -c http.proxy=http://127.0.0.1:7897 push origin master`;不要盲目重试 schannel,先 curl 验证代理再换后端 | 进度 §2 |
| 46 | 12-02 | `ALARM_TEST_MIN_AFTER` 编译期测试闹钟:宏置 1 后没有任何 TEST 日志、也不触发,只有 `alarm engine ready` 时间戳多了 1.5s | 当前 main.c 启动顺序下 `app_alarm_init()` 早于 `slow_tick_task` 创建,而 `app_clock` 首次缓存由 slow_tick 填充,init 里 `vTaskDelay` 等多久都拿到 NULL → 测试闹钟根本没添加。该机制 S2.4 归零后未再用,失效一直未暴露;当时结论是要复用须改到 slow_tick 首次 tick 后添加、勿在 init 里延长等待。**2026-12-11 更正**:2026-12-07 起 `app_clock_init` 末尾先读一次 RTC 填缓存,且 main.c 里它先于 `app_alarm_init` 调用 → init 里现在能拿到时间（RTC 初始化或首次读取失败时才会是 NULL）,"拿不到时间"的限制已不存在。验证存储改道改用"init 内对空表跑一轮 add/update + 异步写,复位后看 before/enabled"的自测更可靠(进度 §6.9 六) | 进度 §6.9 六 |
| 47 | 12-02 | 想给 NVS 加"写合并层"省 flash 寿命/省连点等待 | 复议后不必做:数据分三类后落盘频率=人工级（单 key 日写几十次;24KB 分区约 250 次写擦一轮、10 万次扇区寿命,余量千万次级）;全工程单 key（当时;2026-12-14 起 `ll` 下已有 5 个键,仍全是人工级写,结论不变;2026-12-22 起 JS 脚本可经 `store.set` 往 `js` 命名空间异步写,键与写频都由脚本决定——下面"JS 高频 save"这个触发条件从此有了实体入口）,批量合并收益≈0;同步写实测 1ms 级感知不到。它是 storage_task 内部逻辑、不改 API,触发条件（日写千次级/JS 高频 save）出现时再补,勿为"可能的高频"预付复杂度 | 进度 §6.9 六末 |
| 48 | 12-02 | NVS/Flash 地址与三方键档案无档,排查要翻 IDF 源码逆向 | 实测 dump 建档:分区地址 + 三方 registry 见本文件"存储 / NVS·Flash 数据地图";复测:esptool read_flash 0x9000 0x6000 + `tools/nvs_scan.py` | 本文件 |
| 49 | 12-02 | `nvs_scan.py` 初版只按条目内容列键、不解析状态位图,把 `st_test` 的 Erased 物理残骸误报成"仍存在的有效键",数据地图据此错记"残留待清理" | 判断 NVS 键是否存在必须查**条目状态位图**（页偏移 32–63,每条目 2 bit 低位在前,`0b10`=Written 才有效、`0b00`=Erased 是待 GC 的物理残骸）;工具已补过滤,有效键由误报 31 回归 30 个 | 进度 §6.9 八 |
| 50 | 12-02 | 公开头文件 `bsp_task.h` 只 include `task.h`,在 `main.c` 里先于 `FreeRTOS.h` 被引入 → 编译报 "include FreeRTOS.h must appear in source files before include task.h" | 公开头文件必须自给自足:include `task.h` 前先 include `FreeRTOS.h`,写在头文件里,不能依赖调用方的 include 顺序（与 #44"组件内新增头文件依赖同步声明"同族） | `components/bsp_common/bsp_task.h` |
| 52 | 12-03 | 临时堆布局探针在 `heap_caps_walk` 回调里直接 `ESP_LOGI` → 开机循环 abort 于 `lock_init_generic`（newlib locks.c:77） | **walk 回调在堆锁内执行,禁止任何 printf/LOG**:printf 首次调用惰性初始化 newlib 锁要 malloc,持锁临界区内分配失败直接 abort。正确写法两段式——回调只把数据收集进静态数组,walk 返回后再统一打印 | 进度 §6.9 十一 |
| 53 | 12-03 | swdraw 8KB 栈可搬,但创建代码在 vendor `managed_components/lvgl__lvgl/src/osal/lv_freertos.c`——改它,组件重装/LVGL 升级会**静默还原**补丁;权衡（混跑正确性已实证、代价仅 8KB）后暂缓 | 不搬时无维护风险;激活条件=语音实测差这 8K。届时打补丁纪律三件套:①头部 LocalLife 大注释;②升级/重装 LVGL 前必 grep `LocalLife patch` 锚点;③开机日志 `task 'swdraw' stack in PSRAM` 行为防回退标志。**通用教训:任何 managed_components 内的改动都要"锚点注释+升级前检查+运行时日志标志"三件套,否则补丁消失无感知** | 进度 §6.9 十一 |
| 54 | 12-03 | 说"S3 有 2D-DMA 可硬件旋转"——查证后 S3 **没有 PPA**（旋转/缩放/混合加速器是 P4 外设,`esp_driver_ppa` 仅 P4 编入;S3 的 AHB GDMA v1 是纯搬运,2D memcpy 只加速矩形拷贝）;S3 真有的是 JPEG 硬解码器,只帮图片解码不帮刷屏 | **跨芯片外设能力不能凭印象:说"某芯片有某外设"之前必查 `components/soc/<chip>/include/soc/soc_caps.h`（或 build 后的 sdkconfig.h 无此配置项=芯片没有）**;同一代芯片外设差异很大（S3 vs P4 差了 PPA/MIPI-DSI 等） | 进度 §6.9 待办区修正 |
| 55 | 12-03 | RASET 裸屏实验 v1/v2:连发多笔 `tx_color` 后紧跟命令 → 渐亮渐密花屏;`tx_color` 是**异步**的（提交即返回,DMA 在后台飞）,命令撞进在途数据流 | 手动 panel_io 命令流必须显式同步:要么等 `on_color_trans_done` 信号量（正式 flush 做法）,要么足够延时排干;**"API 返回 OK"只代表提交成功,不代表屏收到正确序列** | 进度 §6.9 十二 |
| 56 | 12-03 | 想用 RAMRDC 读显存做客观判据,读回全 FF——`esp_lcd_panel_io_rx_param` 的 SPI 实现只在 **octal** 模式加 MULTILINE 标志,quad 模式读走单线,AXS15231B 在 QSPI 态不响应;手册 P21 读命令（RAMRD/RAMRDC）支持列也**不含 QSPI** | 设计"读回验证"类实验前,先验读路径在该接口形态下存在（查驱动 rx 实现+手册支持列）,否则判据不成立;**QSPI 写-读不对称是常态**（写走 0x32 四线、读未必） | 进度 §6.9 十二 |
| 57 | 12-03 | 事故链:实验发 32 条默认 init 把屏 Gamma 打花(竖纹)→恢复时拼凑 Deep Standby 进入序列(手册未给字节)→屏挂深度待机无法退出(RESX 经 TCA9554 转发够不到)→全黑;叠加两错:背光宏语义用反(`LCD_PWM_MODE_255=0xff-255=0` 是"砍掉量",=全暗非全亮) + RTS 单脉冲复位对本板无效(要 1200bps 法),拿日志宣称"在播"误导用户盯黑屏。最终靠整板断电救回 | **四条铁律**:①实验动了屏的配置类寄存器,收尾必须带恢复步骤(init 重放+目视验收);②手册没给字节序列的命令**不许拼凑**——外部设备状态改变命令无权威序列就不发;③**屏恢复的判据只能是用户的眼睛,串口日志正常≠设备正常**(背光反了日志照样全绿);④占空比/模式类宏用前必查数学含义,不能望文生义(`LCD_PWM_MODE_*` 是"砍掉量") | 进度 §6.9 十三 |
| 58 | 12-03 | 用户两轮拷问暴露表述不严谨:先说"红线只管写 flash"(错——`esp_flash_read` 读也走同一 cache 挂起序列);又用"读 const 不触发暂停"解释开机图合法性(结论对但机制错——读 XIP **不发起**暂停,但暂停发生时旁观任务已被停)。源码核实:`esp_flash_read`→`start`→`spi_flash_disable_interrupts_caches_and_other_cpu`→`cache_hal_suspend(EXT_MEM,ALL)`,S3 上 flash XIP cache 与 PSRAM cache 同属 EXT_MEM 统一挂起 | **说话严谨铁律**:①机制性结论必须有源码/实测行号背书才能说,不确定就先查再说;②"结论对"不等于"论证对"——用户会依据你的机制推理迁移到别的场景,链条错了会害他;③容易被自己的结论带跑:先说结论再找理由=先射箭后画靶。**修正后的准确机制已写入 §1a 红线条目(发起者/旁观者)** | §1a 红线条目 2026-12-03 补 |
| 77 | 12-07 | 抓串口日志读错了文件:PowerShell 命令里 `*> net_log14.txt` 的相对路径按 **PowerShell 自己的 cwd** 解析,而 bash 的 cwd 还停在 `tools/fonts`（上一条命令 cd 过去的,跨命令残留）→ 新日志写进了工程根目录;我读的 `build/net_log14.txt` 是 12-04 的旧文件（旧固件+旧设置+设备时间 12-04）,差点误判"板子跑了旧固件、设置被改",看到 `App version 42b939b`/`Compile time Dec 4` 才起疑 | ①**读日志先核文件 mtime 和 `App version` 行**（git describe,每次构建变;设备日志的 SNTP 时间也可对照）,对不上就是旧文件;②`Compile time` 是 app 描述结构（随版本串一起编译）的编译时刻——版本串没变的增量构建不会更新它（2026-12-07 18:0x~18:2x 五次构建它一直停在 16:00:09,提交后才变）,不能当固件新旧判据,固件身份只认 `App version`（git describe）;③PowerShell 重定向一律写绝对路径或先 `Set-Location`;bash 的 cd 跨命令残留,用完回工程根;④esptool 复位后 USB-Serial/JTAG 重新枚举,COM 口会消失 1~2s,probe 开头要重试,口不在就问用户别硬等（本次 COM9 一度消失,用户回"com9"后恢复） | 进度 §6.9 十六"过程踩坑" |
| 78 | 12-07 | "3 听你的"（开机就在夜间时段怎么办）:我选了"开机即夜间页"并做了 3 处改动（空闲计时视作已满 / 建 UI 前抢先判定 `app_power_night_recheck()` / 时钟开机首读）,实测 UI 一出来就是夜间页;用户看真机后要的是**"开机先正常页面,30s 后进入"**——即原行为。撤回前两处,保留时钟开机首读（主页首秒不再 `--:--`）并报备 | **用户说"听你的"时,默认选与现有行为一致的那一项**;要改默认行为,先把两种表现的差别说清楚再做。撤回时只撤行为改动,顺带的纯改进可留但必须在总结里报备 | 进度 §6.9 十六;app_power.c app_power_init;app_clock.c app_clock_init |
| 80 | 12-08 | 用户问"不是说好收工要检查所有文档吗,为什么还有问题"。12-07 刚做过收工自查,12-08 六份文档逐章通读 + 对照代码核实仍查出 20 处不符:18 处是**自建档起就没对过代码的早期章节**（进度 §3/§4 代码树仍是 11-10 厂商原貌、架构 §2/§3/§11b/§11c/§13 是 V0.x 设计稿原样、需求 §9"RTC 走时需验证"、规范 §4.1 淡入淡出）,2 处是写错的数（net 栈 6KB、lv_mem.c）。根因:历次收工自查都是"围绕当天改动"做关键词 grep + 查相关状态区（大表/待办/版本引用/内存数字）,**从未做过"逐章节对照代码"的通读**;自查清单列的重点全是"会被新实测变旧的动态事实",不含"从未更新过的静态设计稿章节"。另:当天第一轮被问"还有没有更新的文档"时,我只核了 git 状态和文件 mtime 就答"都是最新的",没核内容——说过头 | **收工自查加一步"逐章节过"**:每份文档按章节顺序扫,设计稿性质的章节（架构 §11x/§13 风险表、需求各模块、规范各页）逐条对照代码标"实况/已消解/未实装/已作废";组件树、引脚表、任务表这类"结构事实"每次加组件/改栈都要重画;**回答"文档是否最新"必须基于内容核对——git 干净 ≠ 内容正确** | 进度 §8 12-08 |

### WiFi / 内存挤压（2026-11-21 全天,9 轮战役终通）

| # | 日期 | 坑 | 一句话教训 | 详情 |
|---|---|---|---|---|
| 24 | 11-21 | esp_event_loop_create_default 重复调用→abort | app_event 已建 default loop,组件内不可再调（重复创建即 abort） | 代码注释 |
| 25 | 11-21 | esp_wifi_init 返回 0x101(NO_MEM) | esf 静态 TX 池是**大头（16 个×1.6KB=25.6KB）**,砍 STATIC_TX_BUFFER_NUM 16→6 是最有效一刀 | 本节下文 |
| 26 | 11-21 | LVGL+WiFi 同跑内部 RAM 不够 | 三个方向齐下：DMA 中转缓冲→PSRAM / 删空任务+四任务合并 slow_tick / WiFi 全链裁剪（TX/RX/mgmt/lwIP/保留池）（"DMA 中转缓冲→PSRAM"实际只省约 22KB,见 #41） | 本节下文 |
| 27 | 11-21 | WiFi 后启动→motion/timer 任务建栈失败 abort | **先启 WiFi（大块连续 esf 须堆完整时拿走）,后建任务**;所有 xTaskCreate 加降级兜底（降级≠abort）。**2026-12-22 收工自查核现状,并没有全部落实**:app_net / app_power / app_motion / app_audio 建任务失败会返回错误码,其中后三个在 `main.c` 里经 `ESP_ERROR_CHECK` 仍会 abort;LVGL 主任务、slow_tick 两处调 `bsp_task_create*` 没看返回值,失败是静默的。`js` 任务这处当天已改成记错误日志、按"脚本不可用"降级。动到其余几处创建点时按本条补齐 | main.c;components/app_js/app_js.c `app_js_init` |
| 28 | 11-21 | net_init 任务 2KB 栈溢出→stack overflow 复位 | esp_wifi_init 调用深,任务栈至少 4KB | app_net.c |
| 29 | 11-21 | motion 栈砍 2KB 后溢出 | 3KB 是底线（IMU 读+浮点+LVGL 锁切旋转）,不动 | app_motion.c |
| 30 | 11-21 | sdkconfig sed 改了但数字不变 | sdkconfig 需 **reconfigure** 才进 sdkconfig.h,直接改 sdkconfig 后 `idf.py reconfigure` | 流程 |
| 33 | 11-26 | esp_wifi_init 峰值凭记忆记成 51K/40K | 内存数字以水位探针实测为准:全链路峰值 25.1~28.6 KiB | 本节下文 |
| 38 | 11-27 | 内部 RAM 吃紧,各任务栈（~15K）却全占内部 RAM | 任务栈可以搬去 PSRAM:`heap_caps_malloc(…, MALLOC_CAP_SPIRAM)`+`xTaskCreateStaticPinnedToCore` 实测可用（慢约 1%、切换无差别、不崩）;别的任务写 flash 时它只被暂停 ≤28ms,无恙（同日续测）;条件=本任务永不碰 flash 驱动（§1a）,且须定期让出 CPU（满负荷占核超 5s 会触发任务看门狗告警）。**2026-12-02 正式落地第一步**:slow_tick/motion/pwr_key 经 `components/bsp_common/bsp_task` helper 搬入,内部堆 +8.2KB;LVGL 主任务 2026-12-03 也已搬入（钉核变体 `bsp_task_create_psram_stack_pinned` 保 core 0,flush perf 同级,进度 §6.9 十一）;swdraw 8KB 暂缓（vendor 补丁风险,激活条件=语音实测差这 8K,见 #53）。**2026-12-23 补**:本条"别的任务写 flash 时它只被暂停"的实测只覆盖 CPU 的栈;DMA 外设在写 flash 时搬 PSRAM 数据不在此列,见 #116 | 进度 §6.8 实测记录/§6.9 九、十一 |
| 39 | 11-27 | 写 flash 时屏幕正在从 PSRAM 往面板搬数据（旋转中转缓冲在 PSRAM,与 flash 共用总线;**esp_lcd 发送时 SPI 驱动仍在内部 RAM 开 22.5KB 临时中转,见进度 §6.9**） | 实测相撞无害:传输不出错,被撞的帧慢约 26ms 后恢复,界面不卡不崩;无需"写 flash 前先让屏幕暂停"（用户目视复核:无花屏、无黑屏、无重启） | 进度 §6.8 实测记录 |
| 40 | 11-27 | 音频/语音哪些内存必须在内部 RAM（只查源码与官方文档,未上板） | ①I2S 驱动自己的 DMA 缓冲**只能内部 RAM**:驱动写死 INTERNAL+DMA（`i2s_private.h` 的 `I2S_DMA_ALLOC_CAPS`,无开关）,默认 6 段×240 帧,按位宽/声道约 3~6KB 一路,录音、播放各一套;交给 `i2s_channel_read/write` 的数据缓冲可放 PSRAM（驱动用 memcpy 搬运,`i2s_common.c:1382/1432`）。②ESP-SR 语音识别大头在 PSRAM,但另固定占内部 RAM 约 65~78KB（AFE 链 49~60KB + MultiNet 16~18KB;PSRAM 约 3.0~3.7MB）;TTS 运行时 RAM 20KB、flash 2.2MB。当前内部 RAM 只剩约 11~16KB:搬任务栈腾 13~16KB 不够,语音上板前还要再腾几十 KB（**2026-12-01 补:缺口已由进度 §6.9 第①项补平,稳态余量 110.4KB,见"内部 RAM 总账"行**） | 官方 benchmark 文档（master）;IDF v5.5.4 esp_driver_i2s;进度 §6.1③ |
| 41 | 11-28 | 屏幕传输在内部 RAM 常驻一块 22.5KB 的隐藏中转（11-21"DMA 中转缓冲→PSRAM"的收益被高估） | esp_lcd 的 SPI 面板驱动发数据时不带 `SPI_TRANS_DMA_USE_PSRAM`,SPI 驱动就先把 PSRAM 缓冲拷进内部 RAM 临时块再发;最后一块的临时块要到下一块发命令时才回收,所以常驻。实测令其回收:内部余量多出 22,532 字节。想真正省下须让传输直接从 PSRAM 发（硬件支持,缺的只是标志）;退路是把块改小。**直传前先验:SPI 的 DMA 直接读 PSRAM 时,别的任务写 flash 会不会出错（2026-12-23 立,见 #116）** | 进度 §6.9 |
| 42 | 11-28 | LVGL 有两个任务栈在内部 RAM:主任务 8KB + 绘制线程 swdraw 8KB | swdraw 是 LVGL 自带的软件绘制线程（`CONFIG_LV_DRAW_THREAD_STACK_SIZE=8192`）,此前任务清单漏记;实测峰值主任务 5.8KB、swdraw 1.7KB。搬栈时要把它算进去 | 进度 §6.9 |
| 43 | 11-28 | 调试开关自己吃内存:`CONFIG_FREERTOS_USE_TRACE_FACILITY` + `CONFIG_HEAP_TASK_TRACKING` 占约 11KB 内部 RAM | 只能量的时候临时开（用 sdkconfig 副本,不动工程配置）,量完关掉;另 `heap_caps_get_per_task_info` 的结果不要拿 `pcTaskGetName()` 取名,已删除任务的句柄是悬空的,会死机 | 进度 §6.9 |
| 68 | 12-04 | 关热点后设备不再重试（U8 第一步真机,前一版按原因码把 8/36 当"自己断的"忽略）。驱动对"热点关闭/被踢"这次报 200、下次报 **8（ASSOC_LEAVE）**,与自己 `esp_wifi_disconnect()` 后收到的原因码相同——按码判"谁断的"必错 | "自己发起的断开"只能用**显式标志**:`self_disconnect()` 置 `s_self_disc` 再调驱动,下一条 DISC 消费掉即忽略;标志只在 `s_active`（驱动非空闲）时置,防悬空吞掉下次真断开;原因码只用来分类"失败类型"（找不到/密码错/瞬时） | app_net.c self_disconnect/on_disconnected |
| 69 | 12-04 | 改密码再改回、路由后台显示已重连,时钟卡 WiFi 叹号不消失（用户报）。重连拿到 IP 后 SNTP **不会立刻再请求**（lwIP sntp 按 1h 周期轮询）,状态卡在 CONNECTING 直到下个周期 | 任何"拿到 IP"后主动 `esp_sntp_restart()`（5.5.4 没有 `esp_sntp_request`）;UI 侧 NET_STATE 事件回调拿锁超时会被丢弃（#34）,时钟卡/WiFi 卡/网络面板都靠 1s 轮询读快照自愈,事件只做加速 | app_net.c CMD_GOT_IP;ui_home_cards.c card_clock_refresh |
| 70 | 12-04 | 换凭证 `ESP_ERROR_CHECK(esp_wifi_set_config)` abort "sta is connecting, cannot set config"（`ESP_ERR_WIFI_STATE`）;驱动默认把配置写 `nvs.net80211`,"忘记网络"后残留配置下次开机会自动重连;`esp_wifi_scan_start` 在"正在连接"时也返回 `ESP_ERR_WIFI_STATE`;扫描结果占驱动动态内存 | `wifi_init_config_t.nvs_enable=false`（凭证唯一真相=NVS `ll/wifi_cred`）,配置在 `esp_wifi_start()` 前写好;set_config 前先 disconnect + 100ms×10 重试;**WiFi 驱动 API 永不 ESP_ERROR_CHECK,失败只记日志**（例外:init 期的 `esp_wifi_set_mode`/`esp_wifi_start` 仍是 `ESP_ERROR_CHECK`,见 `app_net.c`）;扫描被拒等 1s 重试最多 8 次（期间事件在队列排队不丢）;读完 `esp_wifi_clear_ap_list()` | app_net.c apply_cred_config/do_scan |
| 71 | 12-04 | 密码错时驱动报法不固定:先 15（4 次握手超时）,1s 后重试报 205（CONNECTION_FAIL）。205 若按"瞬时故障→找不到热点"走退避,状态在"连接中/未连接"间摇摆,**永远到不了"密码错误"**（真机日志） | 失败分类看链条不看单条:紧随认证类失败之后的 205 仍计密码错（`s_auth_prev`）,连续 3 次停;拿不到热点/连上/换凭证清标志 | app_net.c on_disconnected |
| 72 | 12-04 | 面板里点"忘记网络/连接"后串口出现 `net state -> X DROPPED (lvgl lock timeout)` | 预期现象非缺陷:状态变化由 LVGL 任务自己触发（它正持锁）,sys_evt 里的 NET_STATE 回调 200ms 拿不到锁就丢;界面靠各面板 1s 轮询读快照自愈（#51 思路）。**LVGL 任务里触发状态变化的控件,不要指望事件回传刷新自己**;sys_evt 栈余量 ~660B（#36）,SCAN_DONE 这类回调只置标志,重建列表在 LVGL 任务的 tick 里做 | app_ui.c on_net_state;ui_panel_network.c tick_cb |
| 95 | 12-11 | 子代理跑的 Bash 命令（`IDF="…"; echo … && grep … "$IDF/…"`）每次都弹权限确认,用户得一直点（弹窗里的 "Contains simple_expansion"）:命令里有变量赋值/`$VAR` 展开或 heredoc 时,Claude Code 没法静态确认最终执行什么,前缀放行规则和内置的只读命令白名单都对不上;点"不再询问"存进 `.claude/settings.local.json` 的多是整条命令的精确规则,换个写法又弹 | **多步可以串在一起跑（用户要求:效率优先）,但每一段都得是已放行的写法**:不带 `VAR=…` 赋值、不引用 `$VAR`、不用 heredoc、不用 `cd "…" &&`（git 用 `git -C <路径>` 或在仓库根执行）;查代码优先用内置 Grep/Read/Glob 工具而不是 Bash grep;**给子代理的提示词里必须写明这一条**（子代理沿用会话的权限规则与模式）。想彻底不弹只能改权限模式（用户级 `~/.claude/settings.json` 的 `permissions.defaultMode`,或启动时加 `--dangerously-skip-permissions`;项目级设置里写 bypass 不生效）——这是用户的决定,不替用户改 | Claude Code 文档 permissions / sandboxing / sub-agents;2026-12-11 用户反馈 |
| 96 | 12-14 | 收工的干净构建"假成功":后台 `idf.py -B E:/_llclean build … \| Select-String … \| Select-Object -First 12` 报退出码 0,实际全量编译的第三方告警（LVGL 段属性冲突、FreeRTOS `atomic.h` 未用函数）远超 12 条,PowerShell 管道取满 12 条就提前结束、ninja 成了孤儿,构建目录是半成品（`libmqtt.a` 残缺、`libesp_hid.a` 删不掉）;接着在同一目录跑烧录触发的构建与重试分别报 `File can't be removed and still exist` / `objdump: file format not recognized`,看着像杀毒软件占文件的环境问题,其实是残缺目录 | **全量构建不要用 `Select-Object -First N` 截断输出**:改 `2>&1 \| Out-File -Encoding utf8 <绝对路径日志>` 再 `Select-String` 看关键行,以 `Project build complete` / `Test-Path <bin>` 为准,不信管道退出码;目录一旦半成品就整个删掉重建,别在上面续跑;平时增量构建告警少,同样的截断写法恰好不出事,所以一直没暴露（全量构建的告警全来自 LVGL/FreeRTOS/IDF 头文件,自研代码零告警） | 进度 §8 12-14 |
| 97 | 12-14 | 照只读复核的意见删掉 `app_net.c` 里"没用到"的 `#include "nvs.h"`（文件内确无 `nvs_*` 调用）,干净构建编到 96% 才报 `'ESP_ERR_NVS_NOT_FOUND' undeclared`——错误码常量也来自 `nvs.h` | 判"某个 include 多余"不能只 grep 函数调用,还要 grep 该头文件提供的**宏/常量/类型**（`ESP_ERR_NVS_*`、`nvs_handle_t` 等）;已恢复该行并在旁边注明用途 | `components/app_net/app_net.c` |

**WiFi 内存全景（真机实测）**：
- WiFi 驱动常驻内部 RAM = **~27.4KB**（TX 池 9.6K + 驱动任务栈 3.5K〔2026-11-28 日志 stack:3584,原记 6.6K 不准〕+ lwIP + phy）——归驱动所有,不随 net_init 任务栈释放,直到 `esp_wifi_deinit()`
- U8（2026-12-04）起 net 任务常驻,4KB 内部栈不回收（原记"net_init 任务栈 4KB 是临时的,vTaskDelete 自删即回收"已不成立;现仅 esp_wifi_init 失败降级时任务才自删）
- **水位探针实测（2026-11-25/26,app_net `heap[...]` 四点;口径=内部堆当前值与开机以来最低水位）**:esp_wifi_init 占用=init 前后差 **27092×4、23660×2 字节**（六次启动,两次偏低 3432 字节,原因未查）,init 期间无更深瞬时下探;start 期间再瞬时下探 1756~1796 字节;**全链路峰值（init 前内部堆 − 最低水位）=25716~29320 字节（25.1~28.6 KiB）,随 init 占用的启动间差异浮动**——曾记的 51K/40K 不成立;未连 WiFi 时最低水位出现在 start 段,连上的四次中两次连接过程比 start 段再低 1936 字节（got-ip 最低 11231）,两次未创新低;got-ip 后回升到 15703~16495）
- **内部 RAM 总账（2026-11-28 按阶段实测,明细与原始日志见进度 §6.9）**：`app_main` 开始时堆 98,403 字节（链接口径 116KB,系统任务启动已占约 22K）。稳态去向（WiFi 已初始化、未连接）:屏幕 SPI 中转块 22.0K + WiFi 驱动 23.5K + LVGL 两个任务栈 16.4K + lwIP/时钟闹钟初始化等 4.4K + 事件总线 3.8K + slow_tick 与 motion 各 3.4K + 显示触摸 I2C 驱动 3.5K + 按键任务和 ADC 2.5K + NVS 2.1K,空闲 14.9K,**最大连续块只有 10.2K**。（原 2026-11-23 估算"116KB ≈ LVGL 任务栈~6K + DMA 保留池 16K + … + 剩余 ~11.4K"作废）**2026-12-01 更新:关 7 个用不到的 LVGL 颜色格式后（进度 §6.9 四）,稳态空闲 15.3K→110.4K、最大连续块 10.2K→48K——语音内部 RAM 缺口就此补平,余约 33KB 给 I2S DMA 缓冲与语音任务栈**。**2026-12-01 晚补:统一 Flash 任务 `storage_task`（4KB 内部栈 + 队列/同步对象）已落地,临时自测读到内部空闲 102,635B;该读数处于开机 WiFi 重试阶段,不能直接与 110.4KB 稳态基线相减,精确净开销待同口径复测（进度 §6.9 五）**。**2026-12-02 补:storage_task 净开销实测 4,772B（105,671 vs 110,443 同口径差）,上账已销。2026-12-03 更新:四任务栈搬 PSRAM 后（LVGL 8K+slow_tick 3K+motion 3K+pwr_key 2K）,同口径稳态 before-init 129,811B、最大连续块 94.5K（布局实测,进度 §6.9 十一）;LittleFS 落地再 −1.7KB → 128,107B（§6.9 十四）;swdraw 8K 暂缓（#53）**。**2026-12-02 补:slow_tick/motion/pwr_key 三任务栈搬 PSRAM 后,同口径实测稳态空闲 105,671→113,907 字节（+8,236）、最大连续块 43,008→49,152;storage_task 净开销按同口径基线差≈4.8KB（12-01 110,443 − 搬前 105,671）,上句"待复测"销账（进度 §6.9 九）**。**2026-12-04 更新:LVGL 对象池迁 PSRAM 后（#65,方案 A）,同口径 `heap[before-init]` 125,299→**189,111B（+63.8KB）**、WiFi 启动后 165,427B——LVGL 不再占内部 RAM,池账改记 PSRAM（lv_mem_monitor 的 free/total 是 PSRAM 堆整体,`max_used` 才是 LVGL 自身峰值）**。**2026-12-07 复测（U12 夜间层 + `app_alarm_next` 加入后）:同口径 before-init 188,943B（较 12-04 −168B,夜间层句柄等静态数据）、WiFi 启动后 165,259B、got-ip 159,335B（最低水位 154,867）;LVGL 池 free 8,016,708/8,383,996（夜间层 1 个整屏对象 + 3 个 label 约占 2KB）;bin `0x2e70e0`**。**2026-12-10（声音第一版）/2026-12-11（收工自查修正,I2S 改按单声道 init;干净构建）复测:同口径 before-init 187,639 → 187,751B、WiFi 启动后 155,595 → 159,615B、got-ip 约 149.0KB → 152,951B（最低 148,519）,较 12-08 的 got-ip 仍 −6.4KB（驱动与库结构 + audio 任务;DMA 缓冲 3.8KB 开机起常驻）;LVGL 池 free 8,004,748/8,383,824;bin `0x2f3960`。增量构建读到的数字可能带偏,以干净构建为准（#93）**。**HEAD `3f48512`（显示存储改动后）复测 before-init 187,631 / after-start 159,495 / got-ip 152,871（最低 148,403）,与前述只差百来字节**。**2026-12-14 复测（HEAD `a66dad7`:声音迁入设置→声音面板、`app_voice` 灵敏度配置、删夜间静音标志;全量干净构建）:同口径 before-init **187,759** / after-init 159,859 / after-start 159,623（最低 157,803）,较 12-11 干净构建各 +8B;本次开机热点未开（`reason 201 (no AP)` 退避重试）,无 got-ip 数字;LVGL 池 free 8,007,424/8,384,020;bin `0x2f3c00`**。**2026-12-22 复测（HEAD `2f2e2ed`:`app_js` JS 运行时 + 收工自查修正;全量干净构建,热点开着）:同口径 before-init **183,671** / after-init 155,771 / after-start 155,535（最低 153,715）/ got-ip 148,655（最低 144,535）,较 12-14 干净构建的 before-init 与 after-start 各 −4,088B（JS 运行时的静态数据约 3.8KB——DIRAM 191,663 → 195,439——加作业队列、任务控制块等零碎;`js` 任务栈、引擎堆和句柄 / 定时器 / 订阅表都在 PSRAM,不吃内部 RAM）;LVGL 池 free 8,006,688/8,383,996;bin `0x3c7fb0`**。**2026-12-23 复测（mbedTLS 改道 PSRAM + `js` 任务栈 16KB → 96KB + 取网页任务栈搬 PSRAM;全量干净构建,热点开着）:before-init **182,903** / after-init 155,003 / after-start 154,767（最低 152,947）/ got-ip 147,883（最低 143,763）,较 12-22 各 −768B——不是漏,是搬任务栈的删除路径把 `vTaskSuspend` / `eTaskGetState` / `xTaskGetStaticBuffers` 链了进来,它们在 IRAM、与数据堆共用内部 SRAM（DIRAM 195,439 → 196,163,#117）;PSRAM 空闲（got-ip 那一刻的 `all=`）8,039,404 → 7,956,680 B（−82,724B,主要是 `js` 栈放大 80KB）;LVGL 池 free 8,006,688/8,383,996;bin `0x3c87e0`。取网页期间的内部占用另记:一个 HTTPS 连着时约 5KB（12-22 约 47KB,#114/#117）**
- iPhone 热点须开"最大兼容性"（=2.4GHz,ESP32 不支持 5GHz）
- 对完时可 `esp_wifi_stop()+deinit()` 回收 27.4KB,需要时重新 init（~2s 重连）——符合需求 §9 联网降频
- **WiFi/PHY 组件内部 NVS 为系统例外（2026-12-02 只读审计）**：闭源 WiFi 库与 esp_phy 硬编码默认分区 "nvs"（与 `ll/alarms` 共用 24KB/6 页/GC/擦写寿命）,不可改道 app_storage、不可换分区;可关（`ESP_WIFI_NVS_ENABLED`/`ESP_PHY_CALIBRATION_AND_DATA_STORAGE`=n,代价每次开机全量 RF 校准）,暂不做。WiFi 任务栈与硬件收发静态池必须内部 SRAM（关 cache 窗口须继续跑）;动态 buffer/lwIP pbuf 自动优先 PSRAM（TRY_ALLOCATE_WIFI_LWIP=y）。任务间数据交互四条契约见架构 §5 2026-12-02 注

**ESP32-S3 内部 SRAM 512KB 完整账本**（map 文件+heap_init 实测,2026-11-21）：

| 区域 | 大小 | 性质 | 可优化？ |
|---|---|---|---|
| ICache（指令缓存） | 16KB | 硬件固定 | ✗ |
| DCache（数据缓存） | 32KB | 硬件固定（PSRAM 必经） | ✗ |
| IRAM 中断向量 | 1KB | 硬件 | ✗ |
| IRAM 代码段 | ~204KB（**2026-12-01 后 ~122KB**,见下方结论补注） | WiFi 驱动/FreeRTOS 内核/中断处理——必须放 SRAM 才能高速执行;2026-11-28 摸底发现其中 LVGL 软件渲染代码占 103KB,2026-12-01 关 7 个颜色格式后整族裁掉（进度 §6.9 四） | 极有限 |
| .data+.bss（全局变量） | ~136KB | **bss 113K**:LVGL ~66K（其中 64K 内存池）+ 本项目 ~33K（沙漏页画布 32K）+ WiFi 驱动各库 ~9K + lwIP ~3.4K + 其余系统库 ~4K;**data 22.5K**:hal/phy/FreeRTOS/flash 驱动的参数表等（2026-11-28 按 map 校准;原记"LVGL ~25K、本项目 ~8K、mbedcrypto ~15K、lwIP ~12K"不准） | 有限——LVGL 内存池与沙漏画布可搬 PSRAM（约 96K）,其余要裁功能才省 |
| 动态堆（malloc/任务栈） | **116KB** | 唯一可自由分配——任务栈+WiFi esf+DMA 保留池全在此（`app_main` 开始时实测空闲 98,403 字节,2026-11-28） | ✓ 主战场 |
| RTC RAM | 7KB | 深度睡眠 | ✗ |

> **结论：512KB 中 ~390KB 在写第一行代码前就被占死**——真正可自由分配的只有 116KB 动态堆,这也是 WiFi 27KB 打得艰难的根本原因。后续大块数据一律 PSRAM（余 7.7MB）。**2026-11-28 补:并非全无余地——指令区里的 LVGL 103KB、内存池 64KB、沙漏画布 32KB 可以往外挪,另有屏幕 SPI 中转块 22.5KB 可去掉,合计约 200KB 待腾（进度 §6.9）。2026-12-01 补:其中第①项"关 7 个用不到的 LVGL 颜色格式"已落地,IRAM 实测 −86.5KB、稳态内部堆 +95.1KB（15.3K→110.4K、最大连续块 48KB）,语音缺口补平;余下②~④约 100KB 视语音引入时实测占用再决定是否继续（进度 §6.9 四）。另:本表为 2026-11-21 map 口径,关格式后 IRAM 代码段实测由 211,200 降至 124,672 字节,指令区收缩部分直接外扩为堆可用空间,最新内部余量以上板实测为准。**2026-12-22 补注:本表还有两格早已失真——".data+.bss"里的"LVGL 64K 内存池"2026-12-04 起迁到 PSRAM（#65）;"动态堆 116KB"是当时的链接口径,池迁出后堆区已变大。看当前余量请用本节上方"内部 RAM 总账"的最新一条,别用本表的数。**

**SNTP 对时链路（2026-11-21 全通）**：
- 触发链：每 1h（`CONFIG_LWIP_SNTP_UPDATE_DELAY=3600000`）lwIP SNTP 向 ntp.aliyun.com 发 UDP → NTP 应答 → lwIP 设系统时钟 → `sntp_sync_cb` 回调 → 发 `LL_EV_TIME_SYNCED` 事件（载荷 bsp_rtc_datetime_t）→ app_clock 订阅 → `app_clock_sync_time()` 写 PCF85063 + 更新缓存
- **每次 NTP 应答都写一次 RTC**（校正 RTC 漂移 ±20ppm/天 ~2s;PCF85063 每小时写一次无压力）
- NTP 失败不写（断网跳过,下周期再试）;WiFi 断线重连后拿到 IP 立即 `esp_sntp_restart()`（见 #69）;无网络时每 10 分钟重探
- **时间三层降级链**：开机读 RTC → 有效直接用（断电走时 ✓）;无效（首次上电/电池耗尽）→ 尝试 SNTP → WiFi 不在则**编译时刻兜底**（`CLOCK_SET_COMPILE_TIME=1`,精度=烧录到开机间隔,已标注退役留降级）
- 对时间隔现为 1h（`CONFIG_LWIP_SNTP_UPDATE_DELAY=3600000`）;需求 §9 功耗策略提过 12h（配合 WiFi 动态开关）,未改

**WiFi sdkconfig 裁剪定稿**（sdkconfig.defaults 已固化）：
```
SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y    # lwIP 可迁移部分进 PSRAM
SPIRAM_MALLOC_RESERVE_INTERNAL=16384  # 保留池 32K→16K
ESP_WIFI_STATIC_TX_BUFFER_NUM=6    # 16→6 (esf 池大头,省 16KB)
ESP_WIFI_STATIC_RX_BUFFER_NUM=2    # 10→2（IDF 默认 10;原记"4→2"有误,2026-12-22 核 git 历史更正）
LWIP_MAX_SOCKETS=4                  # 10→4
LWIP_TCPIP_TASK_STACK_SIZE=2048     # 3072→2048
# AMPDU TX/RX 关闭（吞吐无关紧要,对时场景）
# WPA3 关闭
```

**未砍候选项（2026-11-23 记）**：`CONFIG_LWIP_IPV6=y` 仍开着——用户决定**先不动，后面真不够内存时再关**（对时/和风走 IPv4，关掉不影响功能；能省多少未实测）。
**mbedTLS 的内存放哪（2026-12-22 记;2026-12-23 已改道 PSRAM）**：IDF 默认 `CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC=y`,mbedTLS 的分配全落内部 RAM——一个 HTTPS 取网页要占约 47KB 内部 RAM,其中约 32KB 是 mbedTLS 的分配（收 16KB + 发 4KB 固定缓冲、握手后留着的对端证书约 4KB、握手临时量）。**2026-12-23 起 `sdkconfig.defaults` 固化 `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`**（用户"把 HTTPS 移到 PSRAM"）:全部走 PSRAM、没有内部回退（S3 的硬件 AES / SHA 驱动支持缓冲在 PSRAM,已核 IDF 5.5.4 源码）;两版固件同一天实测,一个 HTTPS 只占约 17KB;**同日下午把取网页任务的 12KB 内部栈也搬进 PSRAM 后约 5KB**（1 个时内部空闲 149.9KB、4 个 135.8KB）,耗时看不出差别（#114、#117）。`net.fetch` 的 HTTPS 并发上限跟着这个配置走。代价:TLS 密钥落在没加密的 PSRAM——只用来取公开数据。

---

### 存储 / NVS·Flash 数据地图（2026-12-02 dump 实测,排查存储问题直接查这里）

**Flash 分区布局**（`partitions.csv` 经 gen_esp32part 反解析,即板上实况）：

| 分区 | 地址 | 大小 | 说明 |
|---|---|---|---|
| 分区表 | 0x8000 | 4KB | 本表本身 |
| nvs | 0x9000 | 24KB（0x6000,6 页×4KB） | **三方共用**（见下表）;约 250 次写 GC 才擦一轮 |
| phy_init | 0xF000 | 4KB | 出厂 PHY 初始化参数,`esp_partition_read` 只读,**非 NVS** |
| factory | 0x10000 | 8MB（尾 0x810000） | 固件 + EMBED 资源 |
| （预留） | 0x810000~0xC10000 | 4MB | 未来 factory 扩 12MB 仍不动 storage 的余量 |
| storage | 0xC10000 | 3MB（0x300000,尾 0xF10000） | **LittleFS,挂载点 `/store`**（2026-12-03 落地,`format_if_mount_failed=true` 首次上板自动格式化;write/read/delete/size 接口全经 storage_task,单次 ≤512KB,进度 §6.9 十四;2026-12-22 加 mkdir,现有 `/store/js` 目录给 JS 脚本用,见下表 `js` 行与 #106）;尾部约 960KB 富余 |

**nvs 分区三方 registry**（dump 实测;NVS 为日志式追加,同键新旧条目共存,下表为最新条目）：

| 写入者 | namespace | 实测键 | 说明 |
|---|---|---|---|
| `app_storage`（我们,storage_task 唯一自研写入路径） | `ll`（idx4） | `alarms` | blob **32B** 整表快照;每次写 = BLOB_IDX 1 条 + 数据 2 条 = **96B** |
| 同上（2026-12-03 新增,U12a） | `ll`（idx4） | `display` | blob **5B**（`ll_display_cfg_t`:normal_pct/night_pct/night_en/night_start_h/night_end_h,各 u8）,人工级写（滑条松手/开关/滚轮各一次;**异步写、值没变不写**——2026-12-11 起对齐 `audio` 行的做法,原为同步写且只点没拖也写）;读回长度不符即用默认 `{100,30,false,22,7}` |
| 同上（2026-12-04 新增,U8 配网） | `ll`（idx4） | `wifi_cred` | blob **98B**（`ssid[33]+password[65]`,**单组**凭证,`app_net_set_cred/forget` 经 storage_task 写,人工级写）;读回长度不符或 ssid 首字节为 0 = 未配置,不连;**驱动自己的配置不再落盘**（`nvs_enable=false`,下一行 nvs.net80211 的 26 键自此不再更新,旧条目残留属正常） |
| 同上（2026-12-10 新增,S3 音频） | `ll`（idx4） | `audio` | blob **2B**（`{sys_vol, alarm_vol}` 各 u8 0~100,默认 {100,100};读回长度不符或越界即用默认）;设置→声音面板滑条松手**异步写**（界面任务栈在 PSRAM,只入队不等待）,只点没拖不写;按条目格式推算每次写 = BLOB_IDX 1 条 + blob 头条目 1 条 + 数据 1 条 = 96B（头条目 32B + 数据按 32B 取整,已对 IDF 源码 `nvs_page.cpp` writeItem / `nvs_storage.cpp` writeMultiPageBlob 核过,原记 64B 漏算头条目）,**未 dump 复测** |
| 同上（2026-12-14 新增,U10b） | `ll`（idx4） | `voice` | blob **1B**（`{sens}` u8,`ll_voice_sens_t` 0=低/1=中/2=高,默认 1=中;读回长度不符或越界即用默认）;设置→声音面板点选"语音灵敏"按钮**异步写、同值不写**,供后续 S4 离线语音识别读取 |
| 同上（2026-12-22 新增,JS 脚本存储） | `js` | **键名由脚本自定**（1~15 字符,`store.set` 写） | blob = 脚本存的字符串,≤4000B;`store.set` **异步写**,空串 = 删除（走同步的 erase）;`store.del` 同步;接口见 `设计/JS运行时与脚本接口.md` §4。默认脚本不写任何键;2026-12-22 自测写的 `tphase` / `tph2` 已删。**namespace 条目在首次写入时才创建;未 dump 复测** |
| 同上（已删除,仅余物理残骸） | `ll`（idx4） | `st_test` | **逻辑上早已清除**：§6.9 五自测结束即 `erase_key`;dump 中 4 条残骸（p5 e41/e51/e52/e62）状态位全为 `0b00`(Erased),物理字节待 NVS GC 回收。旧版 `nvs_scan.py` 未解析状态位图曾误报为有效键（2026-12-02 修正,见 #49） |
| `esp_phy`（系统例外） | `phy`（idx3） | `cal_version`（u32=711） / `cal_mac`（blob 6B） / `cal_data`（blob **1904B**） | RF 校准;每次重校写一条 1904B 大头;版本字节 0x00/0x80 写一次交替一次 |
| WiFi 闭源库（系统例外） | `nvs.net80211`（idx2） | **26 键**：19×u8（opmode/ap.sndchan/sta.chan(=6)/bssid.set/sta.scan_method/sta.sort_method/sta.minauth/sta.pmf_e/pmf_r/rrm_e/btm_e/mbo_e/ft/owe/bss_retry/trans_d/sae_h2e/sae_pk_mode/sta.pwr_reset）+ `sta.minrssi`（i8=-127）+ `sta.lis_intval`（u16=3）+ 5×blob：`sta.ssid`(36B)/`sta.pswd`(65B)/`sta.apinfo`(700B)/`sta.sae_h2e_id`(32B)/`sta.apsw`(2B) | 配置变更时写,与 alarms 共用同一 24KB 分区/GC/寿命 |
| （仅命名空间定义条目） | `misc`（idx1） | （无数据键） | 谁创建的未查,定义条目常驻 |

**RAM 地址实测（2026-12-02 启动日志）**：WiFi 驱动任务 TCB 地址启动顺序调整前后实测 `0x3fcd9854` / `0x3fcd985c`（core0、prio 23、栈 3584B,内部 SRAM 区）——**该地址随内部堆分配顺序浮动,非固定值,以当日启动日志为准,勿作绝对地址比对**;其余 WiFi 内存数字见上节"WiFi 内存全景"。

**复测方法**：`python -m esptool --port COM9 --chip esp32s3 read_flash 0x9000 0x6000 build/nvs_dump.bin` → `python tools/nvs_scan.py build/nvs_dump.bin`。条目格式权威出处 `esp-idf/components/nvs_flash/src/nvs_types.hpp`（class Item）,已与多个已知键值互证。脚本按条目状态位图只列 `Written` 有效键（Erased 物理残骸不计入）,状态编码出处 `nvs_flash/nvs_partition_tool/nvs_parser.py` + `nvs_constants.h`。

## 1a. 关键约束（勿违反,违反即返工）

| 约束 | 内容 | 来源 |
|---|---|---|
| **主页 v1 勿删** | `components/app_ui/app_ui.c` 的主页 v1（S2.4 深色版）是**夜间模式基准样式**,任何重构（含 U3 主页 v2）不得删除/重写——U3 做法=加新不删旧,拆日间（设计稿三栏）/夜间（v1）双样式切换。**2026-12-07 起作废**:U12 落地后夜间模式=top layer 独立覆盖层,夜间页按用户意见只留一个 160px 时间,v1 版式（64px 时间+日期/星期/闹钟/电池）已改写;当时"保留"的目的是夜间模式免重写,实际夜间层沿用了 v1 的层与 1s timer 骨架、配色,目的已达成 | 用户 2026-11-19/11-20 两次明确要求;需求 V0.8 §7;作废依据=用户 2026-12-07（#73,需求 V1.4 §7） |
| **开机图已定稿** | `boot_logo.c` 用户实物素材（已裁装饰边）,勿改;换图方法见 AI 记忆/文件头注释 | 用户 2026-11-19 |
| **WiFi 凭证唯一真相=NVS `ll/wifi_cred`,驱动 API 只在 net 任务** | 2026-12-04 U8 配网落地,原"WiFi=临时硬编码（WIFI_TMP_*）"约束作废:单组 SSID/密码经 `app_net_set_cred/forget` 存取,**驱动 `nvs_enable=false`、永不 ESP_ERROR_CHECK**（例外:init 期的 `esp_wifi_set_mode`/`esp_wifi_start` 仍是 `ESP_ERROR_CHECK`,见 `app_net.c`）;所有 `esp_wifi_*` 调用只在 `app_net` 的内部栈工作任务里（LVGL/事件/PSRAM 栈任务只投命令）;六态机（`app_net_state_t` 共 6 个值,含未配置;原记"五态"系数错）/退避/密码错 3 次停/无网络 10 分钟重探归 app_net,UI 只读快照 | 用户 2026-12-04 定;app_net.h;#68~#71 |
| **公司电脑不留私人痕迹** | git 提交邮箱用 noreply 地址（历史已重写） | 项目惯例 |
| **背光只走 `bsp_lcd_set_brightness(pct)`** | 亮度以 10~100% 为口径,内部映射到实测 duty 30~155（#60）;**唯一例外=小夜灯**:亮灯时走 `bsp_lcd_set_brightness_max()`（duty 0 = 硬件极限,不是百分比档,U6 2026-12-03 用户定）,在 `bsp_lcd` 内部实现。app 层不得直接 `setUpduty`/碰 `LCD_PWM_MODE_*` 宏——语义反直觉（低 duty=亮）,绕过封装=重现 #57 事故 | bsp_lcd.h;#57/#60;app_power.c apply_brightness |
| **拖动归属控件必调 `ui_gesture_owner_mark()`** | 滑条/滚轮/将来的旋钮等以拖动为主要交互的控件,创建时必调（= `GESTURE_OWNER` 标 + `PRESS_LOCK` 两件套,缺一不可）;少标 → 拖动翻页,少 PRESS_LOCK → 手指抖出控件即失联（#62）。**top layer 全屏遮挡层（小夜灯白层、夜间页）同样必打**——indev 级 GESTURE 不经对象查找,"可点击吃掉触摸"挡不住横滑翻页（#64/#73） | app_ui_nav.h 契约;#62/#64/#73 |
| **ISR 不碰 LVGL 对象/堆** | 2026-12-04 起 LVGL 对象全在 PSRAM（#65）;flash 写/擦期间 PSRAM 不可访问,**任何中断服务程序、ISR 派发的 esp_timer 回调都不得读写 LVGL 对象或 lv_malloc 出来的内存**（会 `Cache disabled but cached memory region accessed` 复位）。现有调用点已核:lv_tick 走 esp_timer 任务回调、flush 完成 ISR 只给信号量。跨任务更新=持 bsp_lcd_lock 改对象;**低优先级 / 高频的更新方（JS 脚本）不持锁,按 #102 入队、由显示任务里的 LVGL 定时器应用** | #65;#102;bsp_lcd.c tick_timer/flush_ready_cb;app_js_ui.c |
| **出声链路开关顺序:先功放、后 codec** | 一次出声 = 功放开 → 等（PA_SETTLE）→ codec 上电 → 等（CODEC_SETTLE）→ 响 → codec 掉电 → 等 → 功放关（`app_audio.c` 的 `session_open/close`）。**别按直觉改回"codec 先稳定再开功放"**——那样每次开头必有一声"啪"（#82）;两级之间的等待是首声半秒延迟的来源,压太紧"啪"会回来;**开机关**:`bsp_exio_init` 把 NS_MODE 设成输出的同时即拉低,`bsp_codec_init` 一进来先关功放（出错早退也不留开着的功放;2026-12-11,见 #84/#89） | #82/#84/#89;app_audio.c session_open/session_close |
| **PSRAM 栈任务零 flash 驱动接触** | 工作台（栈）在 PSRAM 的任务不得调用任何会走到 flash 驱动的 API,`esp_flash_*`、`esp_partition_*`、NVS、文件系统,**读也不行**;读写设置交给内部栈任务,其缓冲也须在内部 RAM。JS 方案脚本任务的硬约束。2026-11-27 实测:"别的任务写 flash"对它无害（只被暂停 ≤28ms）;自己调未测,按文档禁止。**2026-12-01 补:`app_storage` 已建 4KB 内部 RAM 栈的 `storage_task`（第一阶段 NVS）,调用方栈/数据可在 PSRAM,但交给 flash 驱动的缓冲经内部 RAM 中转,读回也在 Flash 操作完成后才拷回;`app_alarm` 已于 2026-12-02 完成改道(app 层直接 `nvs_*` 调用仅剩 `app_storage.c`）;LittleFS 大文件接口已于 2026-12-03 落地（进度 §6.9 十四）**。**2026-12-02 补:slow_tick/motion/pwr_key 栈已在 PSRAM（经 `bsp_common/bsp_task` helper,进度 §6.9 九）,三任务体注释已注明约束;今后搬任务栈一律用该 helper,红线写在其头注释里**。**2026-12-03 机制补全（用户追问后源码核实）:**读 flash 外设接口与写走同一暂停序列（`esp_flash_read` 同经 `start` → `spi_flash_disable_interrupts_caches_and_other_cpu` → `cache_hal_suspend(EXT_MEM, ALL)`——S3 上 flash XIP cache 与 PSRAM cache 同属 EXT_MEM,整体挂起）,故"读也禁"的依据更实。**真正机制=发起者/旁观者**:暂停序列要求发起任务在 cache 挂起后继续执行等待擦写完成——其栈若在 PSRAM 即撞死;而"正在读 XIP const 数据（开机图/字体）"的任务只会成为被暂停的旁观者（两核先停,任务不执行任何访存）,旁观安全。**XIP 读 const 数据合法的依据是"不发起",不是"读不触发暂停"——表述时勿混淆** | ESP-IDF 官方文档 External RAM·限制;进度 §6.8/§6.9 五/六/九/十四;IDF v5.5.4 源码 cache_utils.c/esp_flash_api.c/esp_cache_utils.c 行号存档 |

---

## 2. LVGL 9.5 集成坑全表（29 条,项目内权威版本）

改 LVGL 移植层/深度集成前必读；每条都经源码或真机实证：

1. **indev 自动旋转**：`lv_indev.c` indev_pointer_proc 自动调 `lv_display_rotate_point` 转 read_cb 的点 → read_cb 必须给**物理面板坐标**（本项目 `ph=(ty, 639-tx)`），手动映射会二次旋转
2. **DIRECT 缓冲同步**：双缓冲下 LVGL 在两块间 memcpy 上帧脏区（sync_areas）——flush 里 in-place 改渲染缓冲会污染后续帧 → 交换必须在独立缓冲（tile 旋转已遵循）
3. **屏上 perf monitor**（CONFIG_LV_USE_PERF_MONITOR）自我维持刷新循环——静态页+全帧刷架构下的空载刷新源,已关；性能观测用串口 flush perf
4. **事件不自动冒泡**：LV_EVENT_PRESSED 只发 hit-test 对象 → 需 `LV_OBJ_FLAG_EVENT_BUBBLE`；GESTURE 同理——全局手势统一走 **indev 级事件**最干净
5. **screen 默认可滚动**：手指微动触发回弹动画 → 静态页必须 clear SCROLLABLE
6. **结构体 9.5 私有化**：`lv_event_t`/`lv_indev_t` 不透明——`e->code`/`indev->pointer.*` 编译报 incomplete type；用公开 API（lv_event_get_code/lv_indev_get_point/lv_indev_get_gesture_dir）,拿不到的（按下起点）订阅 indev 级 PRESSED 事件自记
7. **`LV_SCREEN_LOAD_ANIM_MOVE_LEFT` 语义**（lv_display.c 源码）：新屏 x 从 +W→0（从右滑入）——左滑→下一页用 MOVE_LEFT;枚举前缀 `LV_SCREEN_LOAD_ANIM_*`
8. **滚动控件优先于手势**：`indev_gesture()` 遇 scroll_obj 直接 return——"滑动控件不吃切页手势"天然保证；列表配 `set_scroll_dir(cont, LV_DIR_VER)` 锁向
9. **lv_font_conv 三坑**：--symbols 传半角丢字符（用 --range 0x20-0x7E）;数字字体要含空格;LV_SYMBOL 要合并 FontAwesome
10. **双缓冲 sync_areas 漏拷**：特定脏区组合漏拷→陈旧像素闪旧画面（曾误判渲染/transition/前缀问题绕三圈）——flush 同步等 DMA 的架构直接**单缓冲**零成本根治
11. **canvas RGB565 位域**：网页色直接截断成 uint16 会错色（0x080A0E→深蓝;白色碰巧正确掩盖）——`(r>>3)<<11|(g>>2)<<5|(b>>3)`
12. **lv_refr_now 上下文限制**：仅 LVGL 任务可调,esp_event 任务调用会复位；跨任务更新=持锁改对象+invalidate
13. **label transform_scale 走图层渲染**：每帧 malloc 大缓冲,LVGL 占满 core0 饿死 IDLE0 看门狗——放大文字用自定义字体文件
14. **GESTURE 判定与低频报点兼容**：累计位移>gesture_min_distance 触发（LVGL 默认 50px,本项目 bsp 设 30px,2026-11-21）,单点大位移反而易命中——但报点间隔>去抖窗口时一滑拆多手势,手势层加冷却
15. **主题 transition（80ms）**：按钮状态渐变本身无害——按键闪先查 buffer 层（sync 漏拷曾伪装成 transition 问题）
16. **单缓冲 DIRECT 下 screen 动画的 invalidate 唤不醒渲染**（2026-11-21 破案,半下午）：触摸切页 0 帧动画,但无触摸的程序切页正常、与其他动画(页点淡入)并发时正常——**screen anim 自身的 invalidate 无法唤醒 refr,普通 anim 的可以**。修复=动画期间 33ms"渲染心跳"(立即首拍+周期 invalidate 两屏+自停);**心跳只可踢 1~2 屏**——首版踢 3 屏全屏把 LVGL 任务打爆、触摸饿死。定位手段：①程序化复现(定时自动切页,剥离触摸变量) ②LVGL 动画生命周期打点(scr_load_anim/anim_completed 的 printf) ③用户观察是重要线索但需日志校准(时间窗口错位曾致两轮空采集)
17. **lv_timer_t 也是私有结构**（user_data 不可直接访问）——计数用文件级变量;同族:lv_event_t/lv_indev_t(教训 6)
18. **颜色格式开关按工程实需裁剪（2026-12-01 实测）**：LVGL 默认 11 个 `LV_DRAW_SW_SUPPORT_*` 全开,本工程只用 RGB565——关 7 个（保留 RGB565/ARGB8888/RGB565A8/A8）IRAM 省 86.5KB、上板实测内部堆 +95.1KB;隐式依赖**运行期**才报 unsupported color format（编译期查不出）,关格式后验收须全页+动画目视;纪律:引入新素材类型（32bit 图/网络图片直显等）时同步检查对应格式开关,单开一个仅几 KB——已注在 sdkconfig.defaults 注释
19. **indev 级 GESTURE 的 param 不是按下对象（2026-12-03 真机,诊断日志实证）**：LVGL 9 给一切带父对象的对象默认置 `LV_OBJ_FLAG_GESTURE_BUBBLE`（lv_obj.c 构造函数）,`indev_gesture`（lv_indev.c）沿父链冒到 screen 才 `lv_indev_send_event`,param 恒为 screen——判"手势起于谁"用 `lv_indev_get_active_obj()`。第 4 条"GESTURE 走 indev 级最干净"仍对,目标判定按本条
20. **无 `PRESS_LOCK` 的对象每次读点都重新查找**（lv_indev.c `indev_proc_press`：`scroll_obj==NULL && !PRESS_LOCK` → `pointer_search_obj`）:手指滑出薄控件 → 按下对象变成底下的容器,原控件收 `PRESS_LOST` 停止跟随;拖动归属控件必须 `PRESS_LOCK`（`ui_gesture_owner_mark()` 已封装,§1a 红线）
21. **滚轮高度按"调用当时"的字体算**：`lv_roller_set_visible_row_count()` 用当时的 `text_font`/`line_space`/`border` 算高——先算高度后换字体必然装不下;默认主题还给滚轮套 `card`（阴影/行距 6/内边距 10）,塞小面板要显式压掉并用 `lv_obj_set_height` 直接给高
22. **UTF-8 字串缓冲按字节数算**："时"等 CJK 在 UTF-8 是 3 字节,`sprintf` 拼选项表按"字符数×常数"分配静态缓冲会溢出踩 .bss（2026-12-03 点面板即死机）;固定选项写字串常量,运行时拼按 `strlen` 实测上限分配
23. **按下对象查找的层序与"吃触摸"**（lv_indev.c `pointer_search_obj`/`lv_indev_search_obj`,lv_obj_pos.c `lv_obj_hit_test`）:sys 层 → top 层 → 屏幕,首命中即停（屏幕只在 top 层全未命中时才被查）;子对象倒序、先查孩子再查自己;命中条件=CLICKABLE 且点在范围;HIDDEN 直接跳过。全屏遮挡层"可点击+无回调"即可吃掉对象级触摸,建在全局提示之前则提示在其上;**但 indev 级事件（GESTURE 等）不经此查找,遮挡层挡不住手势**——须走拖动归属契约（§1a,#64）
24. **LVGL 内存不足的表现是卡死不是重启**（2026-12-04 真机,U8 键盘页）：`lv_malloc` 返回 NULL → `LV_ASSERT_NULL` → 默认 `LV_ASSERT_HANDLER=while(1)`（lv_mem.c/`lv_conf_internal.h`）,LVGL 任务原地自旋 → 5s 后任务看门狗报 IDLE0 饿死（只打印不复位）。对象吃的是 LVGL 内置池不是系统堆（现已迁 PSRAM,#65）;"LVGL 任务饿死 IDLE0"先查 `lv_mem_monitor().free_size`。**2026-12-07 起断言处理改 `abort()`**（`bsp_common/ll_lvgl_assert.h`,顶层 CMake 全局 `-include`;Kconfig 只有 `LV_ASSERT_HANDLER_INCLUDE` 没有处理函数本体）,内存不足=打印回溯后复位,不再卡死
25. **自定义分配器要实现的符号比文档多**：`LV_USE_STDLIB_MALLOC=LV_STDLIB_CUSTOM` 时除 `lv_malloc_core/lv_realloc_core/lv_free_core/lv_mem_monitor_core/lv_mem_test_core` 外还要 `lv_mem_init/lv_mem_deinit`（定义在 builtin 文件,`lv_init` 引用）;实现文件所在组件若排 lvgl 之前,须 `-u lv_mem_init` 强制链接
26. **`lv_txt_get_width` 不存在**：9.5 的 `lv_api_map_v8.h` 把它映射到不存在的 `lv_text_get_width`,编译报 implicit declaration;算文本宽度用 `lv_text_get_size(lv_point_t*, text, font, letter_space, line_space, max_width, flag)` 取 `.x`
27. **字体 cmap 稀疏表存的是偏移不是码位**：`unicode_list_N[]` 的值要加该段 `range_start` 才是码位;查字形用 `tools/fonts/symbol_check.py`
28. **大号数字冒号闪烁必须拆定宽盒**（2026-12-07 夜间页,#74）：Noto 数字表格等宽,但冒号 adv ≠ 空格 adv（160px:44.5 vs 35.8）,单 label 居中时文本宽度每秒变 9px → 整串左右抖。做法:时/冒号/分三个定宽 label（盒宽 ≥ 各自文本宽）,时右对齐、冒号居中、分左对齐,三盒关于中线对称;每秒只 `lv_label_set_text` 冒号,时/分按分钟。`lv_label` 固定宽度 + `LV_TEXT_ALIGN_*` 对单行文本有效
29. **label 可部分越出父对象；几何居中 ≠ 视觉居中**（2026-12-07,#75）：`lv_obj_set_y` 为负时对象按父区域裁剪,墨迹在父内即可正常绘制（夜间页冒号盒顶 y=−7）。Noto 冒号按正文排（墨迹 −2~85,数字 −2~120）,在大数字里偏低 18px,要单独抬到与数字墨迹中心齐平;位置类参数以真机目视为准,用户说"再上一点"就按固定步长（7px）调

---

*维护记录：2026-11-20 建立（汇总进度 §6 档案+tools/fonts+私有记忆中仅存于 AI 侧的 LVGL 条目）。*
