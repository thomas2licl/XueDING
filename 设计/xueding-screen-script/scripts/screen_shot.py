# -*- coding: utf-8 -*-
"""把板子当前（或指定那一页）的屏幕截成 PNG（2026-12-25;与仓库 tools/screen_shot.py 是同一份）。

用法:
    python screen_shot.py <板子的 IP> [页 id] <out.png> [--scale 3] [--pass 密码]

走板上网页服务的 GET /api/screenshot（要管理密码,默认就是固件里那个）:
板子整帧重画一遍,把显示缓冲（RGB565 小端,640×172,stride 1280）原样发回来,这边转成 PNG。
页 id 不写 = 当前页;写的话板子会先无动画切到那一页、拍完切回来——板子上那一页闪一下（约 0.2 秒）。
页 id:主页 0 / 天气第 k 屏 1+k / 自定义槽位 k 5+k / 沙漏 9 / 相册 10 / 提醒 11 / 设置 12;
到底哪几页排进去了,看 GET /api/state 的 pages。
图里没有页点;夜间模式下拍的也是页面本身（夜间层临时藏起来了）。
Python 3,不用装库。默认放大 3 倍（640×172 原尺寸太小,看不清字）。"""
import struct, sys, urllib.error, urllib.request, zlib

W, H, STRIDE = 640, 172, 1280
PASS_DEFAULT = 'xxxXue'

def fetch(ip, page, password, timeout):
    url = 'http://%s/api/screenshot' % ip + ('?page=%d' % page if page is not None else '')
    req = urllib.request.Request(url, headers={'Authorization': 'Bearer ' + password})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.read(), dict(r.headers)
    except urllib.error.HTTPError as e:
        body = e.read().decode('utf-8', 'ignore')
        raise SystemExit('板子回 %d: %s' % (e.code, body))

def rgb565_to_rgb(data, w, h, stride):
    rgb = bytearray(w * h * 3)
    for y in range(h):
        row = y * stride
        if row + 2 * w > len(data):            # 没截全的行留黑
            break
        for x in range(w):
            v = data[row + x * 2] | (data[row + x * 2 + 1] << 8)
            i = (y * w + x) * 3
            rgb[i] = ((v >> 11) & 31) * 255 // 31
            rgb[i + 1] = ((v >> 5) & 63) * 255 // 63
            rgb[i + 2] = (v & 31) * 255 // 31
    return rgb

def write_png(path, w, h, rgb, scale):
    W_, H_ = w * scale, h * scale
    raw = bytearray()
    for y in range(H_):
        raw.append(0)
        row = (y // scale) * w * 3
        line = bytearray()
        for x in range(W_):
            line += rgb[row + (x // scale) * 3: row + (x // scale) * 3 + 3]
        raw += line
    def chunk(tag, body):
        return struct.pack('>I', len(body)) + tag + body + struct.pack('>I', zlib.crc32(tag + body) & 0xFFFFFFFF)
    ihdr = struct.pack('>IIBBBBB', W_, H_, 8, 2, 0, 0, 0)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) +
                           chunk(b'IDAT', zlib.compress(bytes(raw), 6)) + chunk(b'IEND', b''))

def shot(ip, page, password, timeout=30):
    """取一帧:返回 (rgb 字节串, w, h)。页 id 为 None = 当前页。"""
    data, hdr = fetch(ip, page, password, timeout)
    w = int(hdr.get('X-Width', W)); h = int(hdr.get('X-Height', H)); stride = int(hdr.get('X-Stride', STRIDE))
    if hdr.get('X-Format', 'rgb565le') != 'rgb565le':
        raise SystemExit('不认识的格式 ' + hdr.get('X-Format', '?'))
    if len(data) < stride * h:
        print('warning: got %d bytes, expected %d (frame incomplete)' % (len(data), stride * h))
    return rgb565_to_rgb(data, w, h, stride), w, h, hdr.get('X-Page', '?')

def main():
    args, opts = [], {}
    it = iter(sys.argv[1:])
    for a in it:                                  # 选项各带一个值,其余按位置算
        if a in ('--scale', '--pass'):
            opts[a] = next(it, None)
        else:
            args.append(a)
    scale = int(opts.get('--scale', '3'))
    password = opts.get('--pass', PASS_DEFAULT)
    if len(args) < 2:
        print(__doc__)
        sys.exit(1)
    ip, out = args[0], args[-1]
    page = int(args[1]) if len(args) >= 3 else None
    rgb, w, h, pg = shot(ip, page, password)
    write_png(out, w, h, rgb, scale)
    print('%dx%d page %s -> %s (x%d)' % (w, h, pg, out, scale))

if __name__ == '__main__':
    main()
