# LocalLife JS 运行时与脚本接口

**版本：** V0.2（V0.2：有网实测后定下 HTTPS 并发上限、运行时自建脚本目录、超限脚本告警；V0.1：2026-12-22 首版，随 `app_js` 正式运行时第一版）
**状态：** 运行时第一版已落地；标"待定"的几条要和用户逐条定，定了再升版。
**关联：** `设计/软件架构设计.md` §3 `app_js`、§5 任务表、§7.2 NVS `js`；`DEVELOPMENT_PROGRESS.md` §6.9 十九（引擎选型实测）；`components/app_js/`（实现）。
**依据：** 引擎经三步验证选定为 `espressif/quickjs-ng` 0.14.0（乐鑫官方的 QuickJS-NG 移植，完整现代 JS）。

---

## 1. 定位与分工

JS 是"业务逻辑的脚本层"，不是第二个系统：

| 层 | 负责 | 语言 |
|---|---|---|
| 取网页、落盘、把界面改动应用到屏幕、系统事件 | C（`app_net` / `app_storage` / LVGL 显示任务（`bsp_lcd`）/ `app_event`） | C |
| 取到数据之后的解析、规则、决定"显示什么" | 脚本 | JS |

脚本通过下面第 4 节的原生接口使用系统能力，**不直接访问文件系统、网络驱动和 LVGL**。

## 2. 线程模型与护栏

| 谁 | 做什么 | 纪律 |
|---|---|---|
| `js` 任务 | 所有 JS 都在这里跑。优先级 1（全系统最低），栈 16KB 在 PSRAM，引擎堆整体在 PSRAM。没事就阻塞在作业队列上 | 栈在 PSRAM → 不得调任何走 flash 驱动的 API；不直接调 LVGL |
| 显示任务（LVGL） | 每 33ms 把 `ui.*` 的操作队列应用掉 | — |
| 取网页任务 | 每次 `net.fetch` 临时起一个（内部 RAM 栈 12KB，优先级 1 与 `js` 任务同级），取完自删 | HTTPS 的连着时占约 47KB 内部 RAM → 同时最多 2 个（§4 `net.fetch`） |
| `sys_evt` / `esp_timer` 任务 | 只往作业队列投一条，把 `js` 任务叫醒 | 不碰引擎 |

护栏（宏写在 `app_js.c` 开头，取网页的几项在 `app_js_net.c`）：

| 护栏 | 值 | 超了会怎样 |
|---|---|---|
| 引擎堆上限 | 256KB（PSRAM） | 脚本收到 out of memory 异常 |
| JS 调用深度上限 | 10KB 栈 | 脚本收到 stack overflow 异常，不会冲破任务栈 |
| 单次脚本 / 回调最长运行 | 1000ms | 被中断，只丢这一次，日志记 script error |
| 回调句柄槽 | 32 | 再申请时抛异常 |
| 定时器 | 12 个 | 同上 |
| 事件订阅 | 12 个 | 同上 |
| 作业队列 | 32 条 | 丢弃并计数，空闲时打一条告警 |
| 同时在途的取网页 | 4 个，其中 HTTPS 最多 2 个 | 脚本收到异常（too many … fetches in flight），请求没发出去 |

为什么优先级必须最低、为什么界面要走队列：PROJECT_MEMORY #101、#102（2026-12-22 上板实测）。

"HTTPS 最多 2 个"是按现在"mbedTLS 的内存放内部 RAM"（IDF 默认配置）定的。把 mbedTLS 内存改道 PSRAM 后可以放宽——排在语音阶段之前试，做法与代价见 `DEVELOPMENT_PROGRESS.md` §6.9 十九末尾。

## 3. 脚本加载与生命周期

