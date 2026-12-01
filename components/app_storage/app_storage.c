/* app_storage — 统一 Flash 访问服务（第一阶段：NVS）
 *
 * 所有 nvs_flash/nvs 调用都只发生在内部 RAM 栈的 storage_task 中。
 * 请求数据在入队前复制到内部 RAM，读回数据在请求完成后才拷给调用方，
 * 因此调用方的栈和数据缓冲可以位于 PSRAM。大文件后续由 LittleFS 分块接口承载。 */

#include <stdbool.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "app_storage.h"

#define STORAGE_CORE                1
#define STORAGE_PRIO                3
#define STORAGE_STACK_SIZE          4096
#define STORAGE_QUEUE_LEN           8
#define STORAGE_INIT_TIMEOUT_MS     5000

static const char *TAG = "app_storage";

typedef enum {
    STORAGE_OP_NVS_GET_BLOB,
    STORAGE_OP_NVS_SET_BLOB,
    STORAGE_OP_NVS_ERASE_KEY,
} storage_op_t;

typedef struct {
    storage_op_t op;
    char ns[NVS_NS_NAME_MAX_SIZE];
    char key[NVS_KEY_NAME_MAX_SIZE];
    uint8_t *buf;                 /* 内部 RAM：NVS 实际读写的数据 */
    size_t len;                   /* set: 数据长度；get: 输出容量 */
    size_t actual_len;            /* get: NVS 返回的实际长度 */
    SemaphoreHandle_t done;       /* NULL 表示异步请求 */
    esp_err_t result;
    bool completed;
    bool abandoned;
} storage_request_t;

static QueueHandle_t s_queue;
static TaskHandle_t s_task;
static StaticTask_t s_task_tcb;
static StackType_t s_task_stack[STORAGE_STACK_SIZE / sizeof(StackType_t)];
static SemaphoreHandle_t s_init_done;
static SemaphoreHandle_t s_state_lock;
static volatile bool s_nvs_ready;
static esp_err_t s_init_err = ESP_ERR_INVALID_STATE;

static esp_err_t storage_validate_name(const char *name)
{
    if (name == NULL || name[0] == '\0') return ESP_ERR_INVALID_ARG;
    return strnlen(name, NVS_KEY_NAME_MAX_SIZE) < NVS_KEY_NAME_MAX_SIZE
           ? ESP_OK : ESP_ERR_INVALID_ARG;
}

static esp_err_t storage_validate_names(const char *ns, const char *key)
{
    esp_err_t err = storage_validate_name(ns);
    if (err != ESP_OK) return err;
    return storage_validate_name(key);
}

static void storage_request_free(storage_request_t *req)
{
    if (req == NULL) return;
    if (req->done != NULL) vSemaphoreDelete(req->done);
    heap_caps_free(req->buf);
    heap_caps_free(req);
}

static storage_request_t *storage_request_alloc(storage_op_t op,
                                                const char *ns, const char *key,
                                                size_t buf_len, bool sync)
{
    storage_request_t *req = heap_caps_calloc(1, sizeof(*req),
                                              MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (req == NULL) return NULL;

    req->op = op;
    req->len = buf_len;
    req->result = ESP_ERR_INVALID_STATE;
    strlcpy(req->ns, ns, sizeof(req->ns));
    strlcpy(req->key, key, sizeof(req->key));

    if (buf_len > 0) {
        req->buf = heap_caps_malloc(buf_len, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (req->buf == NULL) {
            storage_request_free(req);
            return NULL;
        }
    }
    if (sync) {
        req->done = xSemaphoreCreateBinary();
        if (req->done == NULL) {
            storage_request_free(req);
            return NULL;
        }
    }
    return req;
}

static esp_err_t storage_nvs_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "nvs partition issue, erasing and retrying: %s", esp_err_to_name(err));
        err = nvs_flash_erase();
        if (err == ESP_OK) err = nvs_flash_init();
    }
    return err;
}

static void storage_execute_nvs(storage_request_t *req)
{
    nvs_handle_t handle;
    esp_err_t err;

    if (req->op == STORAGE_OP_NVS_GET_BLOB) {
        err = nvs_open(req->ns, NVS_READONLY, &handle);
        if (err == ESP_OK) {
            req->actual_len = req->len;
            err = nvs_get_blob(handle, req->key, req->buf, &req->actual_len);
            nvs_close(handle);
        }
    } else {
        err = nvs_open(req->ns, NVS_READWRITE, &handle);
        if (err == ESP_OK) {
            if (req->op == STORAGE_OP_NVS_SET_BLOB) {
                err = nvs_set_blob(handle, req->key, req->buf, req->len);
            } else {
                err = nvs_erase_key(handle, req->key);
            }
            if (err == ESP_OK) err = nvs_commit(handle);
            nvs_close(handle);
        }
    }
    req->result = err;
}

