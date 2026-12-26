// LocalLife 天气页 —— 内嵌的天气页脚本 weather.js（编进固件;2026-12-25 起不再有板上覆盖的那份,
// 自定义界面走 /store/js/custom0~3.js 的 4 个槽位）
//
// 一个地点一屏（2026-12-25）:运行时开机起 4 个天气实例（wx0~wx3）,每个实例跑的就是这一份脚本,
// 各自按 ui.slot（0~3）在地点库里认领"第 ui.slot 个开着显示的地点";认不到的实例空转——不取数,
// 它那一页也不在导航里（页数由 C 按地点库排）。每个实例的 store 是自己一个目录,缓存互不干扰。
//
// 数据源 Open-Meteo:不用注册、不用 key（非商用免费;数据 CC BY 4.0,要求署名——产品化前要留意,
// 见 设计/天气数据源选型.md）。
// 版式（2026-12-23 第四版,真机上看第三版左下太挤后定的简化版）:整页 640×172 都归本脚本,页面上没有标题。
//   左栏 = 地名 / 当前温度 + 图标 / 湿度;左栏和分界线之间一列（24px）= 最高温 / 天气现象 / 最低温;
//   右栏 = 未来 5 个小时（时 / 48px 图标 / 温度 / 降雨概率）,一直铺到屏幕最右边;
//   在右栏上下滑切到"未来 5 天"（星期 / 48px 图标 / 最高 / 最低）,再滑切回来（2026-12-24）。
//   第三版左下的体感和日出日落这一版不显示了。
// 主页的天气卡（2026-12-26）:这一屏每次拿到数据、或者没有数据时状态变了,就把摘要交给主页（report → ui.homeCard）;
//   主页一个显示的地点一张卡,卡上的降水量是今天的累计降水（毫米）、紫外线是今天的最大紫外线指数（按等级）;
//   卡上的地名只留"·"前面那段（"驻马店 · 河南"只显示"驻马店"）,这一页的地名仍是全名。
// C 在这一页什么都不画,只管导航和页点。接口说明见 设计/JS运行时与脚本接口.md。
// 所有回调都在 JS 任务里跑,别写死循环（单次超 1 秒会被中断）。

// ---- 地点 ----
// 板上有地点库（设备管理页存的 store 键 locs:[{ n 地名, la 纬度, lo 经度, s 是否显示 }]）时,
// 这一屏显示其中第 ui.slot 个开着"显示"的地点;地点库一个都没开显示时,第 0 屏用下面这个默认地点,
// 第 1~3 屏空转。认不到地点（home === null）就不取数、不显示。
// 坐标两位小数——拼出来的网址不能超过 239 字节。
const HOME = { name: '杭州 · 西湖区', lat: 30.27, lon: 120.13 };
const SLOT = ui.slot;  // 这一屏是第几屏（0~3）= 认领第几个开着显示的地点
let home = null;       // 当前这个地点,开机时按地点库定（见"地点库"一节）;null = 这一屏空转
let gen = 0;           // 换一次地点加一:在途的那两次取数是旧地点的,回来时对不上就丢掉

const REFRESH_MS = 30 * 60 * 1000;                        // 有数据后多久刷新一次
const RETRY_MS = [2 * 60 * 1000, 5 * 60 * 1000, 10 * 60 * 1000];   // 取失败后越退越久
const KEY_MAIN = 'wx', KEY_DAY = 'wxd', KEY_LOC = 'wxloc';   // 缓存键（store,单个值上限 4000 字节）;wxloc 记前两份是哪个地点的
const KEY_LOCS = 'locs';                                 // 地点库在 store 里的键（设备管理页写,脚本只读）
// 两次取数。主数据那次的网址 218 字节,离运行时的 239 字节上限只差一点——再往 current / hourly 里加字段放不下,
// 未来 5 天另起一次请求（网址约 188 字节;今天 = 第 0 条,左栏的最高 / 最低温和主页天气卡的降水量、紫外线都从它来。
// 2026-12-24 之前这次请求只要今昨两天的最高最低温;2026-12-26 加了 precipitation_sum = 当天累计降水,毫米,
// 和 uv_index_max = 当天最大紫外线指数）
const MAIN_Q = '&current=temperature_2m,relative_humidity_2m,weather_code' +
               '&hourly=temperature_2m,weather_code,precipitation_probability&forecast_days=2&timezone=auto';
