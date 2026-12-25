# -*- coding: utf-8 -*-
"""从字库 C 文件里把"板子上画得出来的字"抽出来,写成 reference/gb2312_level1.txt（2026-12-25）。

用法（在仓库根目录跑）:
    python 设计/xueding-screen-script/scripts/gen_glyph_list.py

读 components/app_ui/fonts/font_noto_sc_24.c（16px 那份应与之同集,会顺手核对）的 cmap 表:
FORMAT0_TINY 的连续段和 SPARSE_TINY 的偏移表（偏移要加 range_start,见 tools/fonts/README.md 的坑 ⑧）。
换字库（tools/fonts/gen_fonts.sh 重跑）之后要重新跑一遍这个脚本,不然 xueding.py glyphs 查的是旧表。"""
import os, re, sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..')
FONT24 = os.path.join(ROOT, 'components', 'app_ui', 'fonts', 'font_noto_sc_24.c')
FONT16 = os.path.join(ROOT, 'components', 'app_ui', 'fonts', 'font_noto_sc_16.c')
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'reference', 'gb2312_level1.txt')


def parse_cmaps(path):
    src = open(path, encoding='utf-8', errors='replace').read()
    lists = {}
    for m in re.finditer(r'static const uint16_t (unicode_list_\d+)\[\] = \{([^}]*)\}', src, re.S):
        lists[m.group(1)] = [int(x, 0) for x in re.findall(r'0x[0-9A-Fa-f]+|\b\d+\b', m.group(2))]
    cps = set()
    n = 0
    # 一段 cmap:从 .range_start 到 .type;FORMAT0 是连续段（range_length 是码位个数）,
    # SPARSE 的 range_length 只是跨度,真正的码位 = range_start + unicode_list 里的偏移
    for m in re.finditer(r'\.range_start = (\d+), \.range_length = (\d+), \.glyph_id_start = \d+,(.*?)\.type = LV_FONT_FMT_TXT_CMAP_(\w+)', src, re.S):
        start, length, body, kind = int(m.group(1)), int(m.group(2)), m.group(3), m.group(4)
        n += 1
        if kind.startswith('FORMAT0'):
            cps.update(range(start, start + length))
        else:
            lm = re.search(r'\.unicode_list = (unicode_list_\d+),.*?\.list_length = (\d+)', body, re.S)
            lst = lists[lm.group(1)]
            cps.update(start + v for v in lst[:int(lm.group(2))])
    return cps, n


def main():
    if not os.path.exists(FONT24):
        sys.exit('font file not found: ' + FONT24)
    cps, n = parse_cmaps(FONT24)
    cjk = sorted(c for c in cps if c >= 0x2E80)
    other = sorted(c for c in cps if c < 0x2E80)
    same = ''
    if os.path.exists(FONT16):
        cps16, _ = parse_cmaps(FONT16)
        same = '（16px 字库同集,已核对）' if cps16 == cps else '\n# 警告:16px 字库与 24px 的字符集不一致,以 24px 为准!'
    lines = [
        '# 板上字库里有的全部字符（ui.label 的 font 16 / 24;2026-12-25 由 scripts/gen_glyph_list.py',
        '#   从 components/app_ui/fonts/font_noto_sc_24.c 的 cmap 抽出,共 %d 个码位:%d 个 ASCII / 符号 + %d 个汉字%s'
        % (len(cps), len(other), len(cjk), same),
        '# 汉字 = GB2312 一级 3755 字 + 少量补进来的;二级字、生僻字、emoji 不在里面——用了会画成方框。',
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
    open(OUT, 'w', encoding='utf-8', newline='\n').write('\n'.join(lines) + '\n')
    print('%d code points (%d ascii/symbol, %d cjk), %d cmaps -> %s' % (len(cps), len(other), len(cjk), n, OUT))


if __name__ == '__main__':
    main()
