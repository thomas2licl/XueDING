---
name: xueding-screen-script
description: 给 XueDING 桌面终端（微雪 ESP32-S3-Touch-LCD-3.49，640×172 横屏）写一屏自定义界面的 QuickJS 脚本，上传到板子、截图验证画面。用户想要"给板子加一页 / 做一个自定义界面 / 写个脚本显示 XX"时用。
---

# XueDING 自定义界面脚本

板子上有 4 个自定义界面槽位（`custom0~3.js`），每个槽位一屏、一个脚本实例。这个 skill 带着你自己写脚本、传上去、截图看画面，直到用户说可以。设计与接口的全文在仓库 `设计/自定义界面与脚本槽位设计.md` 和 `设计/JS运行时与脚本接口.md`。

**目录**（本文件所在目录 = SKILL_DIR）：

```
SKILL.md                   本文件
reference/device.md        设备与屏幕参数、主题调色板、字号与字宽、版式规矩、参考图说明  ← 写之前读
reference/runtime-api.md   运行时接口（console / sys / net / store / ui）、事件、护栏、写法硬规矩  ← 写之前读
reference/gb2312_all.txt 字库里有的全部字（GB2312 全集 + 符号;xueding.py glyphs 用）
reference/img/             参考图:weather / home / settings（整机风格）, countdown / min（例子）
examples/min.js            最小模板（建控件 + 定时器 + 事件 + 存储 + 取网页）
examples/countdown.js      完整例子（倒数日页）
scripts/xueding.py         state / check / glyphs / upload / on / off / get / delete / shot
scripts/screen_shot.py     截图（xueding.py shot 用它）
scripts/gen_glyph_list.py  字库变了重新生成 gb2312_all.txt
```

## 流程（五步）

**0. 先看板上有什么，再问清三件事**（用户没说就问，别猜）。先 `python scripts/xueding.py state`：每个槽位有没有脚本（只报大小）、开关开着没、在不在跑、有没有出错——**`state` 不报这一页是什么**。有脚本的槽位再 `python scripts/xueding.py get <槽位>` 读回源码看开头的注释（开关开着的顺手 `shot c<槽位>` 看一眼画面），把"每一槽现在是什么页面"列给用户看。然后问清：① 用哪个槽位——优先用没有脚本的；四个都有脚本时**让用户挑覆盖哪个**，别自己定；② 这一屏显示什么（一句话 + 要突出的那个数）；③ 数据从哪来——固定内容 / 取网页（给网址，公开数据、最终地址）/ 读地点库 `locs`。

**1. 读 `reference/device.md` 和 `reference/runtime-api.md`**，再照 `examples/min.js` 的骨架写：开机建好控件，回调里只改。版式照天气页的节奏（顶行 y14 / 视觉中心 y53 / 底行 y126，左边距 14;右边没有贴边的文字——右栏 5 列的中心最右在 x605），颜色只用调色板。**开头写两三行注释**（这一页是什么、哪个槽位、日期、数据从哪来）——板子上只存 `custom<X>.js`、没有名字字段，以后 `get` 回来全靠这几行认。

**2. 本地检查**（Python 3 不用装库；命令在 SKILL_DIR 下跑，或者写 `python <SKILL_DIR>/scripts/xueding.py …` 用绝对路径也行——它按自己所在目录找 `reference/`）：

```
python scripts/xueding.py check <脚本.js>          语法（找得到 node 就 node --check:PATH 里没有就用仓库自带的便携版）
python scripts/xueding.py glyphs <脚本.js>         文案里的字板上画不画得出来（字库是 GB2312 全集,繁体 / 生僻字 / emoji 不行）
```

**3. 上传**（默认 IP 192.168.6.111，密码是固件里的默认值；别的板子加 `--ip` / `--pass`）：

```
python scripts/xueding.py upload <槽位> <脚本.js>   传上去并打开这一槽的开关——马上生效
```

**4. 验证**：

```
python scripts/xueding.py state                     看这一槽的 错误 是不是"无"
python scripts/xueding.py shot <out.png> c<槽位>    截图看画面（看图用 Read 工具）
```