- 路径：`/store/js/main.js`（LittleFS，上限 32KB）存在就跑它；否则跑编进固件的 `components/app_js/scripts/main.js`。`/store/js` 目录由运行时开机时建好（`app_storage_dir_create`，已是目录不报错）。板上文件超过 32KB 不跑：打一条告警（too large），退回内嵌脚本。
- 开机后 `app_js_init()` 起 `js` 任务，建引擎、登记原生接口、跑一遍脚本的顶层代码，然后进入事件循环。
- 之后全靠回调：系统事件、定时器、取网页结果。
- 脚本缺失或出错只打日志，不影响开机（实测：脚本在顶层抛异常，日志带文件名和行号，界面 / 联网 / 对时照常）；改脚本要重启才生效（没有热重载）。
- Promise / async-await 可用：每次回调跑完后会把排队的微任务清空。

## 4. 原生接口

### console

| 接口 | 说明 |
|---|---|
| `console.log(a, b, …)`（别名 `print`） | 连成一行打到日志，标签 `app_js`；一行缓冲 160 字节，超长截到 159 字节 |

### sys

| 接口 | 说明 |
|---|---|
| `sys.on(name, cb) → true` | 订阅系统事件（名字见第 5 节）。`cb` 在 `js` 任务里被调。**每个事件只能订一次**：同一个名字再订会抛异常（`already subscribed`），不会两个回调都收到 |
| `sys.setTimeout(cb, ms) → id` | 一次性定时器，10ms ~ 24 小时；`id` 从 1 起 |
| `sys.setInterval(cb, ms) → id` | 周期定时器 |
| `sys.clearTimeout(id)` / `sys.clearInterval(id) → bool` | 两个可以混用 |
| `sys.heapUsed() → number` | 引擎堆已用字节数 |

### net

| 接口 | 说明 |
|---|---|
| `net.state() → 0..5` | 0 未配置 / 1 连接中 / 2 已连接 / 3 无网络 / 4 找不到热点 / 5 密码错误（同 `app_net_state_t`） |
| `net.info() → {state, ssid, rssi, ip}` | 状态快照 |
| `net.fetch(url, cb) → true/false` | 异步 HTTP(S) GET。URL 须以 `http://` 或 `https://` 开头、不超过 239 字节，否则抛异常。没网直接返回 `false`、不发请求。发出去了返回 `true`，取完在 `js` 任务里调 `cb(err, body)`：成功时 `err = null`、`body` 是字符串；失败时 `err` 是错误描述、`body = null`。正文上限 8KB（超出截断）；连接和每次读写各 10 秒超时（不是整次的截止时间，服务器慢慢滴数据时总时长可能超过 10 秒）；同时在途最多 4 个，其中 **HTTPS 最多 2 个**（每个连着时占约 47KB 内部 RAM；第 3 个直接抛异常，请求没发出去）。实测一次 HTTPS 请求 5~7 秒 |

### store

| 接口 | 说明 |
|---|---|
| `store.get(key) → string \| null` | 没有返回 `null`。键名 1~15 字符 |
| `store.set(key, value) → bool` | **异步写**：`true` 只表示已交给 `storage_task` 落盘。值上限 4000 字节；传空串 = 删掉这个键（这一条是同步删，返回的是实际结果） |
| `store.del(key) → bool` | 删除 |

数据在 NVS 命名空间 `js`。只有"显式保存"这一个口子，不做 localStorage 式自动落盘（架构文档 2026-12-02 补注）。

### ui

| 接口 | 说明 |
|---|---|
| `ui.label({x, y, text}) → id` | 在 JS 的容器里建一个 label。最多 24 个，句柄可回收复用。文字超过 47 字节会被截断 |
| `ui.set_text(id, text) → bool` | 改文字（同样超过 47 字节截断） |
| `ui.set_pos(id, x, y) → bool` | 挪位置 |
| `ui.del(id) → bool` | 删掉，句柄作废 |
| `ui.show()` / `ui.hide()` | 显示 / 隐藏 JS 的整块容器 |

- 这些接口**入队即返回**，不等界面；队列满了这次操作丢弃——`ui.label` 抛异常（句柄收回），其余返回 `false`。
- 容器挂在 top layer、开机默认隐藏；不可点、不可滚，显示出来也不挡底下的界面收触摸。
- 坐标系 = 横屏逻辑坐标 640×172。
- V0.1 只有 label，用 LVGL 默认字体（只能显示 ASCII）。

