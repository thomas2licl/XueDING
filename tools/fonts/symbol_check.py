"""列出 noto_sans_sc 字体实际包含的 LVGL 符号。
字体 cmap 分 4 段:ASCII 32.. / 176.. 稀疏表 unicode_list_1 / 36129.. 连续 17 个 / 36148.. 稀疏表 unicode_list_3。
稀疏表里存的是相对 range_start 的偏移,不是码位（2026-12-04 曾把它当码位,误判 LEFT 不存在）。
用法: python tools/fonts/symbol_check.py [16|24]"""
import re, os, sys, glob

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
size = sys.argv[1] if len(sys.argv) > 1 else '16'
font = os.path.join(ROOT, 'components', 'app_ui', 'fonts', f'font_noto_sc_{size}.c')
hdr = glob.glob(os.path.join(ROOT, 'managed_components', 'lvgl__lvgl', 'src', 'font', 'lv_symbol_def.h'))[0]

src = open(font, encoding='utf-8', errors='ignore').read()
cps = set()
for list_name, base in (('unicode_list_1', 176), ('unicode_list_3', 36148)):
    m = re.search(list_name + r'\[\] = \{(.*?)\};', src, re.S)
    if m:
        cps.update(int(x, 16) + base for x in re.findall(r'0x[0-9a-fA-F]+', m.group(1)))

syms = re.findall(r'#define (LV_SYMBOL_[A-Z_0-9]+)[^/]*?/\*(\d+), 0x([0-9A-F]+)\*/', open(hdr, encoding='utf-8').read())
have = sorted(n.replace('LV_SYMBOL_', '') for n, d, h in syms if int(d) in cps)
miss = sorted(n.replace('LV_SYMBOL_', '') for n, d, h in syms if int(d) not in cps)
print(f'{size}px HAVE:', ' '.join(have))
print(f'{size}px MISS:', ' '.join(miss))
for c, label in [(0x2026, 'ellipsis'), (0x00B7, 'middot'), (0x2192, 'arrow-right'), (0xF023, 'fa-lock')]:
    print(f'{label}: {"yes" if c in cps else "no"}')
