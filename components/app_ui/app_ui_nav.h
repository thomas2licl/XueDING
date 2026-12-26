#ifndef APP_UI_NAV_H
#define APP_UI_NAV_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* app_ui_nav — 横滑页面导航框架（U1,UI 跟踪文档 §1,2026-11-19 定稿）
 *
 * 一级页面平级横滑：手势触发 + 整页 MOVE 动画,线性不循环（到头即停）。
 * 页面常驻不销毁（auto_del=false）,隐藏页挂起刷新 timer、显示页恢复
 * （on_show/on_hide 钩子;动画类页面必须使用,静态页可空置）。
 * 页点指示器置于 top layer（非 clickable,不挡触摸、不随切页滑动）。
 * 2026-12-25 起页数可变:页面表开机全建好（最多 UI_PAGE_ID_COUNT 页）,每页有稳定的页面 id;
 * 显示顺序另给（app_ui_nav_init / app_ui_nav_rebuild）,天气和自定义的页数跟着设置走——
 * 左右滑按"顺序里的位置"走,别的模块认页用 id（设计/自定义界面与脚本槽位设计.md §4.1）。
 *
 * 机制要点（LVGL 9.5 源码级确认,勿凭记忆改）：
 *  - 手势=经典 gesture（indev.c indev_gesture:累计位移>gesture_min_distance 触发一次,bsp 设 30px;
 *    正被滚动容器消费时不触发——但这只覆盖 scroll_obj,滑条/滚轮等非滚动拖动控件
 *    照样触发（2026-12-03 真机:拖亮度滑条翻页）,故补 UI_FLAG_GESTURE_OWNER 契约,见下）;
 *    GESTURE 事件先发手指所按对象、再发 indev 级回调;注意 LVGL 9 给一切带父对象的对象默认置
 *    GESTURE_BUBBLE（lv_obj.c 构造函数）,indev 级回调收到的 param 是冒泡到顶的 screen 而非
 *    手指所按对象——判"手势起于谁"须用 lv_indev_get_active_obj()（2026-12-03 真机日志证实）。
 *    故本框架订阅 indev 级事件（lv_indev_add_event_cb）统一接收。
 *  - MOVE_LEFT=新屏从右滑入（lv_display.c:新屏 x +W→0,旧屏 0→-W）,
 *    即手指左滑→下一页用 MOVE_LEFT,右滑→上一页用 MOVE_RIGHT。
 *  - 调用方须已持 LVGL 锁（init/gesture 回调均在 LVGL 任务上下文）。 */

#define UI_NAV_ANIM_MS      280     /* 切页动画时长（200 匀速偏快无过程感,280+ease-out 真机定,2026-11-21） */
#define UI_NAV_ANIM_BUSY_MS (UI_NAV_ANIM_MS + 50)  /* 动画窗口内忽略新手势 */

/* 拖动归属（2026-12-03 用户定）——以拖动为主要交互的控件（滑条/滚轮/将来的旋钮…）创建时调
 * ui_gesture_owner_mark(),两件事缺一不可:
 *  ① USER_1 标记:导航层手势回调从手势目标沿父链见此标即不翻页——拖控件只调值;
 *  ② PRESS_LOCK:LVGL 默认每次读点都重新查找手指下的对象（lv_indev.c indev_proc_press）,
 *     手指一滑出 10px 高的滑条,按下对象就变成面板容器（滑条收 PRESS_LOST 停止跟随,
 *     手势目标也无标）——真机"拖滑条仍翻页"正是这条路径。
 * 契约在控件侧声明,nav 不认识具体控件类型。 */
#define UI_FLAG_GESTURE_OWNER   LV_OBJ_FLAG_USER_1
static inline void ui_gesture_owner_mark(lv_obj_t *obj)
{
    lv_obj_add_flag(obj, UI_FLAG_GESTURE_OWNER | LV_OBJ_FLAG_PRESS_LOCK);
}

typedef struct {
    uint8_t id;                                /* 页面 id（稳定标识,见下面 UI_PAGE_ID_*）;日志 / 切页 / 手势投递都认它 */
    const char *name;                          /* 页名（日志/占位页显示） */
    lv_obj_t *(*create)(void);                 /* 创建独立 screen（parent=NULL） */
    void (*on_show)(void);                     /* 显示时恢复（timer resume 等,可选） */
    void (*on_hide)(void);                     /* 隐藏时挂起（timer pause 等,可选） */
} ui_page_def_t;

/* 页面 id（2026-12-25 起,设计/自定义界面与脚本槽位设计.md §4.1）:稳定标识,和排在第几位无关。
 * 主页 0、天气 1~4（第 k 屏 = UI_PAGE_ID_WEATHER + k,一个地点一屏）、自定义 5~8（槽位 k = UI_PAGE_ID_CUSTOM + k）、
 * 沙漏 9、相册 10、提醒 11、设置 12。天气和自定义的页数会变,其余页的 id 不变。 */