对着图检查：有没有方框字、压没压到页点那一小块（底部正中 y160~163）、文字被屏幕边裁掉没有、灰字看不清没有、数字变了之后单位有没有跟着挪、有没有东西叠在一起。有问题改了重传（开关开着时 upload = 当场换新脚本）。

**5. 收尾**：用户说可以了，把最终脚本留在板上，电脑上留一份到仓库根目录的 `自定义界面/`（板上每个有脚本的槽位一个文件，文件名 `custom<槽位>-<页面>.js`，内容和板上的一致;例：`custom1-year.js`）——这个目录入不入库他说了算;告诉他在设备管理页（`http://<板子 IP>/`）的"自定义界面"里能看到、能关；要拿掉就 `python scripts/xueding.py delete <槽位>`。

## 硬规矩（违反哪一条板子上都会出问题）

1. **开机建好控件，回调里只改**（`ui.set_text` / `set_pos` / `set_color` / `show` / `hide`）。控件上限 48 个。
2. **不写死循环、不写长循环**：单次超 1 秒被中断——顶层被中断 = 整个脚本没起来（页面一片空白 / "脚本出错"）。
3. **别对字符串用 `for...of` / 展开 / `Array.from` / 解构**——板上这版引擎的字符串迭代器不前进，`for (const ch of 'abc')` 是死循环。逐字处理用 `split('')` 或下标循环。数组没问题。
4. **取网页是回调**：`net.fetch(url, cb)` 返回 `false` = 没网、不会有回调，要自己重试；失败退避自己写；地址写最终地址（不跟重定向）；同时最多 8 个；一次 HTTPS 5~7 秒，别几秒一次。
5. **文字只能用字库里有的字**（GB2312 全集 6763 字 + 常用符号；绝大多数繁体字、GB2312 以外的生僻字、emoji = 方框），单个控件 ≤127 字节；`font: 64` 只有数字和 `: % - +`，"天 / ℃"另起 24px 的 label。
6. **画布 640×172，一屏一个视觉中心**，不滚动；底行别压页点；夜间模式盖在上面，脚本不用管。
7. **同一个事件只订一次**；定时器最多 12 个；别在回调里反复建控件。
8. **`Date` 可用**（东八区），但对时之前是 1970——`getFullYear() < 2020` 当"还没对时"处理。
9. **别把密钥写进脚本**（明文存在板上）。
10. 只对自己的板子用；管理密码是固件默认值，可用 `--pass` 换，别把它写进脚本或日志。

## 常见坑

| 现象 | 原因 | 怎么办 |
|---|---|---|
| 页面一片空白，`state` 里错误 `InternalError: interrupted` | 顶层代码跑了超过 1 秒（多半是 `for...of` 字符串死循环，或顶层做了重活） | 查第 3 条；重活挪到定时器 / 回调里 |
| 文字画成方框 | 字库里没这个字 | `xueding.py glyphs` 查，换字 |
| 单位"天"没跟着大数字挪 | 没 `set_pos` | 数字每变一次，单位 x = 大数字 x + 36 × 位数 |
| 取网页一直没结果 | 没网时 `fetch` 返回 `false` 没回调；或地址是 301 | 返回 `false` 的分支要收尾并重试；写最终地址 |
| `ui.label` 抛 `no room` | 控件超过 48 个 | 删掉不用的（`ui.del`），或合并文字 |
| `already subscribed` | 同一个事件订了两次 | 只在顶层订一次 |
| 上传后页面还是旧的 | 实例在等在途的取网页收干净（最多 20 秒） | 等一下再看 `state`；`state` 里 `运行中` = 已换 |
| 截图里有页点 / 夜间时钟 | 不该出现（截图接口会临时藏起来）——真出现了说明是旧固件 | 重传前先 `state` 看固件版本 |

## 页面 id（截图用）

主页 0 / 天气第 k 屏 1+k / 自定义槽位 X → 5+X / 沙漏 9 / 相册 10 / 提醒 11 / 设置 12。到底哪几页排进导航了看 `state` 的 `页面` 一行；`shot` 也认名字 `home` `wx0`~`wx3` `c0`~`c3` `hourglass` `photos` `reminders` `settings`。
