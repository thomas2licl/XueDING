#!/usr/bin/env node
// LocalLife 脚本页预览（2026-12-23）:在电脑上用固件同款字库,把脚本经 ui.* 画出来的东西渲染成 PNG。
// 不用每调一次版式就烧一回板子——先在这里看个大概,真机再定细节。
//
// 用法（任意目录;用 PATH 里的 node 或 tools/fonts/.tools 里的便携 node 都行）:
//   node tools/ui_preview/page_preview.js <脚本.js> <out.png> [主数据.json 5天数据.json] [--scale N] [--days]
// 不给数据文件就用 samples/ 里存的真实样本（主数据 2026-12-23 杭州,未来 5 天 2026-12-24 杭州,Open-Meteo 实况）。
// 默认放大 2 倍输出。加 --days = 跑完以后在右栏"滑一下",画的是切到"未来 5 天"之后的样子（2026-12-24）。
//
// 做的事:拿假的 ui / net / sys / store / console 把脚本跑一遍,取网页的回调用样本数据立刻触发,
// 再按 C 侧同一套规则画出来——字库位图（4bpp 不压缩,连续半字节流）,每个字按 (adv_w + 8) >> 4 取整步进
// （lv_font_fmt_txt.c）,内容区 = 整页 640×172（HOST_Y = 0;2026-12-23 第三版之前内容区在页标题下方 y=34）。
// 和真机的差别:没有夜间层 / 页点 / 切页动画,也没有 LVGL 的字体回退。
// 假 ui.* 的语义、图标名表要跟 components/app_js/app_js_ui.c 对齐——那边改了接口,这里要跟着改。

const fs = require('fs'), path = require('path'), vm = require('vm'), zlib = require('zlib');

const ROOT = path.join(__dirname, '..', '..');
const FONT_DIR = path.join(ROOT, 'components', 'app_ui', 'fonts');
const HOST_Y = 0;                        // 天气页内容区在页面上的 y（app_ui.c:整页都是内容区;第三版前标题下面是 34）
const W = 640, H = 172;

// ---- 命令行 ----
const argv = process.argv.slice(2);
const scaleAt = argv.indexOf('--scale');
const SCALE = scaleAt >= 0 ? Number(argv[scaleAt + 1]) || 2 : 2;
const DAYS = argv.includes('--days');     // 跑完在右栏滑一下 → 画"未来 5 天"
const pos = argv.filter((a, i) => a !== '--scale' && a !== '--days' && !(scaleAt >= 0 && i === scaleAt + 1));
const [scriptPath, outPath, mainData, dayData] = pos;
if (!scriptPath || !outPath) {
    console.log('usage: node page_preview.js <script.js> <out.png> [main.json day.json] [--scale N] [--days]');
    process.exit(1);
}

// ---- 字体 C 文件 → { lineH, base, cmap: 码位→字形号, glyphs: [起始字节, 步进, 宽, 高, x 偏移, y 偏移], bitmap } ----
const hexes = s => (s.match(/0x[0-9a-fA-F]+/g) || []).map(h => parseInt(h, 16));
// unicode_list 写的是 16 进制,glyph_id_ofs_list（uint8_t）写的是 10 进制,两种都要认
// （2026-12-26 字库扩到 GB2312 全集后才有带空洞的 FORMAT0_FULL 段,以前没这种数组）
const nums = s => (s.match(/0x[0-9a-fA-F]+|\d+/g) || []).map(h => /^0x/i.test(h) ? parseInt(h, 16) : Number(h));

