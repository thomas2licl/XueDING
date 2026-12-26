# -*- coding: utf-8 -*-
"""从字库 C 文件里把"板子上画得出来的字"抽出来,写成 reference/gb2312_all.txt（2026-12-25;2026-12-26 字库扩到 GB2312 全集后改名）。

用法（在仓库根目录跑）:
    python 设计/xueding-screen-script/scripts/gen_glyph_list.py

读 components/app_ui/fonts/font_noto_sc_24.c（16px 那份应与之同集,会顺手核对）的 cmap 表,
算法照 LVGL 的 get_glyph_dsc_id（lv_font_fmt_txt.c）:FORMAT0_TINY 的连续段、FORMAT0_FULL 的偏移表
（不在首位的 0 = 这个码位没有;偏移表写的是 10 进制）、SPARSE 的偏移表（偏移要加 range_start,见 tools/fonts/README.md 的坑 ⑩ 和末段关于 unicode_list 偏移的说明）。
换字库（tools/fonts/gen_fonts.sh 重跑）之后要重新跑一遍这个脚本,不然 xueding.py glyphs 查的是旧表。"""
import os, re, sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..')
FONT24 = os.path.join(ROOT, 'components', 'app_ui', 'fonts', 'font_noto_sc_24.c')
FONT16 = os.path.join(ROOT, 'components', 'app_ui', 'fonts', 'font_noto_sc_16.c')
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'reference', 'gb2312_all.txt')


def parse_cmaps(path):
    src = open(path, encoding='utf-8', errors='replace').read()
    lists = {}
    for m in re.finditer(r'static const uint(?:8|16)_t ((?:unicode|glyph_id_ofs)_list_\d+)\[\] = \{([^}]*)\}', src, re.S):
        lists[m.group(1)] = [int(x, 0) for x in re.findall(r'0x[0-9A-Fa-f]+|\b\d+\b', m.group(2))]
    cps = set()
    n = 0
    # 一段 cmap:从 .range_start 到 .type。FORMAT0_TINY 是连续段（range_length 是码位个数）;
    # FORMAT0_FULL 也是连续段但有空洞（偏移表里不在首位的 0 = 没有）;SPARSE 的 range_length 只是跨度,
    # 真正的码位 = range_start + unicode_list 里的偏移
    for m in re.finditer(r'\.range_start = (\d+), \.range_length = (\d+), \.glyph_id_start = \d+,(.*?)\.type = LV_FONT_FMT_TXT_CMAP_(\w+)', src, re.S):
        start, length, body, kind = int(m.group(1)), int(m.group(2)), m.group(3), m.group(4)
        n += 1
        if kind == 'FORMAT0_TINY':
            cps.update(range(start, start + length))
        elif kind == 'FORMAT0_FULL':
            gm = re.search(r'\.glyph_id_ofs_list = (glyph_id_ofs_list_\d+),', body)
            offs = lists[gm.group(1)]
            cps.update(start + i for i, g in enumerate(offs[:length]) if i == 0 or g != 0)
        else:
            lm = re.search(r'\.unicode_list = (unicode_list_\d+),.*?\.list_length = (\d+)', body, re.S)
            lst = lists[lm.group(1)]
            cps.update(start + v for v in lst[:int(lm.group(2))])
    return cps, n


def main():
    if not os.path.exists(FONT24):
        sys.exit('font file not found: ' + FONT24)
    cps, n = parse_cmaps(FONT24)
    cjk = sorted(c for c in cps if 0x4E00 <= c <= 0x9FFF)
    icons = sorted(c for c in cps if c >= 0xE000)      # 码位 ≥ 0xE000 的字形:LVGL 内置的 FontAwesome 单色图标 + 落在 0xFFxx 的全角标点
    n_icon = sum(1 for c in icons if c < 0xFF00)
    n_fw = len(icons) - n_icon
    other = sorted(c for c in cps if c < 0x4E00)
    same = ''
    if os.path.exists(FONT16):
        cps16, _ = parse_cmaps(FONT16)
        same = '（16px 字库同集,已核对）' if cps16 == cps else '\n# 警告:16px 字库与 24px 的字符集不一致,以 24px 为准!'
    lines = [
        '# 板上字库里有的全部字符（ui.label 的 font 16 / 24;由 scripts/gen_glyph_list.py',
        '#   从 components/app_ui/fonts/font_noto_sc_24.c 的 cmap 抽出,共 %d 个码位:%d 个 ASCII / 符号 + %d 个汉字 + %d 个 ≥0xE000 的字形（%d 个 LVGL 图标 + %d 个全角标点）%s'
        % (len(cps), len(other), len(cjk), len(icons), n_icon, n_fw, same),
        '# 汉字 = GB2312 全集 6763 字（一级 3755 + 二级 3008;2026-12-26 扩的,以前只有一级）。',
        '# GB2312 以外的生僻字、绝大多数繁体字（GB2312 收了乾 / 於 / 後 这类少量传统字形）、emoji 不在里面——用了会画成方框。',
        '# 64px 字号只有 数字 空格 : % - +,不在这张表里。',
        '# xueding.py glyphs 读的就是这个文件:非 # 开头的行里的字符都算"有"。',
        '#',
        '# ---- ASCII / 符号（%d 个）----' % len(other),
        ''.join(chr(c) for c in other if not chr(c).isspace()),
        '# 空格 U+0020 也有',
        '#',
        '# ---- 汉字（%d 个,一行 100 个）----' % len(cjk),
    ]
    for i in range(0, len(cjk), 100):
        lines.append(''.join(chr(c) for c in cjk[i:i + 100]))
    lines += [
        '#',
        '# ---- 码位 ≥ 0xE000 的字形（%d 个:%d 个 LVGL 内置的 FontAwesome 单色图标 + %d 个全角标点）---- ui.icon 用的是另一套专用图标字库,这里的图标别往文字里写,全角标点可以'
        % (len(icons), n_icon, n_fw),
        ''.join(chr(c) for c in icons),
    ]
    open(OUT, 'w', encoding='utf-8', newline='\n').write('\n'.join(lines) + '\n')
    print('%d code points (%d ascii/symbol, %d cjk, %d icons), %d cmaps -> %s'
          % (len(cps), len(other), len(cjk), len(icons), n, OUT))


if __name__ == '__main__':
    main()
