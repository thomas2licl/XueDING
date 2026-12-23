// LocalLife 天气页 —— 内嵌默认脚本（板上 /store/js/main.js 存在时以它为准）
//
// 数据源 Open-Meteo:不用注册、不用 key（非商用免费;数据 CC BY 4.0,要求署名——产品化前要留意,
// 见 设计/天气数据源选型.md）。
// 版式（2026-12-23 第四版,真机上看第三版左下太挤后定的简化版）:整页 640×172 都归本脚本,页面上没有标题。
//   左栏 = 地名 / 当前温度 + 图标 / 湿度;左栏和分界线之间一列（24px）= 最高温 / 天气现象 / 最低温;
//   右栏 = 未来 5 个小时（时 / 48px 图标 / 温度 / 降雨概率）,一直铺到屏幕最右边。
//   第三版左下的体感和日出日落这一版不显示了。
// C 在这一页什么都不画,只管导航和页点。接口说明见 设计/JS运行时与脚本接口.md。
// 所有回调都在 JS 任务里跑,别写死循环（单次超 1 秒会被中断）。

// ---- 地点:想改城市只改这里（坐标两位小数——拼出来的网址不能超过 239 字节）----
const HOME = { name: '杭州 · 西湖区', lat: 30.27, lon: 120.13 };

const REFRESH_MS = 30 * 60 * 1000;                        // 有数据后多久刷新一次
const RETRY_MS = [2 * 60 * 1000, 5 * 60 * 1000, 10 * 60 * 1000];   // 取失败后越退越久
const KEY_MAIN = 'wx', KEY_DAY = 'wxd';                   // 缓存键（store,单个值上限 4000 字节）
const URL = 'https://api.open-meteo.com/v1/forecast?latitude=' + HOME.lat + '&longitude=' + HOME.lon;
// 两次取数。主数据那次的网址 218 字节,离运行时的 239 字节上限只差一点——再往 current / hourly 里加字段放不下,
// 今天的最高最低温另起一次请求（网址 156 字节）
const MAIN_Q = '&current=temperature_2m,relative_humidity_2m,weather_code' +
               '&hourly=temperature_2m,weather_code,precipitation_probability&forecast_days=2&timezone=auto';
const DAY_Q = '&daily=temperature_2m_max,temperature_2m_min&past_days=1&forecast_days=1&timezone=auto';

// WMO 天气码 → [中文, 白天图标, 夜间图标]。夜间图标省略时与白天相同。
// 中文最多三个字:天气现象那一格只有 184..290 宽;而且只能用字库里有的字（GB2312 一级,二级字会画成方框——
// 48 原本写"雾凇","凇"是二级字,改成"冻雾";加文案前用 tools/fonts/glyph_preview.py 核一下）
const WMO = {
  0: ['晴', 'sun', 'moon'], 1: ['少云', 'cloud-sun', 'moon'], 2: ['多云', 'cloud-sun', 'cloud'],
  3: ['阴', 'cloud'],
  45: ['雾', 'smog'], 48: ['冻雾', 'smog'],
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
// 今日数据只要"今天"这一份（daily 的最后一项,前面是昨天）。缺温度就不显示
function parseDay(d) {
  const a = d && d.daily;
  if (!a || !a.time || !a.time.length) return null;
  const i = a.time.length - 1;
  const pick = (arr) => (arr && typeof arr[i] === 'number') ? arr[i] : null;
  return { date: a.time[i], lo: pick(a.temperature_2m_min), hi: pick(a.temperature_2m_max) };
}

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
ui.label({ x: LEFT, y: ROW_TOP, text: HOME.name, color: 'dim', font: 16 });

const temp = ui.label({ x: 12, y: BIG_Y, text: '--', font: 64, color: 'dim' });  // 当前温度,64px 数字
const deg = ui.label({ x: 60, y: BIG_Y + 2, text: '°' });                          // 上标度号,跟着数字右侧挪
const bigIcon = ui.icon({ x: 120, y: BIG_Y, name: 'sun', size: 48, color: 'orange' });
const cond = ui.label({ x: STATUS_X, y: COND_Y, text: '', color: 'dim' });        // 天气现象,24px;没有数据时先放状态文字
const humV = ui.label({ x: LEFT, y: HUM_Y, text: '', color: 'dim', font: 16 });   // 湿度,16px

ui.label({ x: ROW_L, y: HI_Y, text: '最高', color: 'weak' });
const hiV = ui.label({ x: VAL_X, y: HI_Y, text: '--', color: 'fg' });
ui.label({ x: ROW_L, y: LO_Y, text: '最低', color: 'weak' });
const loV = ui.label({ x: VAL_X, y: LO_Y, text: '--', color: 'fg' });

const hours = [];
for (let i = 0; i < 5; i++) {
  hours[i] = {
    h: ui.label({ x: COLX[i] - 18, y: ROW_TOP, text: '', color: 'dim', font: 16 }),
    ic: ui.icon({ x: COLX[i] - 24, y: ICO_Y, name: 'sun', size: 48, color: 'sky' }),
    t: ui.label({ x: COLX[i] - 18, y: TEMP_Y, text: '', color: 'fg' }),           // 温度,24px
    p: ui.label({ x: COLX[i] - 12, y: RAIN_Y, text: '', color: 'sky', font: 16 }),   // 降雨概率,数据源没给才空着
  };
}

// ---- 刷新 ----

let busy = false;          // 主请求在途
let fresh = false;         // 手上有没有能显示的数据
let fails = 0;             // 连续失败次数（决定退避多久）
let last = null;           // 最近一份主数据（判今日缓存是不是同一天的）
let day = null;            // 今天:{ date, lo, hi }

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
  ui.set_text(cond, w.text);
  ui.set_color(cond, 'fg');
  ui.set_pos(cond, ROW_L, COND_Y);                              // 有数据了天气现象回到右边那一列的中间行
  ui.set_text(humV, '湿度 ' + num(c.relative_humidity_2m, '%'));

  const h = d.hourly, i0 = hourIndex(h.time, c.time);
  for (let k = 0; k < 5 && i0 + k < h.time.length; k++) {
    const i = i0 + k, hw = wmo(h.weather_code[i], isNight(h.time[i]));
    const hs = pad(Number(h.time[i].slice(11, 13))) + '时';
    const ts = num(h.temperature_2m[i], '°');
    // 降雨概率每小时都显示（0% 也显示）。图标来自天气码、概率来自集合预报,是数据源各算各的,这里不强行让它们一致
    const pp = h.precipitation_probability ? h.precipitation_probability[i] : null;
    const ps = (pp === null || pp === undefined) ? '' : r0(pp) + '%';
    ui.set_text(hours[k].h, hs);
    ui.set_pos(hours[k].h, Math.round(COLX[k] - w16(hs) / 2), ROW_TOP);
    ui.set_icon(hours[k].ic, hw.icon);
    ui.set_pos(hours[k].ic, Math.round(COLX[k] - ADV24[hw.icon]), ICO_Y);   // 48px 图标的步进是 24px 的两倍,居中只减一个 24px 的
    ui.set_text(hours[k].t, ts);
    ui.set_pos(hours[k].t, Math.round(COLX[k] - w24(ts) / 2), TEMP_Y);
    ui.set_text(hours[k].p, ps);
    ui.set_pos(hours[k].p, Math.round(COLX[k] - w16(ps) / 2), RAIN_Y);
  }

  last = d;
}

