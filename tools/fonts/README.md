# 中文字体再生成（U2,2026-11-19）

产出：`components/app_ui/fonts/` 下三个 LVGL 字体 C 文件。
**字体源文件（NotoSansSC-Regular.otf,8.3MB）不入库**——OFL 许可可自由分发,但为控仓库体积;
再生成时重新下载（URL 见 gen_fonts.sh）。

| 文件 | 规格 | 用途 |
|---|---|---|
| font_noto_sc_16.c | 16px/bpp4/GB2312 一级 3755 字+94 符号+60 个 LVGL 图标 | 辅助文字（后续页面） |
| font_noto_sc_24.c | 24px/bpp4/同上 | 页面标题/正文（图标+中文单 label 混排 ✓） |
| font_noto_num_64.c | 64px/bpp4/空格+0-9 : % - + | 主页时间大数字（**数字等宽 adv_w=568,时间跳动不抖**） |
| font_noto_num_160.c | 160px/bpp4/空格+0-9 : | 夜间层时间（U12,2026-12-07）：行高 122、数字墨迹 ~75×120,在 172 高的屏上居中占 70%;数字等宽 adv 1421,冒号 adv 712、空格 573——冒号闪烁必须放在**定宽盒里居中**,时/分各占一个定宽盒,否则会抖。先做过 192px 版（行高 146、占屏高 84%）,用户看真机"太大不协调"改成 160,192 文件不入库 |

**坑位记录（2026-11-19 真机）**：①64px 字体缺空格 → 冒号闪烁（':'↔' '）时缺字方框——数字字体也要含空格;②**半角 ASCII 经 --symbols 传参实测会丢字符**（':' '/' 缺失 → 闹钟时间 "13:00" 冒号方框）——半角一律走 `--range 0x20-0x7E`;③LV_SYMBOL 图标不在中文字库 → 已把 FontAwesome（managed_components 自带 woff）按 lv_symbol_def.h 全部 60 个码位合并进 16/24px;④**生成的 C 文件默认 `#include "lvgl/lvgl.h"`**（组件式工程无此路径）→ 组件 CMakeLists 加 `target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)`（app_ui 已配,新增字号沿用即可）。

flash 占用（2026-12-07 用 `xtensa-esp32s3-elf-size` 量目标文件 rodata,此前"合计 ~2MB"是估高了）：sc_16 490KB + sc_24 1,038KB + num_64 9.6KB + num_160 44.7KB ≈ **1.55MB**（factory 8MB 分区充足;音频扩分区时一并重估）。

**工具链（2026-12-07 实测）**：本机 Node 不在 PATH,用便携版装在 `tools/fonts/.tools/`（**已 gitignore,不入库**）：`node-v22.14.0-win-x64/`、`node_modules/lv_font_conv`（1.5.3,`npm install lv_font_conv --proxy http://127.0.0.1:7897`）、`NotoSansSC-Regular.otf`（同上代理 GitHub 下载）。生成命令见 gen_fonts.sh 末尾注释（`PATH="$PWD/.tools/node-v22.14.0-win-x64:$PATH" node .tools/node_modules/lv_font_conv/lv_font_conv.js ...`）。换机重建该目录约 5 分钟。

## 再生成步骤

```bash
# 1) 生成 GB2312 一级字符表（3755 字+UI 符号）
python gen_gb2312.py            # → gb2312_level1.txt

# 2) 转换（需 Node + npx lv_font_conv;字体源先放当前目录）
./gen_fonts.sh
```

变宽需求（新增字号）照 gen_fonts.sh 里三条命令的模板改 --size/--lv-font-name 即可;
改动字符集（加二级字库/生僻字）改 gen_gb2312.py 区位范围重跑。

**查某个图标字形在不在字库里**（2026-12-04 加）：`python symbol_check.py [16|24]`——列出 `noto_sans_sc_16/24` 实际包含/缺失的 `LV_SYMBOL_*`,并单列 `…`、`·`、`→`、FontAwesome 锁。不要肉眼 grep 生成文件：cmap 稀疏表 `unicode_list_N[]` 存的是相对 `range_start` 的**偏移**不是码位（曾因此误判 LEFT/RIGHT/BACKSPACE 缺失）。现况：只缺 `LV_SYMBOL_BULLET/FILE`;**没有锁字形、没有"→"**——扫描列表锁图标用 2 个小矩形拼,去向提示用 `LV_SYMBOL_RIGHT`。
