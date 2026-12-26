# -*- coding: utf-8 -*-
"""生成 GB2312 全字库字符表（一级 3755 字 + 二级 3008 字，区位 16~87 区）+ UI 常用符号。
输出:gb2312_all.txt（本脚本所在目录;一行,lv_font_conv --symbols 直接喂,gen_fonts.sh 在当前目录读它）。

2026-12-26 之前只收一级字（16~55 区,3755 字）,文件名 gb2312_level1.txt;网页上加的地名里带二级字
（衢州、漯河、亳州这类）会在板上画成方框——用户 2026-12-26 定扩,两个中文字库都补到全集。"""

chars = []
for qu in range(0xB0, 0xF8):          # 0xB0~0xF7 = 区 16~87（一级 16~55、二级 56~87）
    for wei in range(0xA1, 0xFF):     # 位 1~94（0xA1~0xFE）
        try:
            chars.append(bytes([qu, wei]).decode('gb2312'))
        except UnicodeDecodeError:
            pass

# UI 常用中文标点/符号（GB2312 一级不含全角数字/部分标点,补齐）
extras = "，。、：；！？（）【】《》·—…“”‘’％℃°+-×÷＝/:.0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz "
chars += [c for c in extras if c not in chars]

text = ''.join(chars)
# 写到本脚本所在的目录——gen_fonts.sh 就在当前目录读它。原来写死到用户临时目录（C 盘）,
# 换台机器或 C 盘满了照 README 做就会报"文件不存在"（2026-12-23 改）
import os
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'gb2312_all.txt')
with open(out, 'w', encoding='utf-8') as f:
    f.write(text)
cjk = len([c for c in chars if 0x4E00 <= ord(c) <= 0x9FFF])
print(f"total {len(chars)} chars, gb2312 hanzi={cjk} -> {out}")