function parseFont(name) {
    const src = fs.readFileSync(path.join(FONT_DIR, name), 'latin1');
    const body = re => { const m = src.match(re); return m ? m[1] : ''; };
    const list = nm => nums(body(new RegExp(nm + '\\[\\] = \\{([\\s\\S]*?)\\};')));
    // 字形表下标就是字形号:数组第一项是 "id = 0 reserved" 那一条,它也被正则数进去,别再多垫一个
    const glyphs = [];
    for (const g of src.matchAll(/\{\.bitmap_index = (\d+), \.adv_w = (\d+), \.box_w = (\d+), \.box_h = (\d+), \.ofs_x = (-?\d+), \.ofs_y = (-?\d+)\}/g))
        glyphs.push(g.slice(1, 7).map(Number));
    // 字形号的算法照 LVGL 的 get_glyph_dsc_id（lv_font_fmt_txt.c）:*_TINY = 起始号 + 序号,
    // 其余 = 起始号 + 偏移表里的值;FORMAT0_FULL 里不在首位的 0 = 这个码位没有
    const cmap = new Map();
    for (const m of src.matchAll(/\.range_start = (\d+), \.range_length = (\d+), \.glyph_id_start = (\d+),\s*\.unicode_list = (\w+), \.glyph_id_ofs_list = (\w+), \.list_length = (\d+), \.type = LV_FONT_FMT_TXT_CMAP_(\w+)/g)) {
        const start = Number(m[1]), length = Number(m[2]), gidStart = Number(m[3]), type = m[7];
        if (type === 'FORMAT0_TINY') {
            for (let i = 0; i < length; i++) cmap.set(start + i, gidStart + i);
        } else if (type === 'FORMAT0_FULL') {
            const ofs = list(m[5]);
            for (let i = 0; i < length; i++) if (i === 0 || ofs[i] !== 0) cmap.set(start + i, gidStart + ofs[i]);
        } else {
            const cps = list(m[4]), ofs = type.endsWith('TINY') ? null : list(m[5]);
            for (let i = 0; i < Number(m[6]); i++) cmap.set(cps[i] + start, gidStart + (ofs ? ofs[i] : i));
        }
    }
    return { lineH: Number(src.match(/\.line_height = (\d+)/)[1]), base: Number(src.match(/\.base_line = (\d+)/)[1]),
             cmap, glyphs, bitmap: Buffer.from(hexes(body(/glyph_bitmap\[\] = \{([\s\S]*?)\};/))) };
}

// 图标名 → 码位字符（表与 app_js_ui.c 的 k_icons 一致）
const ICONS = {};
[[ 'sun', 0xF185 ], [ 'moon', 0xF186 ], [ 'cloud-sun', 0xF6C4 ], [ 'cloud', 0xF0C2 ], [ 'cloud-rain', 0xF73D ],
 [ 'cloud-showers-heavy', 0xF740 ], [ 'cloud-sun-rain', 0xF743 ], [ 'cloud-hail', 0xF73B ], [ 'snowflake', 0xF2DC ],
 [ 'smog', 0xF75F ], [ 'bolt', 0xF0E7 ], [ 'wind', 0xF72E ], [ 'droplet', 0xF043 ], [ 'umbrella', 0xF0E9 ],
 [ 'thermometer', 0xF2C9 ], [ 'temperature-high', 0xF769 ], [ 'temperature-low', 0xF76B ], [ 'map-marker', 0xF3C5 ],
 [ 'location-arrow', 0xF124 ], [ 'rainbow', 0xF75B ], [ 'meteor', 0xF753 ], [ 'water', 0xF773 ], [ 'fire', 0xF06D ],
 [ 'icicles', 0xF7AD ], [ 'clock', 0xF017 ], [ 'warning', 0xF071 ]].forEach(([n, cp]) => { ICONS[n] = String.fromCodePoint(cp); });

const PALETTE = { bg: 0x080A0E, panel: 0x111722, fg: 0xF3F5F7, dim: 0xA0A9B6, weak: 0x626D7B, brand: 0x3988E8,
                  sky: 0x65A8FF, green: 0x42C98A, orange: 0xF2A64A, red: 0xF06464 };