## 5. 事件名与载荷

| 脚本里的名字 | 总线事件 | 回调参数 |
|---|---|---|
| `netState` | `LL_EV_NET_STATE` | 数字，同 `net.state()` |
| `timeSynced` | `LL_EV_TIME_SYNCED` | 无（载荷是结构体，暂不给） |
| `wifiScanDone` | `LL_EV_WIFI_SCAN_DONE` | 数字，扫到的热点数 |
| `alarmFired` | `LL_EV_ALARM_FIRED` | 数字，响的那条闹钟的 ID |
| `alarmChanged` | `LL_EV_ALARM_CHANGED` | 无 |
| `alarmStopped` | `LL_EV_ALARM_STOPPED` | 无 |
| `timerFired` | `LL_EV_TIMER_FIRED` | 数字，这次倒计时的总秒数 |
| `nightMode` | `LL_EV_NIGHT_MODE` | 1 进入 / 0 退出 |
| `nightlightState` | `LL_EV_NIGHTLIGHT_STATE` | 1 开 / 0 关 |
| `orientation` | `LL_EV_ORIENTATION` | 数字，`lv_display_rotation_t` |
| `batteryState` | `LL_EV_BATTERY_STATE` | 无（载荷是结构体，暂不给） |
| `weatherUpdated` | `LL_EV_WEATHER_UPDATED` | 无 |

规则：载荷是 1 / 2 / 4 字节的转成数字；结构体载荷的暂不给参数。

## 6. 脚本写法约束

- 引擎是 QuickJS-NG，完整现代 JS（`let` / `const` / 箭头函数 / 解构 / `class` / `async` 都支持）。
- **不要写死循环**：单次超过 1 秒会被中断。长活拆成定时器或等回调。
- **不要在回调里等界面**：`ui.*` 是入队，改完要下一帧才上屏。
- **不要自己存回调以外的系统资源**：句柄（定时器 id、控件 id）是数字，用完不用管；定时器想提前停用 `clearTimeout`。
- 取网页是异步的：`net.fetch` 返回 `true` 之后才有回调；返回 `false`（没网）时不会有回调，脚本自己决定要不要重试。
- **HTTPS 同时只能有 2 个在途**：第 3 个调用会抛异常（内部 RAM 不够）。要取多个接口，在一个的回调里发下一个，或者用定时器错开。
- 正文按 8192 **字节**截断，但 `body.length` 是字符数——中文多的时候两个数对不上，属正常。
- `Date.now()` 可用：对时之后是真实时间（毫秒），缓存过期之类的判断可以用它。
- 脚本里抛的异常只记日志，不会重启设备；同一处每次触发都会再抛一次，要自己修。Promise / async 里没接住的错误也会记（日志是 `unhandled promise rejection`）。
- 一次性定时器想在回调里"清掉自己再重挂"也可以（常见于防抖、轮询），运行时认得出下标已被新定时器复用。

## 7. 待定（要和用户定）

1. **JS 的界面放哪**：现在是 top layer 上一块默认隐藏的容器（只够做验证）。正式形态是主页卡片的一个槽、一个独立页面，还是别的，要定。
2. **中文字体与控件种类**：字库在 `app_ui` 组件里，`app_js` 现在用不上；要中文和按钮 / 图标等控件时再开接口。
3. **脚本怎么传到板上**：现在改内嵌脚本要重新编译烧录。要不要做一个"电脑传脚本到 `/store/js/main.js`"的小工具。（目录运行时已自动建好，2026-12-22；加载路径已实测可走通，现在缺的只是把文件写进去的办法。）
4. **脚本出错后的策略**：现在只记日志（实测：顶层抛异常不影响开机，但板上的坏脚本每次开机都会再报一次）。要不要"连续出错 N 次停掉脚本"之类的保护。
5. **天气脚本**：数据源（和风 / 高德 / Open-Meteo，见 `设计/天气数据源选型.md`）、刷新节奏、缓存键名。

