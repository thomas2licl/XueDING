# -*- coding: utf-8 -*-
"""把 lv_font_conv 生成的字体 C 文件里的字形画成 PNG——上板前先在电脑上看一眼。
（2026-12-23 加,做天气图标字库时用来核对"码位对不对、长得像不像"）

用法（任意目录）:
    python tools/fonts/glyph_preview.py <font.c> <out.png> U+F185,U+F186 ...   画这些码位
    python tools/fonts/glyph_preview.py <font.c> <out.png>                      只列 cmap 分布

每个字形一格:格子宽 = 步进宽和墨迹宽里较大的那个（有的字形墨迹比步进还宽）,高 = 行高,画的是 --no-compress 的 4bpp 位图
（连续半字节流,不按行补齐;一个半字节 = 一个像素的透明度）。格内细线是基线。码位不在字库里会报 NOT IN FONT。"""
import re, sys, os, zlib, struct

def parse(path):
    src = open(path, encoding='utf-8', errors='ignore').read()
    def block(name):
        m = re.search(name + r'\[\] = \{(.*?)\};', src, re.S)
        body = re.sub(r'/\*.*?\*/', '', m.group(1), flags=re.S)
        # unicode_list 写的是 16 进制,glyph_id_ofs_list（uint8_t）写的是 10 进制,两种都认
        # （2026-12-26 字库扩到 GB2312 全集后才有带空洞的 FORMAT0_FULL 段,以前没这种数组）
        return [int(x, 16) if x[:2].lower() == '0x' else int(x)
                for x in re.findall(r'0x[0-9a-fA-F]+|\d+', body)]
    bitmap = block('glyph_bitmap')
    dsc = [[int(v) for v in g] for g in re.findall(
        r'\{\.bitmap_index = (\d+), \.adv_w = (\d+), \.box_w = (\d+), \.box_h = (\d+), \.ofs_x = (-?\d+), \.ofs_y = (-?\d+)\}', src)]
    # 字形号的算法照 LVGL 的 get_glyph_dsc_id（lv_font_fmt_txt.c）:*_TINY = 起始号 + 序号,
    # 其余 = 起始号 + 偏移表里的值;FORMAT0_FULL 里不在首位的 0 = 这个码位没有
    cmap = {}
    for start, length, gid_start, ul, gol, list_len, typ in re.findall(
            r'\.range_start = (\d+), \.range_length = (\d+), \.glyph_id_start = (\d+),\s*'
            r'\.unicode_list = (\w+), \.glyph_id_ofs_list = (\w+), \.list_length = (\d+), '
            r'\.type = LV_FONT_FMT_TXT_CMAP_(\w+)', src):
        start, length, gid_start, list_len = int(start), int(length), int(gid_start), int(list_len)
        if typ == 'FORMAT0_TINY':
            for i in range(length):
                cmap[start + i] = gid_start + i
        elif typ == 'FORMAT0_FULL':
            for i, g in enumerate(block(gol)[:length]):
                if i == 0 or g != 0:
                    cmap[start + i] = gid_start + g
        else:
            for i, v in enumerate(block(ul)[:list_len]):
                cmap[v + start] = gid_start + (i if typ == 'SPARSE_TINY' else block(gol)[i])
    def num(field, cast=float):
        m = re.search(r'\.' + field + r' = (\d+)', src)
        return cast(m.group(1)) if m else 0
    bpp = num('bpp', int)
    return bitmap, dsc, cmap, int(num('line_height', int)), int(num('base_line', int)), bpp

# 3×5 点阵,只够写码位标签
MINI = {'0': "111101101101111", '1': "010110010010111", '2': "111001111100111", '3': "111001111001111",
        '4': "101101111001001", '5': "111100111001111", '6': "111100111101111", '7': "111001010010010",
        '8': "111101111101111", '9': "111101111001111", 'A': "111101111101101", 'B': "110101110101110",
        'C': "111100100100111", 'D': "110101101101110", 'E': "111100110100111", 'F': "111100110100100",
        'U': "101101101101111", '+': "000010111010000"}