const DAY_Q = '&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_sum,uv_index_max&forecast_days=5&timezone=auto';

// WMO 天气码 → [中文, 白天图标, 夜间图标]。夜间图标省略时与白天相同。
// 中文最多三个字:天气现象那一格只有 184..290 宽;而且只能用字库里有的字（GB2312 全集,2026-12-26 起;之前只有一级字,
// 48 的"雾凇"曾因此临时写成"冻雾",字库扩完当天改回）;加文案前用 tools/fonts/glyph_preview.py 核一下）
const WMO = {
  0: ['晴', 'sun', 'moon'], 1: ['少云', 'cloud-sun', 'moon'], 2: ['多云', 'cloud-sun', 'cloud'],
  3: ['阴', 'cloud'],
  45: ['雾', 'smog'], 48: ['雾凇', 'smog'],
  51: ['毛毛雨', 'cloud-rain'], 53: ['毛毛雨', 'cloud-rain'], 55: ['毛毛雨', 'cloud-showers-heavy'],
  56: ['冻雨', 'cloud-rain'], 57: ['冻雨', 'cloud-showers-heavy'],
  61: ['小雨', 'cloud-rain'], 63: ['中雨', 'cloud-rain'], 65: ['大雨', 'cloud-showers-heavy'],
  66: ['冻雨', 'cloud-rain'], 67: ['冻雨', 'cloud-showers-heavy'],
  71: ['小雪', 'snowflake'], 73: ['中雪', 'snowflake'], 75: ['大雪', 'snowflake'], 77: ['雪粒', 'snowflake'],
  80: ['阵雨', 'cloud-sun-rain', 'cloud-rain'], 81: ['阵雨', 'cloud-sun-rain', 'cloud-rain'],
  82: ['强阵雨', 'cloud-showers-heavy'], 85: ['阵雪', 'snowflake'], 86: ['阵雪', 'snowflake'],
  95: ['雷阵雨', 'bolt'], 96: ['雷阵雨', 'bolt'], 99: ['雷阵雨', 'bolt'],
};

// 图标的步进宽按 24px 记（px）;本页图标都是 48px,步进正好是表里的两倍,居中只减一个 24px 的
const ADV24 = {
  'sun': 24, 'moon': 24, 'cloud-sun': 30, 'cloud': 30, 'cloud-rain': 24,
  'cloud-showers-heavy': 24, 'cloud-sun-rain': 27, 'snowflake': 21, 'smog': 30, 'bolt': 15,
};

// ---- 小工具 ----

