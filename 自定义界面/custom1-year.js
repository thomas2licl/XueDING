// XueDING 自定义界面 —— 今年进度（槽位 1，2026-12-25）
// 左栏：顶行"今年已过" + 64px 大数字（今年已经过掉的百分比，整数）+ 24px 的"%" + 底行今天的日期和星期；
// 右栏：竖分隔线右边一条 24 节进度条 + 一行说明（今年共多少天、还剩多少天）。
// 数据只看板子的时间（Date，东八区；对时之后才准），不取网页。每分钟刷新一次。
// 接口和规矩见 reference/runtime-api.md、reference/device.md。

// ---- 版式（照天气页的节奏：顶行 y10 / 大数字 y53 / 底行 y126；左右安全边距 12、上下 8）----
const LEFT = 12, ROW_TOP = 10, BIG_Y = 53, FOOT_Y = 126;
const DIV = 0x1B2330;                       // 分隔线，同主页槽缝
const SPLIT = 300;                          // 左右两栏分界
const SEGS = 24, SEG_W = 10, SEG_PITCH = 12, BAR_X = SPLIT + 24, BAR_Y = 68, BAR_H = 8;   // 24 节，总宽 286
const BAR_RIGHT = BAR_X + SEGS * SEG_PITCH - (SEG_PITCH - SEG_W);   // = 610

// ---- 小工具 ----
// 注意：别对字符串用 for...of / 展开 / 解构（板上这版引擎的字符串迭代器不前进），按下标循环。
function textW16(s) {                       // 16px 字宽（整像素）：汉字 16、数字 9、空格 4、短横 6
  let w = 0;
  for (let i = 0; i < s.length; i++) {
    const c = s.charCodeAt(i);
    w += c > 0x2E80 ? 16 : (c === 32 ? 4 : (c === 45 ? 6 : 9));
  }
  return w;
}
const pad2 = (n) => (n < 10 ? '0' : '') + n;
const WEEK = ['日', '一', '二', '三', '四', '五', '六'];
const dateStr = (y, m, d) => y + '-' + pad2(m) + '-' + pad2(d);
const DAY = 86400000;

// ---- 开机建控件（之后只在回调里改）----
const title = ui.label({ x: LEFT, y: ROW_TOP, text: '今年已过', font: 16, color: 'dim' });  // 顶行：一句话
const big = ui.label({ x: LEFT, y: BIG_Y, text: '--', font: 64, color: 'fg' });             // 视觉中心：百分比（64px 只有数字）
const unit = ui.label({ x: LEFT + 72, y: BIG_Y + 38, text: '%', font: 24, color: 'dim' });  // 单位另起一个 24px
const foot = ui.label({ x: LEFT, y: FOOT_Y, text: '', font: 16, color: 'dim' });           // 底行：今天的日期 + 星期
ui.rect({ x: SPLIT, y: 16, w: 1, h: 140, color: DIV });                                    // 竖分隔线
const segs = [];
for (let i = 0; i < SEGS; i++)
  segs[i] = ui.rect({ x: BAR_X + i * SEG_PITCH, y: BAR_Y, w: SEG_W, h: BAR_H, color: DIV });   // 进度条：24 节
const totalL = ui.label({ x: BAR_X, y: BAR_Y + 16, text: '', font: 16, color: 'dim' });     // 右栏（左）：今年共 N 天
const leftL = ui.label({ x: BAR_X, y: BAR_Y + 16, text: '', font: 16, color: 'dim' });      // 右栏（靠右）：还剩 N 天

// ---- 刷新（开机一次 + 每分钟 + 对时完成）----
function setBig(n) {                                     // 大数字 + 跟着挪的"%"
  const s = String(n);
  ui.set_text(big, s);
  ui.set_pos(unit, LEFT + 36 * s.length, BIG_Y + 38);   // 64px 数字每字 36px 宽
}
function clearBar() { for (let i = 0; i < SEGS; i++) ui.set_color(segs[i], DIV); }
function refresh() {
  const now = new Date();
  const y = now.getFullYear();
  if (y < 2020) {                                        // 还没对时（开机时板子时间是 1970）
    ui.set_text(title, '对时后更新');
    ui.set_text(big, ''); ui.set_text(unit, ''); ui.set_text(foot, '');
    ui.set_text(totalL, ''); ui.set_text(leftL, '');
    clearBar();
    return;
  }
  const t = now.getTime();
  const yearStart = new Date(y, 0, 1).getTime();         // 本地零点
  const yearEnd = new Date(y + 1, 0, 1).getTime();
  const totalDays = Math.round((yearEnd - yearStart) / DAY);        // 今年共几天（365 / 闰年 366）
  const goneDays = Math.floor((t - yearStart) / DAY);               // 已经过掉几个整天（今天还没过完，不算）
  const leftDays = totalDays - goneDays;                            // 还剩几天（算上今天）
  const ratio = (t - yearStart) / (yearEnd - yearStart);            // 已过比例（精确到此刻）
  const pct = Math.floor(ratio * 100);                              // 向下取整：没过完不进位
  const lit = Math.floor(ratio * SEGS);                             // 进度条同样向下取整

  ui.set_text(title, '今年已过');
  setBig(pct);
  ui.set_text(foot, dateStr(y, now.getMonth() + 1, now.getDate()) + ' 星期' + WEEK[now.getDay()]);
  for (let i = 0; i < SEGS; i++) ui.set_color(segs[i], i < lit ? 'brand' : DIV);
  ui.set_text(totalL, '今年共 ' + totalDays + ' 天');
  const s = '还剩 ' + leftDays + ' 天';
  ui.set_text(leftL, s);
  ui.set_pos(leftL, BAR_RIGHT - textW16(s), BAR_Y + 16);   // 靠右摆：右边减去字宽
}

refresh();
sys.setInterval(refresh, 60000);                          // 每分钟看一次
sys.on('timeSynced', refresh);                            // 对时完成立刻刷新
console.log('year.js ready, slot ' + ui.slot);
