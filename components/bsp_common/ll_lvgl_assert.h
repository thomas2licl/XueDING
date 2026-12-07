/* ll_lvgl_assert — LVGL 断言处理改 abort()（2026-12-07 用户定"改重启"）
 *
 * LVGL 默认 LV_ASSERT_HANDLER 是 while(1):断言失败（典型=lv_malloc 返回 NULL,内存池耗尽）
 * 时 LVGL 任务原地自旋,CPU0 IDLE 饿死,任务看门狗只打印不复位——表现为整机"卡死"而非重启
 * （2026-12-04 U8 配网真机,反汇编 lv_event_add 可见 `j 自身`,PROJECT_MEMORY #65）。
 * 改成 abort():走 IDF panic 处理,打印回溯后立即复位（CONFIG_ESP_SYSTEM_PANIC_PRINT_REBOOT）,
 * 日志里有现场、设备自己回来。
 * 为什么用一个头:LVGL 的 Kconfig 只给了 LV_ASSERT_HANDLER_INCLUDE,没给处理函数本体开口;
 * lv_conf_internal.h 留了 #ifndef LV_ASSERT_HANDLER,故由工程顶层 CMake 对全部编译单元
 * -include 本头,抢在 lv_conf_internal.h 之前定义。 */

#ifndef LL_LVGL_ASSERT_H
#define LL_LVGL_ASSERT_H

/* 全局 -include 会连 .S 汇编文件一起经过预处理器,汇编里不能 include C 头——按 __ASSEMBLER__ 跳过 */
#ifndef __ASSEMBLER__
#include <stdlib.h>      /* abort() */

#ifndef LV_ASSERT_HANDLER
#define LV_ASSERT_HANDLER abort();
#endif
#endif /* __ASSEMBLER__ */

#endif /* LL_LVGL_ASSERT_H */