function r0(t) { const v = Math.round(t); return v === 0 ? 0 : v; }       // 不要 "-0"
// 数值带上单位;这一家没给的字段显示 "--"
function num(v, unit) { return (v === null || v === undefined) ? '--' : r0(v) + unit; }
function pad(n) { return n < 10 ? '0' + n : '' + n; }
function parseJson(s) { try { return s ? JSON.parse(s) : null; } catch (e) { return null; } }
function isNight(t) { const h = Number(t.slice(11, 13)); return h < 6 || h >= 18; }   // 按数据自带的当地时间算
function wmo(code, night) {
  const w = WMO[code] || ['未知', 'cloud'];
  return { text: w[0], icon: night ? (w[2] || w[1]) : w[1] };
}
// 16px 字的宽度:汉字（含全角标点）16、数字 9、度号 6、负号 6、百分号 15、空格 4（LVGL 把每个字的步进取成整像素）。
// 只用来给"汉字 + 数字 + 百分号"这类短句居中;英文字母不在表里
function w16(s) {
  let w = 0;
  for (let i = 0; i < s.length; i++) {
    const c = s.charCodeAt(i);
    w += c > 0x2E80 ? 16 : (c === 0xB0 ? 6 : (c === 45 ? 6 : (c === 37 ? 15 : (c === 32 ? 4 : 9))));
  }
  return w;
}
// 24px 字的宽度:汉字 24、数字 13、度号 9、负号 8
function w24(s) {
  let w = 0;
  for (let i = 0; i < s.length; i++) {
    const c = s.charCodeAt(i);
    w += c > 0x2E80 ? 24 : (c === 0xB0 ? 9 : (c === 45 ? 8 : 13));
  }
  return w;
}
function tempWidth(s) { return (s.length - (s[0] === '-' ? 1 : 0)) * 36 + (s[0] === '-' ? 22 : 0); }   // 64px 等宽数字:每个 36、负号 22
// 当前这一小时在逐小时数组的下标:按"日期 T 小时"对上;对不上就当第 0 个
function hourIndex(times, now) {
  for (let i = 0; i < times.length; i++) {
    if (times[i].slice(0, 13) === now.slice(0, 13)) return i;
  }
  return 0;
}
// 未来 5 天:每天 { date, code 天气码, lo, hi, rain 当天累计降水（毫米）, uv 当天最大紫外线指数 },哪一项数据源没给
// 就是 null;今天 = 第 0 条。不满 5 条的当没有（2026-12-24 之前的缓存只有今昨两天,格式对不上;2026-12-26 之前的
// 缓存没有 rain / uv,主页卡片上显示 "--"）
function parseDays(d) {
  const a = d && d.daily;
  if (!a || !a.time || a.time.length < 5) return null;
  const out = [];
  for (let i = 0; i < 5; i++) {
    if (typeof a.time[i] !== 'string') return null;
    const pick = (arr) => (arr && typeof arr[i] === 'number') ? arr[i] : null;
    out.push({ date: a.time[i], code: pick(a.weather_code), lo: pick(a.temperature_2m_min), hi: pick(a.temperature_2m_max),
               rain: pick(a.precipitation_sum), uv: pick(a.uv_index_max) });
  }
  return out;
}
const WEEK = ['周日', '周一', '周二', '周三', '周四', '周五', '周六'];
// 第 0 天写"今天",其余按日期算星期（日期后面补个正午,免得跨时区算到前一天）
function weekday(date, k) {
  if (k === 0) return '今天';
  const w = WEEK[new Date(date + 'T12:00:00').getDay()];
  return w === undefined ? '--' : w;
}

// ---- 地点库 ----
// 第 SLOT 个开着"显示"的地点（按库里顺序数,0 起）;库不对（没存过、不是数组、条目缺字段）当没有。
// 第 0 屏一个都认不到时用默认地点;别的屏认不到返回 null（空转）
function pickHome() {
  const list = parseJson(store.get(KEY_LOCS));
  if (Array.isArray(list)) {
    let k = 0;
    for (let i = 0; i < list.length; i++) {
      const l = list[i];
      if (l && l.s && typeof l.n === 'string' && l.n &&
          typeof l.la === 'number' && typeof l.lo === 'number') {
        if (k++ === SLOT) return { name: l.n, lat: l.la, lon: l.lo };
      }
    }
  }
  return SLOT === 0 ? HOME : null;
}
function sameLoc(a, b) { return (a && b) ? (a.lat === b.lat && a.lon === b.lon) : (a === b); }   // 两个都空 = 没变（空转的屏还是空转）
// 地名只有左栏顶上那一行（到分界线 270px,16px 字）:超出的不要
function fitName(s) {
  let out = '';
  for (let i = 0; i < s.length && w16(out + s[i]) <= 270; i++) out += s[i];
  return out;
}
// 当前地点的天气网址前缀
function base() {
  return 'https://api.open-meteo.com/v1/forecast?latitude=' + home.lat + '&longitude=' + home.lon;
}
home = pickHome();
console.log('slot ' + SLOT + (home ? ' -> ' + home.name : ' idle (no location)'));

