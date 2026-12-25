// XueDING 自定义界面 —— 最小模板（2026-12-25）
// 照着这个骨架写:① 开机时把控件建好;② 之后只在回调里改文字 / 图标 / 位置 / 颜色;③ 不写死循环、取网页用回调。
// 接口和规矩见 reference/runtime-api.md、reference/device.md。

// ---- 1. 常量:版式都在这儿,改起来不用翻代码 ----
const LEFT = 12;                      // 左安全边距（板子左右各留 12、上下各留 8）
const DIV = 0x1B2330;                 // 分隔线,同主页槽缝
const SPLIT = 300;                    // 左右两栏分界

// ---- 2. 开机建控件（整页 640×172,坐标从左上角算）----
ui.label({ x: LEFT, y: 10, text: '自定义界面', font: 16, color: 'dim' });          // 页面的小标题,16px 灰
const big = ui.label({ x: LEFT, y: 53, text: '--', font: 64, color: 'fg' });       // 视觉中心:64px 大数字（只有数字）
const unit = ui.label({ x: LEFT + 72, y: 91, text: '秒', font: 24, color: 'dim' }); // 单位另起一个 24px（64px 字库没有汉字）
const foot = ui.label({ x: LEFT, y: 126, text: '正在计时', font: 16, color: 'dim' }); // 底下一行说明
ui.rect({ x: SPLIT, y: 16, w: 1, h: 140, color: DIV });                             // 竖分隔线
const side = ui.label({ x: SPLIT + 24, y: 53, text: '上下滑试试', font: 24, color: 'fg' });   // 右栏
const side2 = ui.label({ x: SPLIT + 24, y: 100, text: '横滑是翻页', font: 16, color: 'dim' });

// ---- 3. 状态 + 定时器:回调里只改控件 ----
let n = 0;
sys.setInterval(function () {
  n++;
  ui.set_text(big, String(n % 1000));                 // 64px 数字每字 36px 宽,两位数 72、三位数 108
  ui.set_pos(unit, LEFT + 36 * String(n % 1000).length, 91);
}, 1000);

// ---- 4. 系统事件:这一页在前台时,上下滑会送到这儿（左右滑是翻页,收不到）----
sys.on('swipe', function (g) {
  ui.set_text(side, g.dir === 'up' ? '上滑' : '下滑');
});

// ---- 5. 存一点东西（这一槽私有的;键名只许 A-Z a-z 0-9 _ -、最多 15 个字符,值最多 4000 字节）----
const saved = store.get('count');
if (saved !== null) n = parseInt(saved, 10) || 0;      // 上次存过的数,开机接着数
sys.setInterval(function () { store.set('count', String(n)); }, 30000);   // 异步写,返回 true 只表示排上了

// ---- 6. 取网页（异步;返回 false = 没网、不会有回调;失败要自己退避重试）----
function fetchQuote() {
  if (!net.fetch('http://example.com/', function (err, body) {
    if (err) { console.log('fetch failed: ' + err); sys.setTimeout(fetchQuote, 5 * 60 * 1000); return; }
    ui.set_text(foot, '取到 ' + body.length + ' 字符');
  })) {
    sys.setTimeout(fetchQuote, 60000);                 // 没发出去:过会儿再试
  }
}
if (net.state() === 2) fetchQuote(); else sys.on('netState', function (s) { if (s === 2) fetchQuote(); });
console.log('min.js ready, slot ' + ui.slot);
