# -*- coding: utf-8 -*-
"""xueding.py — 往 XueDING 板子上放自定义界面脚本的工具箱（2026-12-25;设计/自定义界面与脚本槽位设计.md §4.7）

用法（Python 3,不用装库;IP 默认 192.168.6.111、密码默认就是固件里那个,--ip / --pass 或环境变量 XUEDING_IP / XUEDING_PASS 可换）:
    python xueding.py state                        板子现状:页面顺序、4 个槽位（有无脚本 / 开关 / 在不在跑 / 最近一次出错）、网络
    python xueding.py check <脚本.js>              语法检查（PATH 或仓库自带的便携版 node 里找得到就 node --check;都没有才提示跳过,不算失败）
    python xueding.py glyphs <文字…> | <文件.js>   这些字板上画不画得出来（字库表 = reference/gb2312_all.txt,GB2312 全集）
    python xueding.py upload <槽位 0-3> <脚本.js>  上传并打开这一槽的"显示运行"开关——马上生效,板子上那一页立刻换（--off = 只传不开）
    python xueding.py on <槽位> | off <槽位>       拨开关:开 = 起实例、页面进导航;关 = 停实例、页面退出导航
    python xueding.py get <槽位> [out.js]          读回板上这一槽的脚本（不给 out.js 就打到屏幕）
    python xueding.py delete <槽位>                删掉这一槽的脚本（开关一并关掉）
    python xueding.py shot <out.png> [页]          截图。页 = 页面 id,或名字 home / wx0~wx3 / c0~c3 / hourglass / photos / reminders / settings;
                                                  不写 = 当前页;--all = 导航里的每一页都截一张（out_<id>_<名>.png）;--scale 3 放大倍数
    全局:--ip <地址> --pass <密码> --timeout <秒>

板上的接口（都要密码,Authorization: Bearer <密码>）:GET /api/state;POST / GET / DELETE /api/custom/<X>;POST /api/custom/<X>/on;
GET /api/screenshot?page=<id>。上传后板上不做语法检查——语法错了那一页留一行"脚本出错",state 里这一槽的 error 有原因第一行。
只对自己的板子用;管理密码明文编在固件里,别把它写进要提交的脚本或日志。"""
import glob, json, os, re, shutil, subprocess, sys, urllib.error, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
REF = os.path.join(HERE, '..', 'reference')
SCRIPT_MAX = 32 * 1024
sys.path.insert(0, HERE)
import screen_shot   # 同目录:取帧和写 PNG 都在它里面

for _s in (sys.stdout, sys.stderr):            # Windows 控制台按 UTF-8 出中文（不支持就照旧,不报错）
    try:
        _s.reconfigure(encoding='utf-8', errors='replace')
    except Exception:
        pass


class Board:
    def __init__(self, ip, password, timeout):
        self.ip, self.password, self.timeout = ip, password, timeout

    def call(self, method, path, body=None, ctype=None):
        hdr = {'Authorization': 'Bearer ' + self.password}
        if ctype:
            hdr['Content-Type'] = ctype
        req = urllib.request.Request('http://%s%s' % (self.ip, path), data=body, headers=hdr, method=method)
        try:
            with urllib.request.urlopen(req, timeout=self.timeout) as r:
                return r.read()
        except urllib.error.HTTPError as e:
            raise SystemExit('板子回 %d: %s' % (e.code, e.read().decode('utf-8', 'ignore').strip()))
        except urllib.error.URLError as e:
            raise SystemExit('连不上板子 %s:%s（板子开着吗?IP 对吗?）' % (self.ip, e.reason))

    def json(self, path):
        raw = self.call('GET', path)
        return json.loads(raw.decode('utf-8', 'replace'))

    def state(self):
        return self.json('/api/state')


def slot_arg(s):
    if not re.fullmatch(r'[0-3]', s or ''):
        raise SystemExit('槽位号只能是 0~3,收到 %r' % s)
    return int(s)


