# 中文字体再生成（U2,2026-11-19）

产出：`components/app_ui/fonts/` 下七个 LVGL 字体 C 文件。
**字体源文件（NotoSansSC-Regular.otf,8.3MB）不入库**——OFL 许可可自由分发,但为控仓库体积;
再生成时重新下载（URL 见 gen_fonts.sh）。

| 文件 | 规格 | 用途 |
|---|---|---|
| font_noto_sc_16.c | 16px/bpp4/GB2312 全集 6763 字（一级 3755 + 二级 3008;2026-12-26 扩,以前只有一级）+95 个 ASCII + 17 个常用符号 + 60 个 LVGL 图标（另有 9 个全角标点落在 0xE000 以上）,共 6944 个码位 | 辅助文字（后续页面） |
| font_noto_sc_24.c | 24px/bpp4/同上 | 页面标题/正文（图标+中文单 label 混排 ✓） |
| font_noto_num_64.c | 64px/bpp4/空格+0-9 : % - + | 主页时间大数字（**数字等宽 adv_w=568,时间跳动不抖**） |
| font_icon_16.c / font_icon_24.c / font_icon_48.c | 16 / 24 / 48px,bpp4,FontAwesome 5 的天气类 26 个字形（2026-12-23） | **单色图标,给 JS 的 `ui.icon` 用**（天气页）;名字表在 `components/app_js/app_js_ui.c` 的 `k_icons`,码位表在 gen_fonts.sh 末尾。要加减图标:改码位表重生成三个文件,并同步那两处名字表（`tools/ui_preview/page_preview.js` 里还有一份） |
| font_noto_num_160.c | 160px/bpp4/空格+0-9 : | 夜间层时间（U12,2026-12-07）：行高 122、数字墨迹 ~75×120,在 172 高的屏上居中占 70%;数字等宽 adv 1421,冒号 adv 712、空格 573——冒号闪烁必须放在**定宽盒里居中**,时/分各占一个定宽盒,否则会抖。先做过 192px 版（行高 146、占屏高 84%）,用户看真机"太大不协调"改成 160,192 文件不入库 |

**坑位记录（2026-11-19 真机）**：①64px 字体缺空格 → 冒号闪烁（':'↔' '）时缺字方框——数字字体也要含空格;②**半角 ASCII 经 --symbols 传参实测会丢字符**（':' '/' 缺失 → 闹钟时间 "13:00" 冒号方框）——半角一律走 `--range 0x20-0x7E`;③LV_SYMBOL 图标不在中文字库 → 已把 FontAwesome（managed_components 自带 woff）按 lv_symbol_def.h 全部 60 个码位合并进 16/24px;④**生成的 C 文件默认 `#include "lvgl/lvgl.h"`**（组件式工程无此路径）→ 组件 CMakeLists 加 `target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)`（app_ui 已配,新增字号沿用即可）。⑨**单份字库的位图不能超过 1MB**（2026-12-26）：`LV_FONT_FMT_TXT_LARGE` 不开时每个字形的描述里 `bitmap_index` 只有 20 位（`lv_font_fmt_txt.h`）,24 号字库扩到 GB2312 全集后位图是 1,820,857 字节,lv_font_conv 生成的 C 文件末尾直接 `#error "Too large font or glyphs …"`,编译不过 → `sdkconfig.defaults` 里开了 `CONFIG_LV_FONT_FMT_TXT_LARGE=y`;代价是每个字形的描述从 8 字节变 16 字节（const,只占 flash）:两个中文字库各约 +55KB,几个小字库忽略不计。⑩**解析这些 C 文件的工具要认两种数**：`unicode_list` 是 16 进制,`glyph_id_ofs_list`（uint8_t）是 10 进制;全集以后还多了带空洞的 `FORMAT0_FULL` 段（偏移表里不在首位的 0 = 这个码位没有）——`glyph_preview.py`、`tools/ui_preview/page_preview.js`、skill 的 `scripts/gen_glyph_list.py` 都按 LVGL 的 `get_glyph_dsc_id` 改过（2026-12-26）,以前只认 16 进制、把 FORMAT0 全当连续段;`tools/fonts/symbol_check.py` 当时漏改了——它写死"cmap 4 段 + 起始码位 176 / 36148",字库扩到全集后 61 个图标全报不存在,2026-12-26 收工审计才发现,现在改成 import `glyph_preview.parse()`。

**做图标字库时的坑（2026-12-23,PROJECT_MEMORY #118 / #119 / #120）**：⑤LVGL 自带的 `FontAwesome5-Solid+Brands+Regular.woff` **文件名是 woff、内容是未压缩的 TrueType**,而且只是 FA5 Free 的子集（1413 个码位,`cloud-moon` f6c1 就没有）;⑥码位不能凭记忆——生成后用 `glyph_preview.py` 画出来**逐个看图**核对,再写名字表;⑦**字宽按整像素走**:LVGL 取 `(adv_w + 8) >> 4`（`lv_font_fmt_txt.c`）,64px 数字 568 → 36px 而不是 35.5,16px 的度号 5.9 → 6、空格 3.6 → 4——排版算宽度要用取整后的数（表在 `设计/JS运行时与脚本接口.md` §4）;⑧自己写这些 C 文件的解析器时,字形表数组的第一项是 `id = 0 reserved`,**下标就是字形号**,别再垫位。