def write_png(path, w, h, gray):
    raw = b''.join(b'\x00' + bytes(gray[y * w:(y + 1) * w]) for y in range(h))
    def chunk(tag, data):
        return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data) & 0xFFFFFFFF)
    png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 0, 0, 0, 0)) \
        + chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b'')
    open(path, 'wb').write(png)

def main():
    font, out = sys.argv[1], sys.argv[2]
    bitmap, dsc, cmap, line_h, base_line, bpp = parse(font)
    if len(sys.argv) < 4:
        print(f'glyphs {len(dsc) - 1}, codepoints {len(cmap)}, line_height {line_h}, base_line {base_line}, bpp {bpp}')
        for cp, gid in sorted(cmap.items()):
            print(f'  U+{cp:04X} -> id {gid}')
        return
    # 码位写 U+0030、0x30 或 0030 都认
    want = [int(c.strip().upper().lstrip('U+'), 16) for c in sys.argv[3].split(',')]
    scale = max(1, 240 // max(line_h, 1))
    pad, label_h = 8, 8
    cells = []
    for cp in want:
        gid = cmap.get(cp)
        if not gid:
            print(f'U+{cp:04X}: NOT IN FONT'); continue
        idx0, adv, bw, bh, ox, oy = dsc[gid]
        cw = max(adv, (ox + bw) * 16 + 8) // 16   # 有的字形墨迹比步进宽,格子取两者较大
        w, h = cw * scale, line_h * scale
        img = [24] * (w * h)
        bl = (line_h - base_line) * scale          # 基线:一条横贯格子的暗线,字形画在它上面
        for y in range(bl, min(bl + scale, h)):
            for x in range(w):
                img[y * w + x] = max(img[y * w + x], 60)
        for y in range(bh):
            for x in range(bw):
                i = y * bw + x
                if bpp == 4:
                    byte = bitmap[idx0 + (i >> 1)]
                    a = (byte >> 4) if (i & 1) == 0 else (byte & 0x0F)
                else:
                    a = bitmap[idx0 + i]
                px, py = (ox + x) * scale, (line_h - base_line - oy - bh + y) * scale
                for dy in range(scale):
                    for dx in range(scale):
                        if 0 <= px + dx < w and 0 <= py + dy < h:   # 越出格子的墨迹不画
                            img[(py + dy) * w + px + dx] = 255 - a * 17
        cells.append((f'U+{cp:04X}', img, w, h))
    W = sum(c[2] for c in cells) + pad * (len(cells) + 1)
    H = line_h * scale + label_h * 2 + pad * 2
    sheet = [80] * (W * H)
    x = pad
    for name, img, w, h in cells:
        for y in range(h):
            sheet[(y + pad) * W + x:(y + pad) * W + x + w] = img[y * w:(y + 1) * w]
        lx = x
        for ch in name:
            pat = MINI.get(ch, "000000000000000")
            for ry in range(5):
                for rx in range(3):
                    if pat[ry * 3 + rx] == '1':
                        for dy in range(2):
                            for dx in range(2):
                                sheet[(h + pad + label_h + ry * 2 + dy) * W + lx + rx * 2 + dx] = 200
            lx += 8
        x += w + pad
    write_png(out, W, H, sheet)
    print(f'{len(cells)} glyphs -> {out} ({W}x{H}, scale x{scale}, line_height {line_h}, base_line {base_line})')
    # 控制台可能是 GBK 编码,输出只用 ASCII（中文留在注释里）
    for name, img, w, h in cells:
        cp = int(name[2:], 16)
        g = dsc[cmap[cp]]
        print(f'  {name}: adv {g[1] / 16:.1f} px, box {g[2]}x{g[3]}, ofs {g[4]},{g[5]}   '
              f'(ink top {line_h - base_line - g[5] - g[3]}, bottom {line_h - base_line - g[5]}; '
              f'step {((g[1] + 8) >> 4)} px)')

if __name__ == '__main__':
    main()