// ---- 用假的运行时跑脚本;返回控件表和脚本打的日志 ----
function runScript(file, samples, swipe) {
    const objs = new Map(), fetches = [], logs = [], handlers = {};
    let next = 1;
    const colorOf = (v, dflt) => v === undefined ? dflt : (typeof v === 'string' ? PALETTE[v] : (v & 0xFFFFFF));
    const create = (kind, o) => {
        const id = next++;
        objs.set(id, { kind, x: o.x | 0, y: o.y | 0, w: o.w || 1, h: o.h || 1, text: o.text == null ? '' : '' + o.text,
                       px: kind === 'icon' ? (o.size || 24) : (o.font || 24), color: colorOf(o.color, 0xF3F5F7), hidden: !!o.hidden });
        return id;
    };
    const need = id => { const o = objs.get(id); if (!o) throw new Error('ui: bad id ' + id); return o; };
    const ui = {
        width: W, height: H - HOST_Y,
        label: o => create('label', o),
        icon: o => { const id = create('icon', o); objs.get(id).text = ICONS[o.name] || '?'; return id; },
        rect: o => create('rect', o),
        set_text: (id, t) => { need(id).text = '' + t; return true; },
        set_icon: (id, n) => { need(id).text = ICONS[n] || '?'; return true; },
        set_pos: (id, x, y) => { need(id).x = x; need(id).y = y; return true; },
        set_color: (id, c) => { need(id).color = colorOf(c, 0xF3F5F7); return true; },
        show: id => { need(id).hidden = false; return true; },
        hide: id => { need(id).hidden = true; return true; },
        del: id => objs.delete(id),
        // 主页的天气卡不在这个预览里（那是主页 C 画的）:脚本交来的摘要收下就丢
        homeCard: () => true,
    };
    const sandbox = {
        ui,
        net: { state: () => 2, info: () => ({ state: 2, ssid: 'preview', rssi: -50, ip: '192.168.1.2' }),
               fetch: (url, cb) => { fetches.push({ url, cb }); return true; } },
        // sys.on 只记下回调:取完样本以后按 --days 决定要不要在右栏"滑一下"（别的事件预览里不触发）
        sys: { on: (name, cb) => { handlers[name] = cb; return true; }, setTimeout: () => 1, setInterval: () => 1, clearTimeout: () => true, clearInterval: () => true, heapUsed: () => 0 },
        store: { get: () => null, set: () => true, del: () => true },
        console: { log: (...a) => logs.push(a.join(' ')) },
    };
    sandbox.print = sandbox.console.log;
    vm.runInNewContext(fs.readFileSync(file, 'utf8'), sandbox, { filename: path.basename(file) });
    // 脚本跑完:每个取网页请求按网址挑样本（带 hourly= 的是主数据,带 daily= 的是未来 5 天）,立刻回调;
    // 别的网址一律当 404——脚本改了取数网址、样本没跟上时,预览里会直接露出来
    for (const f of fetches) {
        const sample = /hourly=/.test(f.url) ? samples.main : (/daily=/.test(f.url) ? samples.day : null);
        f.cb(sample ? null : 'http 404', sample ? JSON.stringify(sample) : null);
    }
    if (swipe && handlers.swipe) handlers.swipe({ dir: 'up', x: 400, scr: 0 });   // 和 C 侧给的参数一个样子
    return { objs, logs };
}

