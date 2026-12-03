#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#include "bsp_task.h"

static const char *TAG = "bsp_task";

BaseType_t bsp_task_create_psram_stack(TaskFunction_t fn, const char *name,
                                       const uint32_t stack_bytes, void *arg,
                                       UBaseType_t prio, bsp_task_psram_mem_t *mem)
{
    memset(mem, 0, sizeof(*mem));
    mem->stack = heap_caps_malloc(stack_bytes, MALLOC_CAP_SPIRAM);
    if (mem->stack != NULL) {
        /* xTaskCreateStatic = 不钉核（tskNO_AFFINITY）,与原 xTaskCreate 亲和性一致;
         * PSRAM 栈合法性由 CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM 放行 */
        if (xTaskCreateStatic(fn, name, stack_bytes, arg, prio, mem->stack, &mem->tcb) != NULL) {
            ESP_LOGI(TAG, "task '%s' stack in PSRAM (%u B @ %p)", name, (unsigned)stack_bytes, mem->stack);
            return pdPASS;
        }
        heap_caps_free(mem->stack);
        mem->stack = NULL;
    }
    ESP_LOGW(TAG, "task '%s': PSRAM stack unavailable, fallback to internal RAM stack", name);
    return xTaskCreate(fn, name, stack_bytes, arg, prio, NULL);
}

BaseType_t bsp_task_create_psram_stack_pinned(TaskFunction_t fn, const char *name,
                                              const uint32_t stack_bytes, void *arg,
                                              UBaseType_t prio, BaseType_t core,
                                              bsp_task_psram_mem_t *mem)
{
    memset(mem, 0, sizeof(*mem));
    mem->stack = heap_caps_malloc(stack_bytes, MALLOC_CAP_SPIRAM);
    if (mem->stack != NULL) {
        if (xTaskCreateStaticPinnedToCore(fn, name, stack_bytes, arg, prio,
                                          mem->stack, &mem->tcb, core) != NULL) {
            ESP_LOGI(TAG, "task '%s' stack in PSRAM (%u B @ %p, core %d)",
                     name, (unsigned)stack_bytes, mem->stack, (int)core);
            return pdPASS;
        }
        heap_caps_free(mem->stack);
        mem->stack = NULL;
    }
    /* 回退也保核:与原 xTaskCreatePinnedToCore 语义一致,只是栈回内部 RAM */
    ESP_LOGW(TAG, "task '%s': PSRAM stack unavailable, fallback to internal RAM stack (core %d)",
             name, (int)core);
    return xTaskCreatePinnedToCore(fn, name, stack_bytes, arg, prio, NULL, core);
}