// ---- 界面框架（开机建一次,之后只改文字 / 图标 / 位置）----
// 坐标以整页（640×172）左上角为原点
const DIV = 0x1B2330;                                    // 分隔线,同主页槽缝
const SPLIT = 290;                                       // 左右两栏的分隔线;右栏 = 290..640 五等分
const COLX = [325, 395, 465, 535, 605];                  // 右栏五列的中心
const ROW_TOP = 14;                                      // 第一行（地名 / 小时）的 y
const ICO_Y = 42, TEMP_Y = 96, RAIN_Y = 130;             // 右栏下面三行:48px 图标 / 温度 / 降雨概率
const LEFT = 14;                                         // 左栏的左缘:地名、大温度、湿度都从这条线起
const BIG_Y = 53;                                        // 左栏大温度一行（图标同）;它和上下两行之间各留 23
const HUM_Y = 126;                                       // 左栏湿度一行,16px
const STATUS_X = 80;                                     // 没有数据时状态文字放这儿:大温度的 "--" 右边
// 左栏和分界线之间竖着三行 24px:标签在 ROW_L,值在 VAL_X。首行对齐地名,中行对齐大温度,末行对齐湿度那一行。
// 值最宽是"最低 -15°"（43px,到 283）;图标最宽（-12° + 雪花）到 168,离标签还有 16
const ROW_L = 184, VAL_X = 240;
const HI_Y = 10, COND_Y = 63, LO_Y = 121;
// 64px 数字各自的左侧留白（字形左缘到墨迹,像素）:大温度按它往左挪一点,首位数字换了左缘也不会跳
const LB64 = [3, 5, 2, 1, 1, 1, 3, 3, 2, 2];

ui.rect({ x: SPLIT, y: 16, w: 1, h: 140, color: DIV });
const nameL = ui.label({ x: LEFT, y: ROW_TOP, text: home ? fitName(home.name) : '', color: 'dim', font: 16 });   // 地名（换地点时改）

const TEMP_X0 = 12, DEG_X0 = 60, ICON_X0 = 120;      // 没有数据时大温度 / 度号 / 图标的位置（blank 回到这里）
const temp = ui.label({ x: TEMP_X0, y: BIG_Y, text: '--', font: 64, color: 'dim' });   // 当前温度,64px 数字
const deg = ui.label({ x: DEG_X0, y: BIG_Y + 2, text: '°' });                           // 上标度号,跟着数字右侧挪
// 大图标先藏着:没有数据的时候它还停在左边的位置上,会把"获取中…"那行状态文字压住（2026-12-24）
const bigIcon = ui.icon({ x: ICON_X0, y: BIG_Y, name: 'sun', size: 48, color: 'orange', hidden: true });
const cond = ui.label({ x: STATUS_X, y: COND_Y, text: '', color: 'dim' });        // 天气现象,24px;没有数据时先放状态文字
const humV = ui.label({ x: LEFT, y: HUM_Y, text: '', color: 'dim', font: 16 });   // 湿度,16px

ui.label({ x: ROW_L, y: HI_Y, text: '最高', color: 'weak' });
const hiV = ui.label({ x: VAL_X, y: HI_Y, text: '--', color: 'fg' });
ui.label({ x: ROW_L, y: LO_Y, text: '最低', color: 'weak' });
const loV = ui.label({ x: VAL_X, y: LO_Y, text: '--', color: 'fg' });

// 右栏 5 列,两种视图共用同一组控件:第一行 = 小时 / 星期（16px）,48px 图标,24px 一行 = 温度 / 最高,
// 最下一行 = 降雨概率 / 最低（16px）
const cols = [];
for (let i = 0; i < 5; i++) {
  cols[i] = {
    h: ui.label({ x: COLX[i] - 18, y: ROW_TOP, text: '', color: 'dim', font: 16 }),
    ic: ui.icon({ x: COLX[i] - 24, y: ICO_Y, name: 'sun', size: 48, color: 'sky' }),
    t: ui.label({ x: COLX[i] - 18, y: TEMP_Y, text: '', color: 'fg' }),
    p: ui.label({ x: COLX[i] - 12, y: RAIN_Y, text: '', color: 'sky', font: 16 }),
  };
}

