// 主页卡片草图工具（2026-12-26,随主页天气卡 U17 一起做）:用固件同款字库把主页卡片（206×158）的几种版式
// 画成一张图——三张一排、几排例子竖拼,只出图、不动代码。用户要"先出图看下"的时候用它,改版式之前先给他挑。
// 字库解析和画字的做法照同目录的 page_preview.js 抄的（步进 = (adv_w + 8) >> 4,同 LVGL）;图标名 → 码位直接读
// components/app_js/app_js_ui.c 的 k_icons 表（单一事实源,那边加减图标这里不用改）。
//
// 用法:node tools/ui_preview/card_sketch.js <out.png> [版式代号]     默认代号 G;<out.png> 不写 = build/card_sketch.png;
//                                                                    只给一个参数且是代号（如 A）就当代号用、输出走默认路径
//   可用代号 A / D / E / F / G（A 那一组里含 B、C 两种版式;G = 定稿;传别的会报错）,是 2026-12-26 主页天气卡三轮草图留下来的（SCENES 里每个代号配几排例子）:
//     A          第一轮的一组,三排分别是 A / B / C（图标跟文字一排 / 图标跟着温度 / 紫外线跟在文字下面）
//     D / E / F  第二轮（大图标、天气文字挪到底下;换位;靠左 + 地名只留"·"前面）
//     G          定稿:温度 + 度号 + 图标 当成一组居中;四排 = 平常 / 最宽最挤 / 图标最窄和夜间 / 没有数据
//   每排 = 一整页主页 640×172 的三个槽。例子数据写死在 SCENES 里,要换例子改那里;
//   要给别的卡片出草图,照 card() 里加一种版式、再在 SCENES 里配例子。
// 和真机的差别:没有夜间层 / 页点,坐标是卡片自己的（卡片层铺满槽,槽在页面上的位置照 ui_home_cards.c 的
// SLOT_X / y=7）;地名截断按 198px 带"…"算（板上用的是同一个截断函数,WiFi 卡按 158px）——板上整串放得下就原样
// 显示,草图一律给"…"留位,175~198px 宽的地名草图会比真机多截一点;温度组居中没减首位数字的左留白,比真机偏右 1~5px。
const fs = require('fs'), path = require('path'), zlib = require('zlib');

const ROOT = path.join(__dirname, '..', '..');
const FONT_DIR = path.join(ROOT, 'components', 'app_ui', 'fonts');
const SLOT_W = 206, PAGE_W = 640, PAGE_H = 172;
const SCALE = 3;

const hexes = s => (s.match(/0x[0-9a-fA-F]+/g) || []).map(h => parseInt(h, 16));
const nums = s => (s.match(/0x[0-9a-fA-F]+|\d+/g) || []).map(h => /^0x/i.test(h) ? parseInt(h, 16) : Number(h));

