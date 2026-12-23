/* bsp_task — 任务栈工具（2026-12-02,省内存第④项"任务栈搬 PSRAM"）
 *
 * bsp_task_create_psram_stack(): 用 PSRAM 中的任务栈创建任务（不钉核,同 xTaskCreate）。
 * 背景:内部 SRAM 紧张（进度 §6.9）,任务栈是少数可整体搬到 PSRAM 的内存;
 * 栈在 PSRAM 的任务实测慢约 1%、切换无差别、别的任务写 flash 时只被暂停 ≤28ms（进度 §6.8）。
 *
 * 硬约束:栈在 PSRAM 的任务**不得调用任何会走到 flash 驱动的 API**（NVS/分区/文件系统,读也不行）——
 * 写 flash 期间两核缓存关闭,PSRAM 不可访问,会触发 cache 访问异常。读写设置请经 app_storage
 * （内部 RAM 栈的 storage_task）;ESP_LOG 走 UART 不写 flash,可用。
 * 另:任务须定期让出 CPU（满负荷占核超 5s 会触发任务看门狗告警）。
 *
 * 不适用的一类任务:用完要自删的短命任务——本辅助件只管建、没有删除回收接口（xTaskCreateStatic 的栈,
 * idle 任务不会回收）。那种任务用 IDF 的 xTaskCreateWithCaps()（栈按内存能力分配,TCB 仍在内部 RAM）,
 * 并让别的任务调 vTaskDeleteWithCaps() 来删:自删版本 vTaskDeleteWithCaps(NULL) 每次要另起一个临时任务收尸,
 * 失败还会 abort。样例见 components/app_js/app_js_net.c 的取网页任务（2026-12-23）。 */

#pragma once

#include "freertos/FreeRTOS.h"   /* 必须在 task.h 之前（头文件自给自足） */
#include "freertos/task.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 调用方提供静态存储:TCB 留内部 RAM（.bss,~160B）,栈运行时从 PSRAM 分配 */
typedef struct {
    StaticTask_t tcb;
    StackType_t *stack;
} bsp_task_psram_mem_t;

/* 返回 pdPASS/pdFAIL 与 xTaskCreate 一致。
 * PSRAM 不可用时回退内部 RAM 栈（即原 xTaskCreate 行为,打 WARN）,绝不 abort。 */
BaseType_t bsp_task_create_psram_stack(TaskFunction_t fn, const char *name,
                                       const uint32_t stack_bytes, void *arg,
                                       UBaseType_t prio, bsp_task_psram_mem_t *mem);

/* 钉核变体（2026-12-03,搬 LVGL 主任务用）：与上同名语义,但任务固定在 core 上运行。
 * PSRAM 失败回退 xTaskCreatePinnedToCore（保核参数,非不钉核）——回退也不改变调度行为。
 * 用于原本就是 xTaskCreatePinnedToCore 创建的任务（如 LVGL 主任务钉 core 0）:
 * 搬栈不改调度,将来语音推理上 core 1 时不与之抢核（架构 §5 双核分工）。 */
BaseType_t bsp_task_create_psram_stack_pinned(TaskFunction_t fn, const char *name,
                                              const uint32_t stack_bytes, void *arg,
                                              UBaseType_t prio, BaseType_t core,
                                              bsp_task_psram_mem_t *mem);

#ifdef __cplusplus
}
#endif