static void storage_complete_request(storage_request_t *req)
{
    if (req->done == NULL) {
        if (req->result == ESP_OK) {
            ESP_LOGI(TAG, "async nvs write done: %s/%s (%u B)",
                     req->ns, req->key, (unsigned)req->len);
        } else {
            ESP_LOGE(TAG, "async nvs write failed: %s/%s: %s",
                     req->ns, req->key, esp_err_to_name(req->result));
        }
        storage_request_free(req);
        return;
    }

    /* 与同步调用方的超时处理互斥：获胜的一方负责释放请求。
     * 完成信号在锁内发出，调用方取锁后才释放信号量，避免完成竞态。 */
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    if (req->abandoned) {
        xSemaphoreGive(s_state_lock);
        storage_request_free(req);
        return;
    }
    req->completed = true;
    xSemaphoreGive(req->done);
    xSemaphoreGive(s_state_lock);
}

static void storage_task(void *arg)
{
    (void)arg;

    s_init_err = storage_nvs_init();
    s_nvs_ready = (s_init_err == ESP_OK);
    if (s_init_err == ESP_OK) {
        ESP_LOGI(TAG, "storage_task ready: internal stack %u B, core %d, nvs ready",
                 (unsigned)STORAGE_STACK_SIZE, STORAGE_CORE);
    } else {
        ESP_LOGE(TAG, "nvs init failed: %s", esp_err_to_name(s_init_err));
    }
    xSemaphoreGive(s_init_done);

    for (;;) {
        storage_request_t *req = NULL;
        if (xQueueReceive(s_queue, &req, portMAX_DELAY) != pdTRUE || req == NULL) continue;

        if (req->done != NULL) {
            xSemaphoreTake(s_state_lock, portMAX_DELAY);
            const bool abandoned = req->abandoned;
            xSemaphoreGive(s_state_lock);
            if (abandoned) {
                storage_request_free(req);
                continue;
            }
        }

        storage_execute_nvs(req);
        storage_complete_request(req);
    }
}

static esp_err_t storage_submit(storage_request_t *req)
{
    if (!s_nvs_ready || s_queue == NULL) {
        const esp_err_t err = s_init_err == ESP_OK ? ESP_ERR_INVALID_STATE : s_init_err;
        storage_request_free(req);
        return err;
    }

    if (xQueueSend(s_queue, &req, pdMS_TO_TICKS(APP_STORAGE_NVS_TIMEOUT_MS)) != pdTRUE) {
        storage_request_free(req);
        return ESP_ERR_TIMEOUT;
    }
    if (req->done == NULL) return ESP_OK;

    const BaseType_t signaled = xSemaphoreTake(req->done,
                                               pdMS_TO_TICKS(APP_STORAGE_NVS_TIMEOUT_MS));
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    if (signaled != pdTRUE && !req->completed) {
        req->abandoned = true;
        xSemaphoreGive(s_state_lock);
        return ESP_ERR_TIMEOUT;   /* storage_task 随后释放请求 */
    }

    esp_err_t err = req->result;
    xSemaphoreGive(s_state_lock);
    storage_request_free(req);
    return err;
}

