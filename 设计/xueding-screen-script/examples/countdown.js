// XueDING 自定义界面 —— 倒数日（完整例子,2026-12-25）
// 一屏 = 一个日子:左边 64px 大数字"还有几天",右边是从起始日到目标日的进度条（24 节小色块拼的——
// ui.rect 建好不能改大小,要变长短就用一排小块换颜色）。数据不取网页,只看板子的时间
// （对时之后才准;板子时区固定东八区,Date 按本地时间算）。要换日子只改 TARGET 一段。
// 文案只能用字库里有的字（GB2312 一级）:python scripts/xueding.py glyphs "元旦 星期" 先查。

const TARGET = { name: '元旦', y: 2027, m: 1, d: 1,          // 目标日（月份 1~12）
                 sy: 2026, sm: 12, sd: 1 };                  // 起始日:进度条从这里算起;不要进度条就把这三个删掉（下面按有没有 sy 判断）

// ---- 版式（照天气页的节奏:顶行 y10 / 大数字 y53 / 底行 y126;左右安全边距 12、上下 8）----
const LEFT = 12, ROW_TOP = 10, BIG_Y = 53, FOOT_Y = 126;
const DIV = 0x1B2330;                       // 分隔线,同主页槽缝
const SPLIT = 300;                          // 左右两栏分界
const SEGS = 24, SEG_W = 10, SEG_PITCH = 12, BAR_X = SPLIT + 24, BAR_Y = 84, BAR_H = 8;   // 24 节,总宽 286
const BAR_RIGHT = BAR_X + SEGS * SEG_PITCH - (SEG_PITCH - SEG_W);   // = 610

// ---- 小工具 ----
// 注意:别对字符串用 for...of / 展开 / 解构——板上这版引擎的字符串迭代器不前进（2026-12-25 真机踩到,
// for...of 'abc' 死循环、1 秒后被中断）;要一个个字符处理就 split('') 或按下标循环。数组的 for...of 没问题。
function textW(s) {                         // 16px 字宽按整像素:汉字 16、数字 9、短横 6、空格 4（别的字符要量,见 device.md §4）
  let w = 0;
  for (let i = 0; i < s.length; i++) {
    const c = s.charCodeAt(i);
    w += (c > 0x2E80) ? 16 : (c === 32 ? 4 : (c === 45 ? 6 : 9));
  }
  return w;
}
const pad2 = (n) => (n < 10 ? '0' : '') + n;
const WEEK = ['日', '一', '二', '三', '四', '五', '六'];
const dateStr = (y, m, d) => y + '-' + pad2(m) + '-' + pad2(d);
const dayStart = (y, m, d) => new Date(y, m - 1, d).getTime();     // 本地零点
const DAY = 86400000;
const clamp01 = (v) => Math.max(0, Math.min(1, v));

// ---- 开机建控件（之后只在回调里改）----
const nameL = ui.label({ x: LEFT, y: ROW_TOP, text: TARGET.name, font: 16, color: 'dim' });      // 顶行:一句话
const big = ui.label({ x: LEFT, y: BIG_Y, text: '--', font: 64, color: 'fg' });   // 视觉中心:还有几天（64px 只有数字）
const unit = ui.label({ x: LEFT + 72, y: BIG_Y + 38, text: '天', font: 24, color: 'dim' });   // 单位另起一个（64px 没有汉字）
const foot = ui.label({ x: LEFT, y: FOOT_Y, text: '', font: 16, color: 'dim' }); // 底行:目标日 + 星期
ui.rect({ x: SPLIT, y: 16, w: 1, h: 140, color: DIV });                                         // 竖分隔线
const rangeL = ui.label({ x: BAR_X, y: 50, text: '', font: 16, color: 'dim' });                // 右栏:起始日 到 目标日
const segs = [];
for (let i = 0; i < SEGS; i++)
  segs[i] = ui.rect({ x: BAR_X + i * SEG_PITCH, y: BAR_Y, w: SEG_W, h: BAR_H, color: DIV });  // 进度条:24 节
