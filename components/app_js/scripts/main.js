// LocalLife 内置默认脚本（板上 /store/js/main.js 存在时以它为准）
// 接口说明见 设计/JS运行时与脚本接口.md
//
// 这里只做最小自检:打一行、跟着网络状态打日志、每分钟报一次还活着。
// 所有回调都在 JS 任务里跑,别写死循环——单次超过 1 秒会被中断。

console.log('hello from LocalLife JS');

sys.on('netState', function (state) {
  console.log('net state -> ' + state);
});

sys.setInterval(function () {
  console.log('js alive, engine heap ' + sys.heapUsed() + ' B');
}, 60000);