// ---- 画图:RGB888 的 640×172,脚本的控件裁剪在内容区里 ----
function render(state, textFonts, iconFonts) {
    const img = Buffer.alloc(W * H * 3);
    const bg = PALETTE.bg;
    for (let i = 0; i < W * H; i++) { img[i * 3] = bg >> 16; img[i * 3 + 1] = (bg >> 8) & 255; img[i * 3 + 2] = bg & 255; }
    let clip = { x1: 0, y1: 0, x2: W - 1, y2: H - 1 };
    const blend = (x, y, rgb, a) => {
        if (x < clip.x1 || x > clip.x2 || y < clip.y1 || y > clip.y2) return;
        const i = (y * W + x) * 3, k = a / 255;
        img[i] += ((rgb >> 16) - img[i]) * k;
        img[i + 1] += (((rgb >> 8) & 255) - img[i + 1]) * k;
        img[i + 2] += ((rgb & 255) - img[i + 2]) * k;
    };
    const drawText = (o, ox, oy, font) => {
        const top = oy + o.y, base = font.lineH - font.base;
        let pen = ox + o.x;
        for (const ch of o.text) {
            const gid = font.cmap.get(ch.codePointAt(0));
            if (!gid) {                              // 字库里没有:学 LVGL 画个方框（这里用红色,好认）
                for (let y = 0; y < font.lineH; y++) for (let x = 0; x < 8; x++)
                    if (y === 0 || y === font.lineH - 1 || x === 0 || x === 7) blend(pen + x, top + y, 0xF06464, 255);
                pen += 9;
                continue;
            }
            const [idx, adv, bw, bh, gx, gy] = font.glyphs[gid];
            for (let y = 0; y < bh; y++) for (let x = 0; x < bw; x++) {
                const i = y * bw + x, b = font.bitmap[idx + (i >> 1)];
                const a = (i & 1) ? (b & 0x0F) : (b >> 4);
                if (a) blend(pen + gx + x, top + base - gy - bh + y, o.color, a * 17);
            }
            pen += (adv + 8) >> 4;
        }
    };
    if (HOST_Y > 0) drawText({ text: '天气', x: 18, y: 4, color: 0xF3F5F7 }, 0, 0, textFonts[24]);   // 标题行还在的版式才画（现在 HOST_Y = 0,不画）
    clip = { x1: 0, y1: HOST_Y, x2: W - 1, y2: H - 1 };                            // 以下裁剪在内容区里
    for (const o of state.objs.values()) {                                          // 句柄序 = 创建序
        if (o.hidden) continue;
        if (o.kind === 'rect') {
            for (let y = HOST_Y + o.y; y < HOST_Y + o.y + o.h; y++)
                for (let x = o.x; x < o.x + o.w; x++) blend(x, y, o.color, 255);
        } else {
            drawText(o, 0, HOST_Y, o.kind === 'icon' ? iconFonts[o.px] : textFonts[o.px]);
        }
    }
    return img;
}

function writePng(file, img, scale) {
    const w = W * scale, h = H * scale, stride = w * 3 + 1;
    const raw = Buffer.alloc(stride * h);
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
        const si = ((y / scale | 0) * W + (x / scale | 0)) * 3, di = y * stride + 1 + x * 3;
        raw[di] = img[si]; raw[di + 1] = img[si + 1]; raw[di + 2] = img[si + 2];
    }
    const chunk = (tag, data) => {
        const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
        const crc = Buffer.alloc(4); crc.writeUInt32BE(zlib.crc32(Buffer.concat([tag, data])));
        return Buffer.concat([len, tag, data, crc]);
    };
    const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 2;   // 2 = RGB
    fs.writeFileSync(file, Buffer.concat([Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]),
        chunk(Buffer.from('IHDR'), ihdr), chunk(Buffer.from('IDAT'), zlib.deflateSync(raw, { level: 6 })), chunk(Buffer.from('IEND'), Buffer.alloc(0))]));
}

const load = f => JSON.parse(fs.readFileSync(f, 'utf8'));
const samples = {
    main: load(mainData || path.join(__dirname, 'samples', 'open-meteo_main.json')),
    day: load(dayData || path.join(__dirname, 'samples', 'open-meteo_daily.json')),
};
const textFonts = { 16: parseFont('font_noto_sc_16.c'), 24: parseFont('font_noto_sc_24.c'), 64: parseFont('font_noto_num_64.c') };
const iconFonts = { 16: parseFont('font_icon_16.c'), 24: parseFont('font_icon_24.c'), 48: parseFont('font_icon_48.c') };
const state = runScript(scriptPath, samples, DAYS);
writePng(outPath, render(state, textFonts, iconFonts), SCALE);
for (const l of state.logs) console.log('[js] ' + l);
console.log(`objects ${state.objs.size} -> ${outPath} (x${SCALE})`);
