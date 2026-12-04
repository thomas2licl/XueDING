/* lv_mem_psram — LVGL 自定义内存分配器:lv_malloc 全走 PSRAM（U8,2026-12-04 用户定"方案 A"）
 *
 * 背景:LVGL 内置 TLSF 池是 .bss 静态数组（CONFIG_LV_MEM_SIZE_KILOBYTES=64 → 61KB 可用,内部 RAM）。
 * U8 配网第二步真机证实不够:开机 7 页 31KB + 扫描列表 12 行 18KB + 密码键盘 19.5KB = 68.5KB
 * > 61KB → lv_malloc 返回 NULL → LV_ASSERT_NULL 默认处理是 while(1)（lv_event_add 反汇编可见）
 * → LVGL 任务挂死、CPU0 IDLE 饿死、任务看门狗。内部 RAM 加大池会挤掉后面蓝牙协议栈要的
 * ~50KB,故改走 PSRAM（8MB;池不再占内部 RAM,反而释放 61KB）。
 * 配置:sdkconfig CONFIG_LV_USE_CUSTOM_MALLOC=y（sdkconfig.defaults 同步,否则重建 sdkconfig 会退回）;
 *      LVGL 侧只需实现 lv_mem.h 声明的 lv_mem_init/deinit + 5 个 *_core 函数;
 *      链接:本组件排 lvgl 之前,CMakeLists 用 -u lv_mem_init 强制拉入本 obj。
 * 线程:LVGL 调用已由 bsp_lcd_lock 串行化,heap_caps 自身线程安全,这里不加锁。
 * 回退:PSRAM 用尽时退到内部 RAM（heap_caps_malloc_prefer）,不直接返回 NULL;
 *      realloc 跟随原块所在区域（heap_caps_realloc 语义）。
 * 代价:对象元数据在 PSRAM,渲染时多几次 cache miss——bsp_lcd 的 flush perf 日志可对照帧耗时。 */

#include <stddef.h>

#include "esp_heap_caps.h"

#include "lvgl.h"    /* lv_mem_monitor_t（公开类型）;lv_mem.c 以 extern 声明调用下面 5 个函数 */

static size_t s_used = 0;        /* LVGL 当前占用（本分配器记账,日志用） */
static size_t s_max_used = 0;    /* 历史峰值 */

void lv_mem_init(void)   { /* PSRAM 堆已由 IDF 启动时建好,无需另初始化 */ }
void lv_mem_deinit(void) { }

void *lv_malloc_core(size_t size)
{
    void *p = heap_caps_malloc_prefer(size, 2,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                      MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (p != NULL) {
        s_used += heap_caps_get_allocated_size(p);
        if (s_used > s_max_used) s_max_used = s_used;
    }
    return p;
}

void *lv_realloc_core(void *p, size_t new_size)
{
    const size_t old = (p != NULL) ? heap_caps_get_allocated_size(p) : 0;
    /* caps 给 8BIT（=普通 realloc 语义）:原块在哪个堆就在哪个堆里重分配,PSRAM 块不会跑到内部 RAM */
    void *n = heap_caps_realloc(p, new_size, MALLOC_CAP_8BIT);
    if (n != NULL) {
        s_used = (s_used > old) ? s_used - old : 0;
        s_used += heap_caps_get_allocated_size(n);
        if (s_used > s_max_used) s_max_used = s_used;
    }
    return n;
}

void lv_free_core(void *p)
{
    if (p == NULL) return;
    const size_t sz = heap_caps_get_allocated_size(p);
    heap_caps_free(p);
    s_used = (s_used > sz) ? s_used - sz : 0;
}

void lv_mem_monitor_core(lv_mem_monitor_t *mon)
{
    if (mon == NULL) return;
    multi_heap_info_t hi;
    heap_caps_get_info(&hi, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    mon->total_size = hi.total_free_bytes + hi.total_allocated_bytes;   /* PSRAM 整体（与其他模块共用） */
    mon->free_size = hi.total_free_bytes;
    mon->free_biggest_size = hi.largest_free_block;
    mon->free_cnt = hi.free_blocks;
    mon->used_cnt = hi.allocated_blocks;
    mon->max_used = s_max_used;                                        /* LVGL 自身峰值 */
    mon->used_pct = mon->total_size ? (uint8_t)(100 - (100 * mon->free_size / mon->total_size)) : 0;
    mon->frag_pct = mon->free_size ? (uint8_t)(100 - (100 * mon->free_biggest_size / mon->free_size)) : 0;
}

lv_result_t lv_mem_test_core(void)
{
    return LV_RESULT_OK;                 /* IDF 堆有自己的完整性检查（CONFIG_HEAP_TRACING）,这里不重复 */
}