esp_err_t app_storage_nvs_get_blob(const char *ns, const char *key,
                                   void *out, size_t *len)
{
    esp_err_t err = storage_validate_names(ns, key);
    if (err != ESP_OK) return err;
    if (out == NULL || len == NULL || *len == 0 || *len > APP_STORAGE_NVS_MAX_BLOB) {
        return ESP_ERR_INVALID_ARG;
    }

    const size_t capacity = *len;
    storage_request_t *req = storage_request_alloc(STORAGE_OP_NVS_GET_BLOB,
                                                   ns, key, capacity, true);
    if (req == NULL) return ESP_ERR_NO_MEM;

    /* 与通用提交路径分开，便于只在请求确定完成后复制读回数据。 */
    if (!s_nvs_ready || s_queue == NULL) {
        const esp_err_t state_err = s_init_err == ESP_OK ? ESP_ERR_INVALID_STATE : s_init_err;
        storage_request_free(req);
        return state_err;
    }
    if (xQueueSend(s_queue, &req, pdMS_TO_TICKS(APP_STORAGE_NVS_TIMEOUT_MS)) != pdTRUE) {
        storage_request_free(req);
        return ESP_ERR_TIMEOUT;
    }

    const BaseType_t signaled = xSemaphoreTake(req->done,
                                               pdMS_TO_TICKS(APP_STORAGE_NVS_TIMEOUT_MS));
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    if (signaled != pdTRUE && !req->completed) {
        req->abandoned = true;
        xSemaphoreGive(s_state_lock);
        return ESP_ERR_TIMEOUT;
    }

    err = req->result;
    *len = req->actual_len;
    if (err == ESP_OK) {
        if (req->actual_len > capacity) {
            err = ESP_ERR_INVALID_SIZE;
        } else {
            memcpy(out, req->buf, req->actual_len);
        }
    }
    xSemaphoreGive(s_state_lock);
    storage_request_free(req);
    return err;
}

static esp_err_t storage_set_blob(const char *ns, const char *key,
                                  const void *data, size_t len, bool async)
{
    esp_err_t err = storage_validate_names(ns, key);
    if (err != ESP_OK) return err;
    if (data == NULL || len == 0 || len > APP_STORAGE_NVS_MAX_BLOB) {
        return len > APP_STORAGE_NVS_MAX_BLOB ? ESP_ERR_INVALID_SIZE : ESP_ERR_INVALID_ARG;
    }

    storage_request_t *req = storage_request_alloc(STORAGE_OP_NVS_SET_BLOB,
                                                   ns, key, len, !async);
    if (req == NULL) return ESP_ERR_NO_MEM;
    memcpy(req->buf, data, len);   /* PSRAM 调用方的数据不会直接进入 NVS 驱动 */
    return storage_submit(req);
}

esp_err_t app_storage_nvs_set_blob(const char *ns, const char *key,
                                   const void *data, size_t len)
{
    return storage_set_blob(ns, key, data, len, false);
}

esp_err_t app_storage_nvs_set_blob_async(const char *ns, const char *key,
                                         const void *data, size_t len)
{
    return storage_set_blob(ns, key, data, len, true);
}

esp_err_t app_storage_nvs_erase_key(const char *ns, const char *key)
{
    esp_err_t err = storage_validate_names(ns, key);
    if (err != ESP_OK) return err;

    storage_request_t *req = storage_request_alloc(STORAGE_OP_NVS_ERASE_KEY,
                                                   ns, key, 0, true);
    if (req == NULL) return ESP_ERR_NO_MEM;
    return storage_submit(req);
}

esp_err_t app_storage_init(void)
{
    if (s_task != NULL) return s_init_err;

    s_init_done = xSemaphoreCreateBinary();
    s_state_lock = xSemaphoreCreateMutex();
    s_queue = xQueueCreate(STORAGE_QUEUE_LEN, sizeof(storage_request_t *));
    if (s_init_done == NULL || s_state_lock == NULL || s_queue == NULL) {
        if (s_init_done != NULL) vSemaphoreDelete(s_init_done);
        if (s_state_lock != NULL) vSemaphoreDelete(s_state_lock);
        if (s_queue != NULL) vQueueDelete(s_queue);
        s_init_done = NULL;
        s_state_lock = NULL;
        s_queue = NULL;
        return ESP_ERR_NO_MEM;
    }

    memset(s_task_stack, 0xA5, sizeof(s_task_stack));
    s_task = xTaskCreateStaticPinnedToCore(storage_task, "storage_task",
                                           STORAGE_STACK_SIZE, NULL, STORAGE_PRIO,
                                           s_task_stack, &s_task_tcb, STORAGE_CORE);
    if (s_task == NULL) {
        vSemaphoreDelete(s_init_done);
        vSemaphoreDelete(s_state_lock);
        vQueueDelete(s_queue);
        s_init_done = NULL;
        s_state_lock = NULL;
        s_queue = NULL;
        return ESP_ERR_NO_MEM;
    }

    if (xSemaphoreTake(s_init_done, pdMS_TO_TICKS(STORAGE_INIT_TIMEOUT_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    if (s_init_err != ESP_OK) return s_init_err;
    return ESP_OK;
}
