# -*- coding: utf-8 -*-
"""列出 noto_sans_sc 字体实际包含的 LVGL 符号。
码位表用 glyph_preview.parse() 的通用 cmap 解析——不在这里自己写死段数（2026-12-26 改:以前写死"4 段 + 两个稀疏表
的起始码位 176 / 36148",字库扩到 GB2312 全集后 cmap 有 38 段,写死的那套整个失效,把 61 个图标全报成了不存在）。
用法: python tools/fonts/symbol_check.py [16|24]"""
import os, re, sys, glob

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from glyph_preview import parse   # 同目录:字体 C 文件的 cmap / 字形解析都在它里面

ROOT = os.path.join(HERE, '..', '..')
size = sys.argv[1] if len(sys.argv) > 1 else '16'
font = os.path.join(ROOT, 'components', 'app_ui', 'fonts', f'font_noto_sc_{size}.c')
hdr = glob.glob(os.path.join(ROOT, 'managed_components', 'lvgl__lvgl', 'src', 'font', 'lv_symbol_def.h'))[0]

cps = set(parse(font)[2].keys())

syms = re.findall(r'#define (LV_SYMBOL_[A-Z_0-9]+)[^/]*?/\*(\d+), 0x([0-9A-F]+)\*/', open(hdr, encoding='utf-8').read())
have = sorted(n.replace('LV_SYMBOL_', '') for n, d, h in syms if int(d) in cps)
miss = sorted(n.replace('LV_SYMBOL_', '') for n, d, h in syms if int(d) not in cps)
print(f'{size}px HAVE:', ' '.join(have))
print(f'{size}px MISS:', ' '.join(miss))
for c, label in [(0x2026, 'ellipsis'), (0x00B7, 'middot'), (0x2192, 'arrow-right'), (0xF023, 'fa-lock')]:
    print(f'{label}: {"yes" if c in cps else "no"}')