def cmd_state(b, args, opts):
    st = b.state()
    if '--json' in opts:
        print(json.dumps(st, ensure_ascii=False, indent=1))
        return
    dev, net, mem, wx = st.get('device', {}), st.get('net', {}), st.get('mem', {}), st.get('wx', {})
    print('板子 %s  固件 %s（%s 构建）  已开机 %s 秒' % (b.ip, dev.get('version', '?'), dev.get('built', '?'), dev.get('up_s', '?')))
    print('网络: 状态 %s  %s  信号 %s dBm  IP %s' % (net.get('state'), net.get('ssid'), net.get('rssi'), net.get('ip')))
    pages = st.get('pages') or []
    print('页面（%d 页,横滑顺序）: %s' % (len(pages), '  '.join('%d=%s' % (p.get('id'), p.get('name')) for p in pages)))
    for c in st.get('custom') or []:
        slot, size = c.get('slot'), c.get('size') or 0
        print('槽位 %d: %s  开关 %s  %s  页 id %d  错误 %s' % (
            slot, ('脚本 %d B' % size) if size else '空',
            '开' if c.get('on') else '关', '运行中' if c.get('run') else '没在跑', 5 + slot,
            c.get('error') if c.get('error') else '无'))
    print('第 0 屏天气缓存: %s' % json.dumps(wx, ensure_ascii=False))
    print('内存: 内部空闲 %s B  PSRAM 空闲 %s B  存储区剩 %s B' % (mem.get('heap'), mem.get('psram'), mem.get('store_free')))


def cmd_check(b, args):
    if not args:
        raise SystemExit('用法: check <脚本.js>')
    path = args[0]
    if os.path.getsize(path) > SCRIPT_MAX:
        raise SystemExit('脚本 %d 字节,超过板上上限 %d' % (os.path.getsize(path), SCRIPT_MAX))
    node = shutil.which('node')
    if node is None:                                 # 仓库自带的便携版（tools/fonts/.tools,不入库）
        cand = glob.glob(os.path.join(HERE, '..', '..', '..', 'tools', 'fonts', '.tools', 'node-*', 'node.exe'))   # scripts/ → skill → 设计 → 仓库根
        node = cand[0] if cand else None
    if node is None:
        print('没找到 node,语法检查跳过（上传后看 state 里的 error）')
        return
    r = subprocess.run([node, '--check', path], capture_output=True, text=True, encoding='utf-8', errors='replace')
    if r.returncode != 0:
        raise SystemExit('语法错误:\n' + (r.stderr or r.stdout))
    print('语法 OK（%d 字节）' % os.path.getsize(path))


def glyph_set():
    path = os.path.join(REF, 'gb2312_all.txt')
    s = open(path, encoding='utf-8').read()
    chars = set()
    for line in s.splitlines():
        if line.startswith('#'):
            continue
        chars.update(ch for ch in line if not ch.isspace())
    chars.add(' ')
    return chars


def cmd_glyphs(b, args):
    if not args:
        raise SystemExit('用法: glyphs <文字…> | <文件.js>')
    have = glyph_set()
    texts = []
    for a in args:
        if os.path.exists(a) or a.endswith(('.js', '.txt')):   # 文件:只查字符串字面量里的字（单双引号）;路径打错直接报
            if not os.path.exists(a):
                raise SystemExit('文件不存在: ' + a)
            src = open(a, encoding='utf-8').read()
            lits = [x or y for x, y in re.findall(r"'([^'\n]*)'|\"([^\"\n]*)\"", src)]
            texts.append(('文件 ' + a, ''.join(lits)))
        else:
            texts.append(('文字', a))
    bad_total = 0
    for name, t in texts:
        miss = sorted(set(ch for ch in t if ch not in have and not ch.isspace() and ord(ch) > 0x1F))
        if miss:
            bad_total += len(miss)
            print('%s 画不出来: %s' % (name, ' '.join(miss)))
        else:
            print('%s 全都在字库里（%d 个字符）' % (name, len(set(t))))
    if bad_total:
        raise SystemExit('%d 个字会画成方框,换字或去掉' % bad_total)


def cmd_upload(b, args, opts):
    if len(args) < 2:
        raise SystemExit('用法: upload <槽位 0-3> <脚本.js> [--off]')
    slot, path = slot_arg(args[0]), args[1]
    data = open(path, 'rb').read()
    if len(data) > SCRIPT_MAX:
        raise SystemExit('脚本 %d 字节,超过板上上限 %d' % (len(data), SCRIPT_MAX))
    b.call('POST', '/api/custom/%d' % slot, data, 'text/plain')
    print('槽位 %d 上传成功（%d 字节）' % (slot, len(data)))
    st = b.state()
    cur = next((c for c in st.get('custom') or [] if c.get('slot') == slot), {})
    if '--off' in opts:
        print('开关没动（现在 %s）' % ('开' if cur.get('on') else '关'))
    elif cur.get('on'):
        print('开关本来就开着:已换成新脚本')
    else:
        b.call('POST', '/api/custom/%d/on' % slot, b'{"on":true}', 'application/json')
        print('开关已打开')
    cmd_state(b, args, opts)