// ---- 刷新 ----

let busy = false;          // 主请求在途
let fresh = false;         // 手上有没有能显示的数据
let fails = 0;             // 连续失败次数（决定退避多久）
let last = null;           // 最近一份主数据（判 5 天缓存的"今天"对不对）
let days = null;           // 未来 5 天:[{ date, code, lo, hi, rain, uv }],今天 = [0]
let rightMode = 'hours';   // 右栏现在显示哪种:'hours' 未来 5 个小时 / 'days' 未来 5 天
let statusText = '';       // 还没有数据时天气现象那一格放的状态文字（主页的天气卡也拿它去显示）

function iconColor(name) {
  return name === 'sun' ? 'orange' : (name === 'moon' ? 'dim' : 'sky');
}

function renderMain(d) {
  const c = d.current, w = wmo(c.weather_code, isNight(c.time));
  const s = '' + r0(c.temperature_2m);
  const tx = LEFT - (s[0] === '-' ? 2 : LB64[Number(s[0])]);    // 墨迹的左缘落在 LEFT 上,首位是 1 还是 8 都不跳
  const ix = tx + tempWidth(s) + 20;                            // 图标紧跟着度号（度号占 9,再留 10）
  ui.set_text(temp, s);
  ui.set_color(temp, 'fg');
  ui.set_pos(temp, tx, BIG_Y);
  ui.set_pos(deg, tx + tempWidth(s) + 1, BIG_Y + 2);
  ui.set_icon(bigIcon, w.icon);
  ui.set_color(bigIcon, iconColor(w.icon));
  ui.set_pos(bigIcon, ix, BIG_Y);
  ui.show(bigIcon);
  ui.set_text(cond, w.text);
  ui.set_color(cond, 'fg');
  ui.set_pos(cond, ROW_L, COND_Y);                              // 有数据了天气现象回到右边那一列的中间行
  ui.set_text(humV, '湿度 ' + num(c.relative_humidity_2m, '%'));

  last = d;
  renderRight();
  report();
}

// ---- 右栏 ----

// 按 rightMode 画右栏
function renderRight() {
  if (rightMode === 'days') renderDays(); else renderHours();
}

function clearCols() {
  for (let k = 0; k < 5; k++) {
    ui.set_text(cols[k].h, '');
    ui.set_text(cols[k].t, '');
    ui.set_text(cols[k].p, '');
  }
}

// 未来 5 个小时。还没有主数据时只是清空,图标照旧露着（开机没缓存时右栏就是几个晴图标）——
// 切过"未来 5 天"再切回来,图标是被藏着的,这里要放出来
function renderHours() {
  clearCols();
  if (!last) {
    for (let k = 0; k < 5; k++) ui.show(cols[k].ic);
    return;
  }
  const d = last, c = d.current;
  const h = d.hourly, i0 = hourIndex(h.time, c.time);
  for (let k = 0; k < 5 && i0 + k < h.time.length; k++) {
    const i = i0 + k, hw = wmo(h.weather_code[i], isNight(h.time[i]));
    const hs = pad(Number(h.time[i].slice(11, 13))) + '时';
    const ts = num(h.temperature_2m[i], '°');
    // 降雨概率每小时都显示（0% 也显示）。图标来自天气码、概率来自集合预报,是数据源各算各的,这里不强行让它们一致
    const pp = h.precipitation_probability ? h.precipitation_probability[i] : null;
    const ps = (pp === null || pp === undefined) ? '' : r0(pp) + '%';
    ui.set_text(cols[k].h, hs);
    ui.set_pos(cols[k].h, Math.round(COLX[k] - w16(hs) / 2), ROW_TOP);
    ui.set_icon(cols[k].ic, hw.icon);
    ui.set_pos(cols[k].ic, Math.round(COLX[k] - ADV24[hw.icon]), ICO_Y);   // 48px 图标的步进是 24px 的两倍,居中只减一个 24px 的
    ui.show(cols[k].ic);
    ui.set_text(cols[k].t, ts);
    ui.set_pos(cols[k].t, Math.round(COLX[k] - w24(ts) / 2), TEMP_Y);
    ui.set_text(cols[k].p, ps);
    ui.set_pos(cols[k].p, Math.round(COLX[k] - w16(ps) / 2), RAIN_Y);
    ui.set_color(cols[k].p, 'sky');
  }
}