function parseFont(name) {
    const src = fs.readFileSync(path.join(FONT_DIR, name), 'latin1');
    const body = re => { const m = src.match(re); return m ? m[1] : ''; };
    const list = nm => nums(body(new RegExp(nm + '\\[\\] = \\{([\\s\\S]*?)\\};')));
    const glyphs = [];
    for (const g of src.matchAll(/\{\.bitmap_index = (\d+), \.adv_w = (\d+), \.box_w = (\d+), \.box_h = (\d+), \.ofs_x = (-?\d+), \.ofs_y = (-?\d+)\}/g))
        glyphs.push(g.slice(1, 7).map(Number));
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

// 图标名 → 码位字符:读 app_js_ui.c 的 k_icons 表（{ "sun", 0xF185 } 这种行）
const ICONS = {};
for (const m of fs.readFileSync(path.join(ROOT, 'components', 'app_js', 'app_js_ui.c'), 'latin1')
        .matchAll(/\{\s*"([a-z0-9-]+)",\s*(0xF[0-9A-Fa-f]{3})\s*\}/g))
    ICONS[m[1]] = String.fromCodePoint(parseInt(m[2], 16));

const PALETTE = { bg: 0x080A0E, fg: 0xF3F5F7, dim: 0xA0A9B6, weak: 0x626D7B, sky: 0x65A8FF, orange: 0xF2A64A, divider: 0x1B2330 };
const T16 = parseFont('font_noto_sc_16.c'), T24 = parseFont('font_noto_sc_24.c'), T64 = parseFont('font_noto_num_64.c');
const I24 = parseFont('font_icon_24.c'), I48 = parseFont('font_icon_48.c');

// 64px 数字各自的左侧留白（同 weather.js 的 LB64）;负号 2
const LB64 = [3, 5, 2, 1, 1, 1, 3, 3, 2, 2];

function textW(s, font) {
    let w = 0;
    for (const ch of s) { const gid = font.cmap.get(ch.codePointAt(0)); w += gid ? ((font.glyphs[gid][1] + 8) >> 4) : 9; }
    return w;
}

// ---- 画布:整张草图(宽 640,几段竖拼),每个像素 RGB ----
let IMG, CW, CH;
function newCanvas(w, h) { CW = w; CH = h; IMG = Buffer.alloc(w * h * 3); }
function fill(x, y, w, h, rgb) {
    for (let yy = y; yy < y + h; yy++) for (let xx = x; xx < x + w; xx++) set(xx, yy, rgb);
}
function set(x, y, rgb) {
    if (x < 0 || x >= CW || y < 0 || y >= CH) return;
    const i = (y * CW + x) * 3;
    IMG[i] = rgb >> 16; IMG[i + 1] = (rgb >> 8) & 255; IMG[i + 2] = rgb & 255;
}
function blend(x, y, rgb, a) {
    if (x < 0 || x >= CW || y < 0 || y >= CH) return;
    const i = (y * CW + x) * 3, k = a / 255;
    IMG[i] += ((rgb >> 16) - IMG[i]) * k;
    IMG[i + 1] += (((rgb >> 8) & 255) - IMG[i + 1]) * k;
    IMG[i + 2] += ((rgb & 255) - IMG[i + 2]) * k;
}
// 画一行字:label 左上角在 (x, y),照 LVGL 的摆法(基线 = y + lineH - base);给了 alignRightTo 就靠它右对齐
function text(x, y, s, font, rgb, alignRightTo) {
    let pen = x;
    if (alignRightTo !== undefined) pen = alignRightTo - textW(s, font);
    const base = y + font.lineH - font.base;
    for (const ch of s) {
        const gid = font.cmap.get(ch.codePointAt(0));
        if (!gid) {
            for (let yy = 0; yy < font.lineH; yy++) for (let xx = 0; xx < 8; xx++)
                if (yy === 0 || yy === font.lineH - 1 || xx === 0 || xx === 7) blend(pen + xx, y + yy, 0xF06464, 255);
            pen += 9;
            continue;
        }
        const [idx, adv, bw, bh, gx, gy] = font.glyphs[gid];
        for (let yy = 0; yy < bh; yy++) for (let xx = 0; xx < bw; xx++) {
            const i = yy * bw + xx, b = font.bitmap[idx + (i >> 1)];
            const a = (i & 1) ? (b & 0x0F) : (b >> 4);
            if (a) blend(pen + gx + xx, base - gy - bh + yy, rgb, a * 17);
        }
        pen += (adv + 8) >> 4;
    }
}

// ---- 一张天气卡:X/Y = 槽在页面上的左上角(卡片层铺满槽,206×158) ----
// d = { name, temp, text, icon, rain, hum, uv }
function card(X, Y, variant, d) {
    const RIGHT = SLOT_W - 8;                   // 右侧留白后的右缘
    const temp = d.temp, neg = temp[0] === '-';
    const tw = [...temp].reduce((w, ch) => w + (ch === '-' ? 22 : 36), 0);   // 64px 等宽数字的宽
    const lb = !temp ? 0 : (neg ? 2 : LB64[temp[0].charCodeAt(0) - 48]);   // 没有数据（空串）时是 0
    const iconColor = d.icon === 'sun' ? PALETTE.orange : PALETTE.sky;

    // 地名:24px,淡色,和时钟卡的日期同位;放不下一行(198px)就截成"…"(同 WiFi 卡的热点名)。
    // F 起(用户 2026-12-26 定):只显示"·"前面那段——"驻马店 · 河南"只显示"驻马店";没有"·"的原样
    const shortName = (variant === 'F' || variant === 'G') ? d.name.split('·')[0].trim() : d.name;
    let nm = '';
    for (const ch of shortName) { if (textW(nm + ch, T24) + textW('…', T24) > RIGHT) break; nm += ch; }
    text(X + 4, Y + 12, nm.length < shortName.length ? nm + '…' : shortName, T24, PALETTE.dim);

    if (['D', 'E', 'F', 'G'].includes(variant)) {
        // 中间一行只有 大温度 + 48px 图标:D / E 靠右(图标在最右,温度在它左边 16px);
        // F 靠左(温度的墨迹落在 x5,度号紧跟,图标再隔 20px);
        // G 温度 + 度号 + 图标 当成一组,在卡片里水平居中（用户 2026-12-26："搞个中心对齐看下"）
        const iw = textW(ICONS[d.icon], I48);
        const ty = Y + 44;
        let ix, tx;
        if (variant === 'F') {
            tx = X + 5 - lb;
            ix = tx + tw + 1 + 9 + 20;
        } else if (variant === 'G') {
            tx = X + (SLOT_W - (tw + 1 + 9 + 20 + iw)) / 2;
            ix = tx + tw + 1 + 9 + 20;
        } else {
            ix = X + RIGHT - iw;
            tx = ix - 16 - tw - 1 - 9;
        }
        if (!temp) {
            // 还没有数据:大温度 "--"(淡色)居中、图标不显示;状态文字(淡色)放在天气现象那一格,底下其余清空
            text(X + (SLOT_W - textW('--', T64)) / 2, ty, '--', T64, PALETTE.dim);
            text(0, Y + 101, d.status, T24, PALETTE.dim, X + RIGHT);
            return;
        }
        text(tx, ty, temp, T64, PALETTE.fg);
        text(tx + tw + 1, ty + 2, '°', T24, PALETTE.fg);
        text(ix, ty, ICONS[d.icon], I48, iconColor);
        if (variant === 'D') {
            // 底下两行两列:左列 降水 / 湿度 上下对齐;右列 紫外线(第一行) / 天气文字 24px(第二行)
            text(X + 4, Y + 104, d.rain, T16, PALETTE.sky);
            text(0, Y + 104, d.uv, T16, PALETTE.sky, X + RIGHT);
            text(X + 4, Y + 128, d.hum, T16, PALETTE.dim);
            text(0, Y + 120, d.text, T24, PALETTE.fg, X + RIGHT);
        } else {
            // E / F / G 共用底下两行的位置（用户 2026-12-26 定:紫外线 ↔ 湿度 ↔ 天气文字 三个换位）
            //   降水(左上) / 天气文字 24px(右上) ; 紫外线(左下) / 湿度(右下)
            text(X + 4, Y + 104, d.rain, T16, PALETTE.sky);
            text(0, Y + 101, d.text, T24, PALETTE.fg, X + RIGHT);
            text(X + 4, Y + 128, d.uv, T16, PALETTE.sky);
            text(0, Y + 128, d.hum, T16, PALETTE.dim, X + RIGHT);
        }
        return;
    }

    // A / B / C(上一轮的三种,留着自己比)
    const ty = Y + 44;
    let tx, ix;
    if (variant === 'B') {
        ix = X + RIGHT - textW(ICONS[d.icon], I48);
        tx = ix - 16 - tw - 1 - 9;
    } else {
        tx = X + RIGHT - tw - 1 - 9;
    }
    text(tx, ty, temp, T64, PALETTE.fg);
    text(tx + tw + 1, ty + 2, '°', T24, PALETTE.fg);
    if (variant === 'B') {
        text(ix, ty, ICONS[d.icon], I48, iconColor);
        text(X + 4, ty + 25 - 15, d.text, T24, PALETTE.fg);
    } else {
        const ry = ty + 25 - 15;
        text(X + 4, ry, d.text, T24, PALETTE.fg);
        text(X + 4 + textW(d.text, T24) + 10, ry + 1, ICONS[d.icon], I24, iconColor);
    }
    const footY = Y + (variant === 'C' ? 128 : 104);
    text(X + 4, footY, d.rain, T16, PALETTE.sky);
    text(0, footY, d.hum, T16, PALETTE.dim, X + RIGHT);
    if (variant === 'C')
        text(X + 4, Y + 94, d.uv, T16, PALETTE.sky);
    else
        text(X + 4, Y + 128, d.uv, T16, PALETTE.sky);
}

function writePng(file) {
    const w = CW * SCALE, h = CH * SCALE, stride = w * 3 + 1;
    const raw = Buffer.alloc(stride * h);
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
        const si = ((y / SCALE | 0) * CW + (x / SCALE | 0)) * 3, di = y * stride + 1 + x * 3;
        raw[di] = IMG[si]; raw[di + 1] = IMG[si + 1]; raw[di + 2] = IMG[si + 2];
    }
    const chunk = (tag, data) => {
        const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
        const crc = Buffer.alloc(4); crc.writeUInt32BE(zlib.crc32(Buffer.concat([tag, data])));
        return Buffer.concat([len, tag, data, crc]);
    };
    const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 2;
    fs.writeFileSync(file, Buffer.concat([Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]),
        chunk(Buffer.from('IHDR'), ihdr), chunk(Buffer.from('IDAT'), zlib.deflateSync(raw, { level: 6 })), chunk(Buffer.from('IEND'), Buffer.alloc(0))]));
}