#define UI_PAGE_ID_HOME       0
#define UI_PAGE_ID_WEATHER    1
#define UI_PAGE_ID_CUSTOM     5
#define UI_PAGE_ID_HOURGLASS  9
#define UI_PAGE_ID_PHOTOS     10
#define UI_PAGE_ID_REMINDERS  11
#define UI_PAGE_ID_SETTINGS   12
#define UI_PAGE_ID_COUNT      13

/* 注册页面表并按 order 排好顺序、瞬时载入第一页（开机后首次进入,无动画）。
 * pages 共 count 项、第 i 项的 id 必须等于 i（屏幕按 id 存）;order = 开机时的前后顺序（页面 id 列表）。
 * 2026-12-25 之前页数是常量、表里的顺序就是显示顺序;现在页数可变,顺序由 app_ui 定 */
void app_ui_nav_init(const ui_page_def_t *pages, int count, const uint8_t *order, int order_count);

/* 重排页面顺序（页数可变,2026-12-25;设计/自定义界面与脚本槽位设计.md §4.1）:order = 按前后顺序的页面 id
 * 列表,表里没有的和重复的不收,空顺序不收。屏幕不重建,只是重排 + 重建页点;当前页不在新顺序里（被摘掉了）
 * 就先无动画切回第 0 页。调用方须持 LVGL 锁 */
void app_ui_nav_rebuild(const uint8_t *order, int count);

/* 当前排进去的页数 */
int app_ui_nav_count(void);

/* 当前页在顺序里的位置（0 起）——左右滑按位置走;别的模块要认"是哪一页"用下面的 id */
int app_ui_nav_current(void);

/* 当前页的页面 id（ui_page_def_t.id） */
int app_ui_nav_current_id(void);

/* 顺序里第 pos 页（0 起）的页面 id 和页名;pos 越界返回 -1 / NULL（设备管理页的状态接口列页面用） */
int app_ui_nav_page_id(int pos);
const char *app_ui_nav_page_name(int pos);

/* 某个页面 id 现在排在第几位;没排进去 -1 */
int app_ui_nav_pos_of(int page_id);

/* 页点立刻藏起来 / 立刻恢复（截图接口用,2026-12-25;持 LVGL 锁调,不走淡入淡出） */
void app_ui_nav_dots_hide_now(void);
void app_ui_nav_dots_restore(void);

/* 程序切到某一页（按页面 id;语音/场景联动、沙漏倒计时结束跳回、截图工具用）。
 * 方向语义同手势:animate=true 用 MOVE 动画。这一页现在没排进去（被摘掉了）就什么都不做 */
void app_ui_nav_goto_id(int page_id, bool animate);

/* ---- 二级页面（页面栈,最深一级;需求 §四:两级导航）----
 * 二级页由功能页创建并持有（常驻,不销毁）;页面自身须提供左上返回按钮调 pop,
 * nav 层补充"起点在左边缘(≤UI_NAV_EDGE_PX)的右滑=返回"手势。
 * 起点计算:PRESSED 事件里记下的按下点（LVGL9 的 lv_indev_t 已私有化,拿不到 gesture_sum;见 app_ui_nav.c 的 touch_cb）。 */
#define UI_NAV_EDGE_PX  40      /* 左边缘手势判定区宽度 */

void app_ui_nav_push(lv_obj_t *scr);   /* 进入二级页（从右滑入,一级页触发 on_hide） */
bool app_ui_nav_pop(void);             /* 返回一级页（向右滑出,触发 on_show）;无二级页返回 false */
bool app_ui_nav_is_secondary(void);    /* 当前是否显示二级页 */

/* 占位页工厂（真页面随 U3~U11 逐页替换;现在只剩相册 / 提醒两页在用） */
lv_obj_t *app_ui_nav_placeholder(const char *name, const char *symbol);

/* ---- 竖向手势转发（U3b 主页三槽卡片）----
 * 上下方向手势默认忽略;页面可注册本回调接管（如主页卡片上下滑切换）。
 * 应在 on_show 注册、on_hide 注销;start_x=按下起点 x（槽位判定用）。
 * 2026-12-24 起天气页也注册它:回调里发 LL_EV_SWIPE 给脚本（设计/设备管理页设计.md §5）;
 * 2026-12-25 起载荷里带的是当前页的页面 id,app_js 只把它投给画在这一页上的那个脚本实例。 */
void app_ui_nav_set_vertical_cb(void (*cb)(lv_dir_t dir, int32_t start_x));

#ifdef __cplusplus
}
#endif

#endif /* APP_UI_NAV_H */