// 未来 5 天:星期 / 48px 图标 / 最高（24px）/ 最低（16px）,不放降雨概率。还没有 5 天数据时两行温度留 "--"、图标藏起来
function renderDays() {
  for (let k = 0; k < 5; k++) {
    const e = days && days[k];
    const ws = e ? weekday(e.date, k) : '';
    const hi = e ? num(e.hi, '°') : '--';
    const lo = e ? num(e.lo, '°') : '--';
    ui.set_text(cols[k].h, ws);
    ui.set_pos(cols[k].h, Math.round(COLX[k] - w16(ws) / 2), ROW_TOP);
    if (e && e.code !== null) {
      const w = wmo(e.code, false);
      ui.set_icon(cols[k].ic, w.icon);
      ui.set_pos(cols[k].ic, Math.round(COLX[k] - ADV24[w.icon]), ICO_Y);
      ui.show(cols[k].ic);
    } else {
      ui.hide(cols[k].ic);
    }
    ui.set_text(cols[k].t, hi);
    ui.set_pos(cols[k].t, Math.round(COLX[k] - w24(hi) / 2), TEMP_Y);
    ui.set_text(cols[k].p, lo);
    ui.set_pos(cols[k].p, Math.round(COLX[k] - w16(lo) / 2), RAIN_Y);
    ui.set_color(cols[k].p, 'dim');
  }
}

// 左栏那两格 = 今天的最高 / 最低（5 天里的第 0 条）。5 天数据比主数据晚到,主页卡片上的降水量和紫外线跟着这一步才有
function renderToday() {
  const t = days && days[0];
  ui.set_text(hiV, t ? num(t.hi, '°') : '--');
  ui.set_text(loV, t ? num(t.lo, '°') : '--');
  report();
}

function setStatus(text) {             // 还没有数据时,天气现象那一格拿来放状态,挪到大温度的 "--" 右边
  statusText = text;
  ui.set_text(cond, text);
  ui.set_color(cond, 'dim');
  ui.set_pos(cond, STATUS_X, COND_Y);
  report();
}

// ---- 主页的天气卡（2026-12-26）----
// 把这一屏的摘要交给主页:主页一个显示的地点一张卡,第 ui.slot 张对应这一屏（空转的屏没有卡,不交）。
// 有数据 = 地名 / 当前温度 / 图标 / 天气现象 / 降水量 / 紫外线 / 湿度;没有数据 = 地名 + 状态文字那一句。
// 数据或状态一变就再交一次（拿到数据、状态变了、5 天数据到了、改了地名）;卡片由主页自己画,最多晚 1 秒
function shortName(s) {
  // 卡片上的地名只留"·"前面那段（"驻马店 · 河南" → "驻马店";用户 2026-12-26 定）,没有"·"的原样
  const i = s.indexOf('·');
  return (i < 0 ? s : s.slice(0, i)).trim();
}
function rainText(t) {
  // 今天累计降水（毫米）:不满 100 带一位小数,满 100 只留整数（卡片那一格放不下"降水 128.0mm"）;
  // 5 天数据还没到 / 这一家没给 = "--"
  const v = t ? t.rain : null;
  if (v === null || v === undefined) return '降水 --';
  return '降水 ' + (v >= 100 ? '' + Math.round(v) : v.toFixed(1)) + 'mm';
}
// 紫外线指数（WHO 的分档）→ 等级:0~2 最弱、3~4 弱、5~6 中等、7~9 强、10 以上 很强
const UV_LEVELS = [[3, '最弱'], [5, '弱'], [7, '中等'], [10, '强']];
function uvText(t) {
  const v = t ? t.uv : null;
  if (v === null || v === undefined) return '紫外线 --';
  let s = '很强';
  for (let i = 0; i < UV_LEVELS.length; i++) {
    if (v < UV_LEVELS[i][0]) { s = UV_LEVELS[i][1]; break; }
  }
  return '紫外线 ' + s;
}
function report() {
  if (!home) return;
  if (!last) { ui.homeCard({ name: shortName(home.name), status: statusText }); return; }
  const c = last.current, w = wmo(c.weather_code, isNight(c.time));
  ui.homeCard({ name: shortName(home.name), temp: r0(c.temperature_2m), icon: w.icon, color: iconColor(w.icon),
                text: w.text, rain: rainText(days ? days[0] : null), uv: uvText(days ? days[0] : null),
                hum: '湿度 ' + num(c.relative_humidity_2m, '%') });
}