flash 占用（`xtensa-esp32s3-elf-size` 量目标文件 rodata）：2026-12-07 那版 sc_16 490KB + sc_24 1,038KB + num_64 9.6KB + num_160 44.7KB ≈ 1.55MB,2026-12-23 加图标字库 icon_16 3.7KB + icon_24 7.8KB + icon_48 29.4KB ≈ 40.9KB;**2026-12-26 两个中文字库扩到 GB2312 全集后（同日全量干净构建实测）:sc_16 945,563 B + sc_24 1,949,958 B + num_64 9,926 B + num_160 45,905 B + icon_16 3,937 B + icon_24 7,977 B + icon_48 29,663 B = 2,992,929 B（约 2.85MB）**;固件 bin 4,104,672 → 5,438,688 B,factory 8MB 分区还剩 35%（`LV_FONT_FMT_TXT_LARGE` 开了以后小字库的字形描述也各长了几十到一百来字节）（字库扩完那次的构建;2026-12-26 晚含主页天气卡和取网页槽位修复的固件是 5,445,584 B——槽位修复第一遍后 5,445,248 B、第二遍又多 336 B,同样余 35%）。

**看字形长什么样（2026-12-23 加）**：`python tools/fonts/glyph_preview.py <font.c> <out.png> U+5929,U+00B0,…` 把指定码位画成一张 PNG（每个字形一格,格子宽 = 步进宽和墨迹宽里较大的那个,横线是基线）,同时打印步进 / 墨迹框 / 偏移;不带码位只列 cmap 分布;码位可以写 `U+5929` / `0x5929` / `5929`。**查某个字在不在字库里也用它**——不在会直接报 `NOT IN FONT`。**脚本 / 界面里写中文文案前先核一遍**:字库是 GB2312 全集（2026-12-26 起;之前只有一级,2026-12-23 天气脚本的"雾凇"就缺"凇",当时改成"冻雾";2026-12-26 扩完后又改回"雾凇"）,GB2312 以外的生僻字、绝大多数繁体字、emoji 会画成缺字方框。挑图标、量字号、核对新字库都用它。

**工具链（2026-12-07 实测）**：本机 Node 不在 PATH,用便携版装在 `tools/fonts/.tools/`（**已 gitignore,不入库**）：`node-v22.14.0-win-x64/`、`node_modules/lv_font_conv`（1.5.3,`npm install lv_font_conv --proxy http://127.0.0.1:7897`）、`NotoSansSC-Regular.otf`（同上代理 GitHub 下载）。生成命令见 gen_fonts.sh 末尾注释（`PATH="$PWD/.tools/node-v22.14.0-win-x64:$PATH" node .tools/node_modules/lv_font_conv/lv_font_conv.js ...`）。换机重建该目录约 5 分钟。

## 再生成步骤（在 `tools/fonts/` 目录执行）

```bash
# 0) 先生成两张字符表——都不入库,gen_fonts.sh 在当前目录读它们
python gen_gb2312.py            # → 本目录的 gb2312_all.txt（GB2312 全集 6763 字+UI 符号;2026-12-26 之前是一级 3755 字、文件名 gb2312_level1.txt;2026-12-23 起写到脚本所在目录,原先写死到用户临时目录）
python extract_symbols.py       # → fa_ranges.txt（从 lv_symbol_def.h 抽全部 LV_SYMBOL 码位）

# 1) 转换（需 Node + npx lv_font_conv;字体源 NotoSansSC-Regular.otf 先放当前目录;图标用 managed_components 里那份 woff）
./gen_fonts.sh
```

变宽需求（新增字号）照 gen_fonts.sh 里 16 / 24 / 64 / 160 那几条命令的模板改 --size/--lv-font-name/-o 即可;
改动字符集（GB2312 之外的生僻字在 gen_gb2312.py 的 extras 里加）重跑;加减图标改 gen_fonts.sh 末尾的码位表重跑循环。

**查某个图标字形在不在字库里**（2026-12-04 加）：`python symbol_check.py [16|24]`——列出 `noto_sans_sc_16/24` 实际包含/缺失的 `LV_SYMBOL_*`,并单列 `…`、`·`、`→`、FontAwesome 锁。不要肉眼 grep 生成文件：cmap 稀疏表 `unicode_list_N[]` 存的是相对 `range_start` 的**偏移**不是码位（曾因此误判 LEFT/RIGHT/BACKSPACE 缺失）。（2026-12-26 这个工具改成用 `glyph_preview.parse()` 的通用 cmap 解析,对扩全集后的字库重新能用;以前它写死段数,见坑 ⑩）现况：只缺 `LV_SYMBOL_BULLET/FILE`（FILE 为什么缺,2026-12-26 收工复核查到:LVGL 的 `lv_symbol_def.h` 里 `LV_SYMBOL_FILE` 那行的注释十六进制写成了 0xF158,字形其实是 0xF15B;`extract_symbols.py` 按注释的十六进制取码位,所以并进字库的是 F158、真正的 FILE 没有——要补得改提取脚本再重生成两个字库,没做）;**没有锁字形、没有"→"**——扫描列表锁图标用 2 个小矩形拼,去向提示用 `LV_SYMBOL_RIGHT`。