// ---- 内容(举例) ----
const SCENES = {
    G: [
        ['G 居中 · 平常的例子', 'G', [
            { name: '青浦区', temp: '2', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 31%', uv: '紫外线 弱' },
            { name: '兰州 · 甘肃', temp: '-7', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 61%', uv: '紫外线 中等' },
            { name: '驻马店 · 河南', temp: '12', text: '多云', icon: 'cloud-sun', rain: '降水 3.5mm', hum: '湿度 88%', uv: '紫外线 最弱' },
        ]],
        ['G 居中 · 最宽最挤（-15° / 最宽图标 / 最长文字）', 'G', [
            { name: '呼玛 · 黑龙江', temp: '-15', text: '多云', icon: 'cloud-sun', rain: '降水 12.5mm', hum: '湿度 100%', uv: '紫外线 最弱' },
            { name: '乌鲁木齐 · 新疆', temp: '-15', text: '毛毛雨', icon: 'cloud-rain', rain: '降水 128mm', hum: '湿度 100%', uv: '紫外线 很强' },
            { name: '北京', temp: '-3', text: '雷阵雨', icon: 'bolt', rain: '降水 99.5mm', hum: '湿度 100%', uv: '紫外线 强' },
        ]],
        ['G 居中 · 图标最窄 / 夜间', 'G', [
            { name: '杭州', temp: '3', text: '小雪', icon: 'snowflake', rain: '降水 2.0mm', hum: '湿度 95%', uv: '紫外线 最弱' },
            { name: '广州', temp: '5', text: '雾凇', icon: 'smog', rain: '降水 0.0mm', hum: '湿度 99%', uv: '紫外线 弱' },
            { name: '上海', temp: '8', text: '晴', icon: 'moon', rain: '降水 0.0mm', hum: '湿度 70%', uv: '紫外线 最弱' },
        ]],
        ['G 居中 · 还没有数据（开机 / 没联网 / 取失败）', 'G', [
            { name: '青浦区', temp: '', text: '', icon: 'sun', rain: '', hum: '', uv: '', status: '获取中…' },
            { name: '杭州', temp: '', text: '', icon: 'sun', rain: '', hum: '', uv: '', status: '联网后更新' },
            { name: '兰州 · 甘肃', temp: '', text: '', icon: 'sun', rain: '', hum: '', uv: '', status: '暂时拿不到天气' },
        ]],
    ],
    F: [
        ['F 平常的例子（温度和图标靠左；地名只留"·"前面）', 'F', [
            { name: '青浦区', temp: '2', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 31%', uv: '紫外线 弱' },
            { name: '兰州 · 甘肃', temp: '-7', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 61%', uv: '紫外线 中等' },
            { name: '驻马店 · 河南', temp: '12', text: '多云', icon: 'cloud-sun', rain: '降水 3.5mm', hum: '湿度 88%', uv: '紫外线 最弱' },
        ]],
        ['F 最容易挤的例子（-15° / 最宽图标 / 最长文字 / 湿度 100%）', 'F', [
            { name: '呼玛 · 黑龙江', temp: '-15', text: '毛毛雨', icon: 'cloud-rain', rain: '降水 12.5mm', hum: '湿度 100%', uv: '紫外线 最弱' },
            { name: '乌鲁木齐 · 新疆', temp: '-15', text: '多云', icon: 'cloud-sun', rain: '降水 128mm', hum: '湿度 100%', uv: '紫外线 很强' },
            { name: '黑龙江省驻马店市驿城区', temp: '-15', text: '雷阵雨', icon: 'bolt', rain: '降水 99.5mm', hum: '湿度 100%', uv: '紫外线 强' },
        ]],
    ],
    E: [
        ['E 平常的例子', 'E', [
            { name: '青浦区', temp: '2', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 31%', uv: '紫外线 弱' },
            { name: '兰州 · 甘肃', temp: '-7', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 61%', uv: '紫外线 中等' },
            { name: '驻马店 · 河南', temp: '12', text: '多云', icon: 'cloud-sun', rain: '降水 3.5mm', hum: '湿度 88%', uv: '紫外线 最弱' },
        ]],
        ['E 最容易挤的例子（-15° / 最宽图标 / 最长文字 / 湿度 100%）', 'E', [
            { name: '呼玛 · 黑龙江', temp: '-15', text: '毛毛雨', icon: 'cloud-rain', rain: '降水 12.5mm', hum: '湿度 100%', uv: '紫外线 最弱' },
            { name: '乌鲁木齐 · 新疆', temp: '-15', text: '多云', icon: 'cloud-sun', rain: '降水 128mm', hum: '湿度 100%', uv: '紫外线 很强' },
            { name: '驻马店 · 河南省驻马店', temp: '-15', text: '雷阵雨', icon: 'bolt', rain: '降水 99.5mm', hum: '湿度 100%', uv: '紫外线 强' },
        ]],
    ],
    A: [
        ['A：图标跟天气文字一排，温度靠右；紫外线单独一行', 'A', [
            { name: '青浦区', temp: '2', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 31%', uv: '紫外线 弱' },
            { name: '兰州 · 甘肃', temp: '-7', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 61%', uv: '紫外线 中等' },
            { name: '驻马店 · 河南', temp: '12', text: '多云', icon: 'cloud-sun', rain: '降水 3.5mm', hum: '湿度 88%', uv: '紫外线 最弱' },
        ]],
        ['B：图标跟着温度靠右，天气文字在左；紫外线单独一行', 'B', [
            { name: '青浦区', temp: '2', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 31%', uv: '紫外线 弱' },
            { name: '兰州 · 甘肃', temp: '-7', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 61%', uv: '紫外线 中等' },
            { name: '驻马店 · 河南', temp: '12', text: '多云', icon: 'cloud-sun', rain: '降水 3.5mm', hum: '湿度 88%', uv: '紫外线 最弱' },
        ]],
        ['C：同 A，但紫外线紧跟在天气文字下面（底下那一行不变）', 'C', [
            { name: '青浦区', temp: '2', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 31%', uv: '紫外线 弱' },
            { name: '兰州 · 甘肃', temp: '-7', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 61%', uv: '紫外线 中等' },
            { name: '驻马店 · 河南', temp: '12', text: '多云', icon: 'cloud-sun', rain: '降水 3.5mm', hum: '湿度 88%', uv: '紫外线 最弱' },
        ]],
    ],
    D: [
        ['D 平常的例子', 'D', [
            { name: '青浦区', temp: '2', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 31%', uv: '紫外线 弱' },
            { name: '兰州 · 甘肃', temp: '-7', text: '晴', icon: 'sun', rain: '降水 0.0mm', hum: '湿度 61%', uv: '紫外线 中等' },
            { name: '驻马店 · 河南', temp: '12', text: '多云', icon: 'cloud-sun', rain: '降水 3.5mm', hum: '湿度 88%', uv: '紫外线 最弱' },
        ]],
        ['D 最容易挤的例子（-15° / 最宽图标 / 最长文字 / 湿度 100%）', 'D', [
            { name: '呼玛 · 黑龙江', temp: '-15', text: '毛毛雨', icon: 'cloud-rain', rain: '降水 12.5mm', hum: '湿度 100%', uv: '紫外线 最弱' },
            { name: '乌鲁木齐 · 新疆', temp: '-15', text: '多云', icon: 'cloud-sun', rain: '降水 128.0mm', hum: '湿度 100%', uv: '紫外线 很强' },
            { name: '驻马店 · 河南省驻马店', temp: '-15', text: '雷阵雨', icon: 'bolt', rain: '降水 0.0mm', hum: '湿度 100%', uv: '紫外线 强' },
        ]],
    ],
};

// 两个参数都是位置参数（<out.png> 在前）;只给一个、而它正好是代号时当代号用,输出走默认路径
const a2 = process.argv[2];
const onlyCode = a2 !== undefined && process.argv[3] === undefined && Object.prototype.hasOwnProperty.call(SCENES, a2);
const which = process.argv[3] || (onlyCode ? a2 : null) || 'G';
const scenes = SCENES[which];
const HEAD = 36, GAP = 12;
newCanvas(PAGE_W, scenes.length * (HEAD + PAGE_H + GAP));
fill(0, 0, CW, CH, 0x20242C);
scenes.forEach(([title, variant, data], n) => {
    const oy = n * (HEAD + PAGE_H + GAP);
    fill(0, oy, PAGE_W, HEAD, 0x000000);
    text(10, oy + 4, title, T24, PALETTE.fg);
    fill(0, oy + HEAD, PAGE_W, PAGE_H, PALETTE.bg);
    for (let i = 0; i < 3; i++) {
        card(8 + i * (SLOT_W + 6), oy + HEAD + 7, variant, data[i]);
        if (i < 2) fill(8 + (i + 1) * (SLOT_W + 6) - 3, oy + HEAD + 14, 1, 144, PALETTE.divider);
    }
});

const out = (onlyCode ? '' : a2) || 'build/card_sketch.png';
writePng(out);
console.log('-> ' + out + ' (' + CW + 'x' + CH + ' @x' + SCALE + ')');