function onFail(err) {
  console.log('weather failed: ' + err);
  if (!fresh) setStatus('暂时拿不到天气');
  sys.setTimeout(refresh, RETRY_MS[Math.min(fails, RETRY_MS.length - 1)]);
  fails++;
}

// 清掉主数据那一屏的值,回到"还没有数据"的样子（换地点时旧地点的数不能留着）
// 调用前先把 last / days 置空,右栏跟着回到"没有数据"的样子
function blank() {
  ui.set_text(temp, '--');
  ui.set_color(temp, 'dim');
  ui.set_pos(temp, TEMP_X0, BIG_Y);
  ui.set_pos(deg, DEG_X0, BIG_Y + 2);
  ui.hide(bigIcon);
  ui.set_text(humV, '');
  renderToday();
  renderRight();
}

// 换地点:旧地点的数和缓存都不留,清屏重取。nh 为 null = 这一屏的地点被摘掉了,空转
function switchHome(nh) {
  home = nh;
  gen++;
  fresh = false;
  days = null;
  last = null;
  fails = 0;
  blank();
  if (!home) {
    ui.set_text(nameL, '');
    console.log('location -> (none, idle)');
    return;
  }
  ui.set_text(nameL, fitName(home.name));
  setStatus('获取中…');
  console.log('location -> ' + home.name);
  refresh();
}

function refresh() {
  if (busy) return;
  // 地点库变了而事件没送到时,这里兜底:和手上这个地点不一样就换过去,由那儿重新取
  const nh = pickHome();
  if (!sameLoc(nh, home)) { switchHome(nh); return; }
  if (!home) return;                       // 这一屏空转:没有地点,不取
  if (net.state() !== 2) {
    if (!fresh) setStatus('联网后更新');
    return;
  }
  busy = true;
  if (!fresh) setStatus('获取中…');
  const g = gen;   // 这次取数属于当前这个地点;回来时地点已经换了就不要
  // 两个请求一前一后发出。net.fetch 返回 false（这一下没发出去）时不会有回调,主请求的 busy 要自己收回来;
  // 名额满了（同时在途最多 8 个,别的屏同一刻也在取）它会抛异常,也按"这次没发出去"走退避重试
  let sent = false;
  try { sent = net.fetch(base() + MAIN_Q, function (err, body) {
    busy = false;
    if (g !== gen) { if (!fresh) refresh(); return; }   // 旧地点的:丢掉;手上没数据就按新地点再取
    if (err) { onFail(err); return; }
    const d = parseJson(body);
    if (!d || !d.current || typeof d.current.temperature_2m !== 'number' || !d.hourly || !d.hourly.time) {
      onFail('bad data');
      return;
    }
    fails = 0;
    fresh = true;
    store.set(KEY_LOC, JSON.stringify({ lat: home.lat, lon: home.lon }));   // 先记这份缓存是谁的,再存缓存
    store.set(KEY_MAIN, body);           // 异步落盘,下次开机先显示它
    renderMain(d);
    console.log('weather ok: ' + r0(d.current.temperature_2m) + 'C, code ' + d.current.weather_code + ', body ' + body.length);
  }); } catch (e) { console.log('fetch threw: ' + e); }
  if (!sent) {
    busy = false;
    onFail('offline');
    return;
  }
  // 5 天数据只是锦上添花:失败了不重试（名额满了抛异常也一样）,旧值留着,等下一轮
  try { net.fetch(base() + DAY_Q, function (err, body) {
    if (g !== gen) return;
    if (err) { console.log('days failed: ' + err); return; }
    const p = parseDays(parseJson(body));
    if (!p) { console.log('days: bad data'); return; }
    days = p;
    store.set(KEY_DAY, body);
    renderToday();
    if (rightMode === 'days') renderDays();
  }); } catch (e) { console.log('days fetch threw: ' + e); }
}