const goneL = ui.label({ x: BAR_X, y: BAR_Y + 16, text: '', font: 16, color: 'dim' });        // 已过 N 天
const leftL = ui.label({ x: BAR_X, y: BAR_Y + 16, text: '', font: 16, color: 'dim' });        // 靠右:还剩 N 天

// ---- 刷新（开机一次 + 每分钟 + 对时完成）----
function setBig(n) {                                     // 大数字 + 跟着挪的"天"
  const s = String(n);
  ui.set_text(big, s);
  ui.set_pos(unit, LEFT + 36 * s.length, BIG_Y + 38);   // 64px 数字每字 36px 宽
}
function refresh() {
  const now = new Date();
  if (now.getFullYear() < 2020) {                        // 还没对时（开机时板子时间是 1970）
    ui.set_text(nameL, '对时后更新');
    ui.set_text(big, ''); ui.set_text(unit, ''); ui.set_text(foot, '');
    ui.set_text(rangeL, ''); ui.set_text(goneL, ''); ui.set_text(leftL, '');
    for (let i = 0; i < SEGS; i++) ui.set_color(segs[i], DIV);
    return;
  }
  const target = dayStart(TARGET.y, TARGET.m, TARGET.d);
  const today = dayStart(now.getFullYear(), now.getMonth() + 1, now.getDate());
  const left = Math.round((target - today) / DAY);      // 到目标日还有几天（目标日当天 = 0）
  const wd = new Date(TARGET.y, TARGET.m - 1, TARGET.d).getDay();
  ui.set_text(foot, dateStr(TARGET.y, TARGET.m, TARGET.d) + ' 星期' + WEEK[wd]);

  if (left > 0) { ui.set_text(nameL, '距离' + TARGET.name + '还有'); ui.set_color(big, 'fg'); setBig(left); }
  else if (left === 0) { ui.set_text(nameL, '今天就是' + TARGET.name); ui.set_color(big, 'brand'); setBig(0); }
  else { ui.set_text(nameL, TARGET.name + '已过去'); ui.set_color(big, 'dim'); setBig(-left); }   // 过了:灰着显示已过几天

  // 进度条:起始日 → 目标日,按比例点亮;没有起始日就整条灰着
  const hasBar = TARGET.sy !== undefined;
  if (!hasBar) { ui.set_text(rangeL, ''); ui.set_text(goneL, ''); ui.set_text(leftL, ''); for (let i = 0; i < SEGS; i++) ui.set_color(segs[i], DIV); return; }
  const start = dayStart(TARGET.sy, TARGET.sm, TARGET.sd);
  const total = Math.round((target - start) / DAY);
  const gone = Math.round((today - start) / DAY);
  const lit = Math.round(clamp01(total > 0 ? gone / total : 0) * SEGS);
  ui.set_text(rangeL, dateStr(TARGET.sy, TARGET.sm, TARGET.sd) + ' 到 ' + dateStr(TARGET.y, TARGET.m, TARGET.d) + ' 共 ' + total + ' 天');
  for (let i = 0; i < SEGS; i++) ui.set_color(segs[i], i < lit ? 'brand' : DIV);
  ui.set_text(goneL, '已过 ' + gone + ' 天');
  const s = '还剩 ' + Math.max(0, total - gone) + ' 天';
  ui.set_text(leftL, s);
  ui.set_pos(leftL, BAR_RIGHT - textW(s), BAR_Y + 16);   // 靠右摆:右边减去字宽
}

refresh();
sys.setInterval(refresh, 60000);                          // 每分钟看一次（跨零点会自己变）
sys.on('timeSynced', refresh);                            // 对时完成立刻刷新
sys.on('netState', function (s) { if (s === 2) sys.setTimeout(refresh, 3000); });   // 联上网后对时通常几秒内完成
console.log('countdown.js ready, slot ' + ui.slot);