function renderDay() {
  if (!day) return;
  ui.set_text(hiV, num(day.hi, '°'));
  ui.set_text(loV, num(day.lo, '°'));
}

function setStatus(text) {             // 还没有数据时,天气现象那一格拿来放状态,挪到大温度的 "--" 右边
  ui.set_text(cond, text);
  ui.set_color(cond, 'dim');
  ui.set_pos(cond, STATUS_X, COND_Y);
}

function onFail(err) {
  console.log('weather failed: ' + err);
  if (!fresh) setStatus('暂时拿不到天气');
  sys.setTimeout(refresh, RETRY_MS[Math.min(fails, RETRY_MS.length - 1)]);
  fails++;
}

function refresh() {
  if (busy) return;
  if (net.state() !== 2) {
    if (!fresh) setStatus('联网后更新');
    return;
  }
  busy = true;
  if (!fresh) setStatus('获取中…');
  // 两个请求一前一后发出。net.fetch 返回 false（这一下没发出去）时不会有回调,主请求的 busy 要自己收回来
  const sent = net.fetch(URL + MAIN_Q, function (err, body) {
    busy = false;
    if (err) { onFail(err); return; }
    const d = parseJson(body);
    if (!d || !d.current || typeof d.current.temperature_2m !== 'number' || !d.hourly || !d.hourly.time) {
      onFail('bad data');
      return;
    }
    fails = 0;
    fresh = true;
    store.set(KEY_MAIN, body);           // 异步落盘,下次开机先显示它
    renderMain(d);
    console.log('weather ok: ' + r0(d.current.temperature_2m) + 'C, code ' + d.current.weather_code + ', body ' + body.length);
  });
  if (!sent) {
    busy = false;
    onFail('offline');
    return;
  }
  // 今日数据只是锦上添花:失败了不重试,旧值留着,等下一轮
  net.fetch(URL + DAY_Q, function (err, body) {
    if (err) { console.log('day failed: ' + err); return; }
    const p = parseDay(parseJson(body));
    if (!p) { console.log('day: bad data'); return; }
    day = p;
    store.set(KEY_DAY, body);
    renderDay();
  });
}

// ---- 开机:先显示上次存的那份,再联网刷新 ----

const cached = store.get(KEY_MAIN);
if (cached) {
  const d = parseJson(cached);
  if (d && d.current && d.hourly) {
    renderMain(d);
    fresh = true;
    console.log('weather shown from cache');
  }
}
const cachedD = store.get(KEY_DAY);
if (cachedD) day = parseDay(parseJson(cachedD));
if (day && last && day.date !== last.current.time.slice(0, 10)) day = null;   // 存的是别的日子的,不要
renderDay();                 // 没有今日数据时两格先留 "--"
if (!fresh) setStatus('获取中…');

sys.on('netState', function (state) {
  console.log('net state -> ' + state);
  if (state === 2) refresh();
});
sys.setInterval(refresh, REFRESH_MS);
refresh();