// ---- 开机:地点已按地点库定好;先显示上次存的那份（是当前这个地点的才用）,再联网刷新 ----

const cachedLoc = parseJson(store.get(KEY_LOC));
const cached = (home && cachedLoc && sameLoc(cachedLoc, home)) ? store.get(KEY_MAIN) : null;   // 空转的屏不用缓存
if (cached) {
  const d = parseJson(cached);
  if (d && d.current && d.hourly) {
    renderMain(d);
    fresh = true;
    console.log('weather shown from cache');
  }
}
const cachedD = fresh ? store.get(KEY_DAY) : null;   // 主缓存没用上,5 天缓存也就不是这个地点的
if (cachedD) days = parseDays(parseJson(cachedD));
if (days && last && days[0].date !== last.current.time.slice(0, 10)) days = null;   // 起头那天不是今天（存的是别的日子的）,不要
renderToday();               // 没有 5 天数据时两格先留 "--"
if (!fresh) setStatus('获取中…');

// 开机错峰取数:有缓存的屏立刻刷;没缓存的屏按屏号错开 STAGGER_MS 再取——几个屏同一刻各发两个 HTTPS,
// 刚连上的网还没稳（2026-12-25 实测:两屏同一刻发 4 个,开机头几秒里两个握手超时、两个响应超时）。
// 只有开机的第一次走这里;之后 30 分钟一轮各屏自己计时,本来就错开着
const STAGGER_MS = 2000;
function kick() {
  if (fresh || SLOT === 0) { refresh(); return; }
  sys.setTimeout(refresh, SLOT * STAGGER_MS);
}
sys.on('netState', function (state) {
  console.log('net state -> ' + state);
  if (state === 2) kick();
});
// 设备管理页改了地点库:C 发 storeChanged（参数是改了的键名）。显示的地点换了就整屏重取;
// 地点没换、只是改了名（坐标一样）:只换地名那一行,数据不用重取
sys.on('storeChanged', function (key) {
  if (key !== KEY_LOCS) return;
  const nh = pickHome();
  if (sameLoc(nh, home)) {          // 认到的地点没变:空转的屏还是空转,只是改了名就换地名那一行
    if (nh && nh.name !== home.name) {
      home = nh;
      ui.set_text(nameL, fitName(home.name));
      report();                       // 主页那张卡上的地名也跟着换
    }
    return;
  }
  switchHome(nh);
});
sys.setInterval(refresh, REFRESH_MS);
kick();

// ---- 右栏上下滑:在"未来 5 个小时 / 未来 5 天"之间切换（2026-12-24,用户原话"在卡片的右边可以上下滑"）----
// C 在这一屏前台时把上下滑发给这一屏的实例（别的屏收不到）,参数 { dir: 'up' | 'down', x: 按下起点的 x, scr: 第几屏 }。
// 起点在分隔线右边才算（左栏的上下滑不管）;上滑、下滑都是切到另一种;不记忆,开机回到小时。
// 600ms 内只认第一条:一次长滑会被触摸芯片拆成多次按下、连着来两条手势,切两下等于没切
const SWIPE_GAP_MS = 600;
let lastSwipe = 0;
sys.on('swipe', function (g) {
  if (g.x < SPLIT) return;
  const now = Date.now();
  if (now - lastSwipe < SWIPE_GAP_MS) return;
  lastSwipe = now;
  rightMode = (rightMode === 'hours') ? 'days' : 'hours';
  console.log('right column -> ' + rightMode + ((rightMode === 'days' && !days) ? ' (no data yet)' : ''));
  renderRight();
});
