# -*- coding: utf-8 -*-
"""把截图固件（main/snapshot.c）经串口吐出来的整帧数据转成 PNG（2026-12-23）。

用法:
    python tools/snapshot/decode.py <抓到的日志.txt> <out.png> [--scale 3]

日志里每行是 "SNAP 序号 base64"，每行 90 字节 RGB565 小端，整帧按显示缓冲的 stride 一行行排。
默认放大 3 倍输出（640×172 原尺寸太小，看不清字）。
丢行（串口上偶发，2026-12-24 实测 2447 行丢 1 行）:按序号落位,缺的那块留黑,后面的不错位;
   尾部没截全也照常出图。丢了几行会打出来——前提是日志里有 snapshot: end 那一行;抓取在 end 之前断了就只出图、不提示。"""
import base64, binascii, re, struct, sys, zlib

CHUNK = 90          # 每行字节数（= main/snapshot.c 的 SNAP_CHUNK;最后一行可能短）

def load_lines(path):
    buf, got, w, h, stride = None, 0, 640, 172, 1280
    for line in open(path, encoding='utf-8', errors='ignore'):
        m = re.search(r'snapshot: begin (\d+)x(\d+) stride (\d+)', line)
        if m:
            w, h, stride = int(m.group(1)), int(m.group(2)), int(m.group(3))
            buf, got = bytearray(stride * h), 0
        parts = line.split()
        if buf is not None and len(parts) >= 3 and parts[0] == 'SNAP':
            try:
                seq, raw = int(parts[1]), base64.b64decode(parts[2], validate=False)
            except (ValueError, binascii.Error):           # 这一行被串口截坏了:当丢行,别让整张图出不来
                continue
            if seq * CHUNK + len(raw) <= len(buf):         # 按序号落位:缺的行留黑,后面的不错位
                buf[seq * CHUNK: seq * CHUNK + len(raw)] = raw
                got += 1
        if 'snapshot: end' in line and buf is not None:
            m = re.search(r'end \((\d+) lines\)', line)
            total = int(m.group(1)) if m else 0
            if total and got < total:
                print('warning: %d of %d lines missing (black gaps)' % (total - got, total))
            break
    return bytes(buf) if buf is not None else b'', w, h, stride

def write_png(path, w, h, rgb, scale):
    W, H = w * scale, h * scale
    raw = bytearray()
    for y in range(H):
        raw.append(0)
        row = (y // scale) * w * 3
        line = bytearray()
        for x in range(W):
            line += rgb[row + (x // scale) * 3: row + (x // scale) * 3 + 3]
        raw += line
    def chunk(tag, body):
        return struct.pack('>I', len(body)) + tag + body + struct.pack('>I', zlib.crc32(tag + body) & 0xFFFFFFFF)
    ihdr = struct.pack('>IIBBBBB', W, H, 8, 2, 0, 0, 0)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) +
                           chunk(b'IDAT', zlib.compress(bytes(raw), 6)) + chunk(b'IEND', b''))

def main():
    argv = [a for a in sys.argv[1:] if not a.startswith('--')]
    scale_at = sys.argv.index('--scale') if '--scale' in sys.argv else -1
    scale = int(sys.argv[scale_at + 1]) if scale_at >= 0 else 3
    if len(argv) < 2:
        print(__doc__)
        sys.exit(1)
    data, w, h, stride = load_lines(argv[0])
    if len(data) < stride * h:
        print('warning: got %d bytes, expected %d (frame incomplete)' % (len(data), stride * h))
    rgb = bytearray(w * h * 3)
    for y in range(h):
        row = y * stride
        for x in range(min(w, max(0, (len(data) - row) // 2))):     # 没截全的行留黑
            v = data[row + x * 2] | (data[row + x * 2 + 1] << 8)     # RGB565 小端
            i = (y * w + x) * 3
            rgb[i] = ((v >> 11) & 31) * 255 // 31
            rgb[i + 1] = ((v >> 5) & 63) * 255 // 63
            rgb[i + 2] = (v & 31) * 255 // 31
    write_png(argv[1], w, h, rgb, scale)
    print('%dx%d, %d bytes -> %s (x%d)' % (w, h, len(data), argv[1], scale))

if __name__ == '__main__':
    main()
