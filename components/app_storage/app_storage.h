#ifndef APP_STORAGE_H
#define APP_STORAGE_H

#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* NVS 只承载设置/闹钟等小键值数据；大文件后续走 LittleFS 分块接口。 */
#define APP_STORAGE_NVS_MAX_BLOB      4096
#define APP_STORAGE_NVS_TIMEOUT_MS    5000

/* 创建内部 RAM 栈的 storage_task，并等待它完成 NVS 初始化。 */
esp_err_t app_storage_init(void);

/* 以下接口仅供任务上下文调用，禁止在 ISR 中使用。
 * 调用方不得自行调用 nvs_*：实际 Flash 操作统一由 storage_task 执行。
 * 同步接口超时返回时，后台请求可能已经完成，调用方不得假定写入未发生。 */
esp_err_t app_storage_nvs_get_blob(const char *ns, const char *key,
                                   void *out, size_t *len);
esp_err_t app_storage_nvs_set_blob(const char *ns, const char *key,
                                   const void *data, size_t len);

/* 异步写：数据在入队前复制，返回 ESP_OK 仅表示成功入队，不代表已落盘。
 * 实际写入结果由 storage_task 记录日志，适合 slow_tick 等不能阻塞的上下文。 */
esp_err_t app_storage_nvs_set_blob_async(const char *ns, const char *key,
                                         const void *data, size_t len);

esp_err_t app_storage_nvs_erase_key(const char *ns, const char *key);

#ifdef __cplusplus
}
#endif

#endif /* APP_STORAGE_H */