## 8. 第一版实测（2026-12-22，上板）

| 项 | 数 |
|---|---|
| 固件增量（对比加 JS 之前） | +869KB（QuickJS-NG 约 628KB，其余是 esp_http_client / TLS 与 `app_js` 自身约 241KB）；bin `0x3c7fb0`（HEAD `2f2e2ed` 全量干净构建），分区余 53% |
| 静态内部 RAM | +3.8KB（DIRAM 195,439）；开机内部空闲比 12-14 少约 4.1KB（before-init 183,671 / after-start 155,535；连上网后 got-ip 148,655、最低 144,535）。HEAD `2f2e2ed` 全量干净构建重烧，读数相同 |
| 引擎堆（PSRAM） | 默认脚本空闲时约 77KB / 1,112 块 |
| 自检（没网） | 临时脚本 8 项全过：存储读空键与异步写后读回、没网时 `net.fetch` 返回 false、坏 URL 抛异常、`ui.label` / `ui.show`、`setTimeout`、`setInterval`、Promise 微任务 |
| 界面 | 自检每秒改 3 个 label 期间 flush perf 仍 avg 40 / max 42ms |
| HTTPS 取 JSON（Open-Meteo，有网实测） | 成功，正文 419 B，一次 5~7 秒；两个同时在途也都成功 |
| 内部 RAM（连上网后空闲约 155KB） | 一个 HTTPS 连着时占约 47KB，两个同时剩 60~65KB，纯 HTTP 每个约 15KB；全部结束后回到 155KB，没漏 |
| 并发上限 | 第 3 个 HTTPS、第 5 个请求都被拒并抛异常；4 个慢请求同时在途 10 秒，JS 的 1 秒定时器没断 |
| 其它情形 | 大页面按 8192 字节截断；404 → `http 404`；明文 HTTP 可用（`http://www.baidu.com/` → 200）；域名不存在 → `request failed (ESP_ERR_HTTP_CONNECT)`；连不上 → 10 秒超时 |
| 板上脚本 | 超限 33,002 B → 告警 + 退回内嵌；正常 165 B → 改跑它；顶层抛异常只记日志；脚本自删后下次开机回到内嵌 |
| 写脚本文件 | 没取网页时 33KB 一次写入成功（约 0.3 秒，含拼字符串）；两个 HTTPS 在途时同样的写失败（`ESP_ERR_NO_MEM`——写文件是整块先拷进内部 RAM） |

## 9. 变更记录

| 版本 | 日期 | 内容 |
|---|---|---|
| V0.1 | 2026-12-22 | 首版。随 `app_js` 正式运行时第一版：线程模型与护栏、脚本加载、`console` / `sys` / `net` / `store` / `ui` 五组原生接口、事件名表、写法约束、待定清单 |
| V0.2 | 2026-12-22 | 有网实测后：`net.fetch` 加"HTTPS 同时最多 2 个"（§2 / §4）；运行时开机自建 `/store/js`、超限脚本告警退回内嵌（§3）；§6 补三条写法说明；§8 补有网实测与板上脚本加载实测；§7 第 3 / 4 条补实测结论。**同日收工自查补充**（接口有三处小改）：①`alarmFired` / `timerFired` 的载荷是 4 字节整数（闹钟 ID / 倒计时总秒数），原先当成结构体没给脚本，现改成给数字（§5）；②取网页任务优先级从 4 降到 1（§2，与 `js` 任务同级，按"脚本发起的重活不挡别人"的原则；实测对握手期偶发的 44~45ms 单帧改善有限）；③超长 URL 的报错文案改成说"太长"；④同一事件重复订阅不再悄悄顶掉，改成抛异常（§4 `sys.on`）；⑤Promise / async 里没接住的异常现在会记日志（§6）。并补全文档漏写的约束：URL ≤239 字节、label 文字 ≤47 字节、`ui.label` 队列满时抛异常、"10 秒"是单次连接 / 读写的超时、`console.log` 截到 159 字节、传空串是同步删除 |