def cmd_on(b, args, on, opts):
    if not args:
        raise SystemExit('用法: %s <槽位 0-3>' % ('on' if on else 'off'))
    slot = slot_arg(args[0])
    b.call('POST', '/api/custom/%d/on' % slot, ('{"on":%s}' % ('true' if on else 'false')).encode(), 'application/json')
    print('槽位 %d 开关已%s' % (slot, '打开' if on else '关掉'))
    cmd_state(b, args, opts)


def cmd_get(b, args):
    if not args:
        raise SystemExit('用法: get <槽位 0-3> [out.js]')
    slot = slot_arg(args[0])
    data = b.call('GET', '/api/custom/%d' % slot)
    if len(args) >= 2:
        open(args[1], 'wb').write(data)
        print('槽位 %d 的脚本 %d 字节 -> %s' % (slot, len(data), args[1]))
    else:
        sys.stdout.write(data.decode('utf-8', 'replace'))


def cmd_delete(b, args, opts):
    if not args:
        raise SystemExit('用法: delete <槽位 0-3>')
    slot = slot_arg(args[0])
    b.call('DELETE', '/api/custom/%d' % slot)
    print('槽位 %d 的脚本已删除（开关一并关掉）' % slot)
    cmd_state(b, args, opts)


PAGE_ALIASES = {'home': 0, 'wx0': 1, 'wx1': 2, 'wx2': 3, 'wx3': 4, 'c0': 5, 'c1': 6, 'c2': 7, 'c3': 8,
                'hourglass': 9, 'photos': 10, 'reminders': 11, 'settings': 12}


def cmd_shot(b, args, opts):
    if not args:
        raise SystemExit('用法: shot <out.png> [页] [--scale 3] [--all]')
    out = args[0]
    scale = int(opts.get('--scale') or 3)
    if '--all' in opts:
        pages = b.state().get('pages') or []
        base, ext = os.path.splitext(out)
        for p in pages:
            name = os.path.basename(p.get('name', ''))
            path = '%s_%d_%s%s' % (base, p['id'], name, ext or '.png')
            rgb, w, h, _ = screen_shot.shot(b.ip, p['id'], b.password, b.timeout)
            screen_shot.write_png(path, w, h, rgb, scale)
            print('页 %d %s -> %s' % (p['id'], name, path))
        return
    page = None
    if len(args) >= 2:
        page = PAGE_ALIASES.get(args[1].lower(), None) if not args[1].lstrip('-').isdigit() else int(args[1])
        if page is None:
            raise SystemExit('不认识的页 %r（页面 id 或 %s）' % (args[1], '/'.join(PAGE_ALIASES)))
    rgb, w, h, pg = screen_shot.shot(b.ip, page, b.password, b.timeout)
    screen_shot.write_png(out, w, h, rgb, scale)
    print('%dx%d 页 %s -> %s (x%d)' % (w, h, pg, out, scale))


def _opts(args):
    return {a: (args[i + 1] if i + 1 < len(args) else None) for i, a in enumerate(args) if a.startswith('--')}


def _pos(args):
    """去掉选项:--scale N / --ip X / --pass X / --timeout N 各带一个值（连值一起丢）,--all / --json / --off 是开关,其余按位置"""
    out, skip = [], False
    for a in args:
        if skip:
            skip = False
            continue
        if a in ('--scale', '--ip', '--pass', '--timeout'):
            skip = True
            continue
        if a in ('--all', '--json', '--off'):
            continue
        out.append(a)
    return out


def main():
    argv = sys.argv[1:]
    g = _opts(argv)
    pos = _pos(argv)
    if not pos:
        print(__doc__)
        sys.exit(0)
    b = Board(g.get('--ip') or os.environ.get('XUEDING_IP') or '192.168.6.111',
              g.get('--pass') or os.environ.get('XUEDING_PASS') or screen_shot.PASS_DEFAULT,
              int(g.get('--timeout') or 30))
    cmd, args = pos[0], pos[1:]
    if cmd == 'state':
        cmd_state(b, args, g)
    elif cmd == 'check':
        cmd_check(b, args)
    elif cmd == 'glyphs':
        cmd_glyphs(b, args)
    elif cmd == 'upload':
        cmd_upload(b, args, g)
    elif cmd == 'on':
        cmd_on(b, args, True, g)
    elif cmd == 'off':
        cmd_on(b, args, False, g)
    elif cmd == 'get':
        cmd_get(b, args)
    elif cmd == 'delete':
        cmd_delete(b, args, g)
    elif cmd == 'shot':
        cmd_shot(b, args, g)
    else:
        raise SystemExit('不认识的命令 %r\n\n%s' % (cmd, __doc__))


if __name__ == '__main__':
    main()
