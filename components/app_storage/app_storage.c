/* app_storage — 统一 Flash 访问服务（第一阶段：NVS；2026-12-03 第二阶段：LittleFS 大文件）
 *
 * 所有 nvs_flash/nvs/littlefs 调用都只发生在内部 RAM 栈的 storage_task 中。
 * 请求数据在入队前复制到内部 RAM，读回数据在请求完成后才拷给调用方，
 * 因此调用方的栈和数据缓冲可以位于 PSRAM。
 * LittleFS：板载 storage 分区（3M @ 0xC10000，架构 §7.4），VFS 挂载点 /store，
 * 承载 JS 脚本/静态资源/可更新大文件；单次请求载荷上限 512KB，
 * 更大数据由调用方分块（接口见 app_storage.h）。 */

#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_littlefs.h"

#include "app_storage.h"

#define STORAGE_CORE                1
#define STORAGE_PRIO                3
#define STORAGE_STACK_SIZE          4096
#define STORAGE_QUEUE_LEN           8
#define STORAGE_INIT_TIMEOUT_MS     5000

/* LittleFS 分区与挂载（架构 §7.4：分区名 storage,VFS 基路径 /store） */
#define STORAGE_FS_PARTITION        "storage"
#define STORAGE_FS_MOUNT            "/store"
#define STORAGE_FS_PATH_MAX         64      /* /store/xxx.js 级别,不含深目录 */

static const char *TAG = "app_storage";

typedef enum {
    STORAGE_OP_NVS_GET_BLOB,
    STORAGE_OP_NVS_SET_BLOB,
    STORAGE_OP_NVS_ERASE_KEY,
    STORAGE_OP_FS_WRITE,        /* 整文件写入（覆盖） */
    STORAGE_OP_FS_TRUNCATE,     /* 建空文件 / 截断（分块写的第一下） */
    STORAGE_OP_FS_APPEND,       /* 接在文件尾（分块写的后续块） */
    STORAGE_OP_FS_READ,         /* 整文件读出 */
    STORAGE_OP_FS_DELETE,
    STORAGE_OP_FS_SIZE,         /* 查文件大小（不存在返回 ESP_ERR_NOT_FOUND） */
    STORAGE_OP_FS_MKDIR,        /* 建目录（已是目录视为成功） */
    STORAGE_OP_FS_RENAME,       /* 改名:path → path2 */
    STORAGE_OP_FS_WRITE_ATOMIC, /* 原子整文件写:写 path.tmp 再改名成 path（2026-12-25） */
} storage_op_t;

typedef struct {
    storage_op_t op;
    char ns[NVS_NS_NAME_MAX_SIZE];
    char key[NVS_KEY_NAME_MAX_SIZE];
    char path[STORAGE_FS_PATH_MAX];   /* FS 类请求:完整 VFS 路径（/store/…） */
    char path2[STORAGE_FS_PATH_MAX];  /* 只有改名用:目标路径 */
    uint8_t *buf;                 /* 内部 RAM：FS/NVS 实际读写的数据 */
    size_t len;                   /* set/write: 数据长度；get/read: 输出容量 */
    size_t actual_len;            /* get/read: 返回的实际长度 */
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
static volatile bool s_fs_ready;   /* LittleFS 挂载成功标志（挂载在 NVS init 之后） */
/* 文件系统余量的缓存值:挂载时取一次,每次写 / 删 / 建目录后在本任务里刷新。
 * 对外只读这份缓存——栈在 PSRAM 的任务（如 httpd）不能自己调 esp_littlefs_info（要读 flash）。
 * 2026-12-24 给设备管理页的状态接口用 */
static volatile size_t s_fs_total;
static volatile size_t s_fs_used;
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

/* ---- LittleFS 执行体（storage_task 上下文,内部 RAM 栈）---- */

static void storage_execute_fs(storage_request_t *req)
{
    esp_err_t err = ESP_FAIL;

    switch (req->op) {
    case STORAGE_OP_FS_WRITE: {
        /* "w+b" 截断重写,天然覆盖语义;掉电安全由 LittleFS 保证（写入原子换页） */
        FILE *f = fopen(req->path, "w+b");
        if (f == NULL) { req->result = ESP_ERR_NOT_FOUND; return; }
        const size_t n = fwrite(req->buf, 1, req->len, f);
        err = (n == req->len) ? ESP_OK : ESP_FAIL;
        if (fclose(f) != 0 && err == ESP_OK) err = ESP_FAIL;
        break;
    }
    case STORAGE_OP_FS_TRUNCATE: {
        /* "wb":没有就建,有就清空。父目录必须已经在（接口不会自动建） */
        FILE *f = fopen(req->path, "wb");
        if (f == NULL) { req->result = ESP_ERR_NOT_FOUND; return; }
        err = (fclose(f) == 0) ? ESP_OK : ESP_FAIL;
        break;
    }
    case STORAGE_OP_FS_APPEND: {
        /* "ab":没有就建（分块写中途文件被删也不会写到别处） */
        FILE *f = fopen(req->path, "ab");
        if (f == NULL) { req->result = ESP_ERR_NOT_FOUND; return; }
        const size_t n = fwrite(req->buf, 1, req->len, f);
        err = (n == req->len) ? ESP_OK : ESP_FAIL;
        if (fclose(f) != 0 && err == ESP_OK) err = ESP_FAIL;
        break;
    }
    case STORAGE_OP_FS_READ: {
        FILE *f = fopen(req->path, "rb");
        if (f == NULL) { req->result = ESP_ERR_NOT_FOUND; return; }
        const size_t n = fread(req->buf, 1, req->len, f);
        const bool eof = feof(f) != 0;
        fclose(f);
        if (n == req->len || (n < req->len && eof)) {
            req->actual_len = n;
            err = ESP_OK;
        } else {
            err = ESP_FAIL;
        }
        break;
    }
    case STORAGE_OP_FS_DELETE:
        err = (remove(req->path) == 0) ? ESP_OK : ESP_ERR_NOT_FOUND;
        break;
    case STORAGE_OP_FS_SIZE: {
        struct stat st;
        if (stat(req->path, &st) == 0) {
            req->actual_len = (size_t)st.st_size;
            err = ESP_OK;
        } else {
            err = ESP_ERR_NOT_FOUND;
        }
        break;
    }
    case STORAGE_OP_FS_MKDIR: {
        if (mkdir(req->path, 0755) == 0) {
            err = ESP_OK;
            break;
        }
        struct stat st;   /* 已存在:得是目录才算成功 */
        err = (errno == EEXIST && stat(req->path, &st) == 0 && S_ISDIR(st.st_mode))
              ? ESP_OK : ESP_FAIL;
        break;
    }
    case STORAGE_OP_FS_RENAME:
        err = (rename(req->path, req->path2) == 0) ? ESP_OK : ESP_ERR_NOT_FOUND;
        break;
    case STORAGE_OP_FS_WRITE_ATOMIC: {
        /* 先写 <path>.tmp 再改名:LittleFS 改名是原子的,掉电最坏留一个 .tmp（读的时候不理它,
         * 下次写同名键时覆盖）。写坏了就把 .tmp 删掉,不留半截 */
        char tmp[STORAGE_FS_PATH_MAX + 8];   /* path 最多 63 字符 + ".tmp" */
        strlcpy(tmp, req->path, sizeof(tmp));
        strlcat(tmp, ".tmp", sizeof(tmp));
        FILE *f = fopen(tmp, "wb");
        if (f == NULL) { req->result = ESP_ERR_NOT_FOUND; return; }
        const size_t n = fwrite(req->buf, 1, req->len, f);
        err = (n == req->len) ? ESP_OK : ESP_FAIL;
        if (fclose(f) != 0 && err == ESP_OK) err = ESP_FAIL;
        if (err == ESP_OK) {
            err = (rename(tmp, req->path) == 0) ? ESP_OK : ESP_FAIL;
        }
        if (err != ESP_OK)
            remove(tmp);
        break;
    }
    default:
        err = ESP_ERR_INVALID_ARG;
        break;
    }
    req->result = err;
}

/* 查 LittleFS 余量并记进缓存。只能在 storage_task（内部 RAM 栈）里调——它要读 flash 里的文件系统元数据 */
static void storage_fs_refresh_info(void)
{
    size_t total = 0, used = 0;
    if (esp_littlefs_info(STORAGE_FS_PARTITION, &total, &used) == ESP_OK) {
        s_fs_total = total;
        s_fs_used = used;
    }
}

static esp_err_t storage_fs_init(void)
{
    /* 首次挂载自动格式化（分区全新无文件系统时 FORMAT_IF_MOUNT_FAILED） */
    esp_vfs_littlefs_conf_t conf = {
        .base_path = STORAGE_FS_MOUNT,
        .partition_label = STORAGE_FS_PARTITION,
        .format_if_mount_failed = true,
        .dont_mount = false,
    };
    esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "littlefs mount failed (%s), partition '%s' unusable",
                 esp_err_to_name(err), STORAGE_FS_PARTITION);
        return err;
    }

    storage_fs_refresh_info();
    ESP_LOGI(TAG, "littlefs mounted at %s: total %u KB, used %u B",
             STORAGE_FS_MOUNT, (unsigned)(s_fs_total / 1024), (unsigned)s_fs_used);
    return ESP_OK;
}

static void storage_complete_request(storage_request_t *req)
{
    if (req->done == NULL) {
        /* 异步请求:没人等结果,成败只记日志 */
        if (req->op == STORAGE_OP_FS_WRITE_ATOMIC) {
            if (req->result == ESP_OK)
                ESP_LOGI(TAG, "async file write done: %s (%u B)", req->path, (unsigned)req->len);
            else
                ESP_LOGE(TAG, "async file write failed: %s: %s", req->path, esp_err_to_name(req->result));
        } else if (req->result == ESP_OK) {
            ESP_LOGI(TAG, "async nvs write done: %s/%s (%u B)", req->ns, req->key, (unsigned)req->len);
        } else {
            ESP_LOGE(TAG, "async nvs write failed: %s/%s: %s", req->ns, req->key, esp_err_to_name(req->result));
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

    /* LittleFS 挂载放在 give s_init_done 之前:app_storage_init() 返回时
     * NVS 与 FS 就绪状态同时确定,调用方不存在"init 已返回但 FS 未就绪"窗口。
     * 挂载失败不阻断 NVS 服务:FS 接口返回 INVALID_STATE,应用按
     * "无大文件存储"降级运行（JS 资源缺失仅影响扩展功能）。 */
    s_fs_ready = (storage_fs_init() == ESP_OK);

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

        switch (req->op) {
        case STORAGE_OP_FS_WRITE:
        case STORAGE_OP_FS_TRUNCATE:
        case STORAGE_OP_FS_APPEND:
        case STORAGE_OP_FS_READ:
        case STORAGE_OP_FS_DELETE:
        case STORAGE_OP_FS_SIZE:
        case STORAGE_OP_FS_MKDIR:
        case STORAGE_OP_FS_RENAME:
        case STORAGE_OP_FS_WRITE_ATOMIC:
            if (s_fs_ready) storage_execute_fs(req);
            else req->result = ESP_ERR_INVALID_STATE;
            /* 写 / 删 / 建目录 / 改名会改变余量,顺手刷新缓存（读和查大小不会;改名本身不改,原子写里含写） */
            if (s_fs_ready && req->op != STORAGE_OP_FS_READ && req->op != STORAGE_OP_FS_SIZE &&
                req->op != STORAGE_OP_FS_RENAME)
                storage_fs_refresh_info();
            break;
        default:
            storage_execute_nvs(req);
            break;
        }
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

/* ---- LittleFS 大文件接口（2026-12-03 第二阶段）----
 * 语义与 NVS 接口同构:同步、超时 5s、数据入队前拷内部 RAM。
 * 路径以 "/store/" 开头（唯一合法前缀,接口内部校验）。 */

static esp_err_t storage_fs_validate_path(const char *path)
{
    if (path == NULL) return ESP_ERR_INVALID_ARG;
    const size_t n = strnlen(path, STORAGE_FS_PATH_MAX);
    if (n == 0 || n >= STORAGE_FS_PATH_MAX) return ESP_ERR_INVALID_ARG;
    if (strncmp(path, STORAGE_FS_MOUNT "/", sizeof(STORAGE_FS_MOUNT)) != 0) {
        return ESP_ERR_INVALID_ARG;   /* 只准走 /store/ 前缀 */
    }
    return ESP_OK;
}

static storage_request_t *storage_fs_request_alloc(storage_op_t op,
                                                   const char *path,
                                                   size_t buf_len, bool sync)
{
    storage_request_t *req = heap_caps_calloc(1, sizeof(*req),
                                              MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (req == NULL) return NULL;
    req->op = op;
    req->len = buf_len;
    req->result = ESP_ERR_INVALID_STATE;
    strlcpy(req->path, path, sizeof(req->path));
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

/* FS 请求提交:与 storage_submit 同构,ready 判定换成 FS 的 */
static esp_err_t storage_fs_submit(storage_request_t *req)
{
    if (!s_fs_ready || s_queue == NULL) {
        storage_request_free(req);
        return ESP_ERR_INVALID_STATE;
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
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t err = req->result;
    xSemaphoreGive(s_state_lock);
    storage_request_free(req);
    return err;
}

esp_err_t app_storage_file_write(const char *path, const void *data, size_t len)
{
    esp_err_t err = storage_fs_validate_path(path);
    if (err != ESP_OK) return err;
    if (data == NULL || len == 0 || len > APP_STORAGE_FILE_MAX_RW) {
        return len > APP_STORAGE_FILE_MAX_RW ? ESP_ERR_INVALID_SIZE : ESP_ERR_INVALID_ARG;
    }

    storage_request_t *req = storage_fs_request_alloc(STORAGE_OP_FS_WRITE,
                                                      path, len, true);
    if (req == NULL) return ESP_ERR_NO_MEM;
    memcpy(req->buf, data, len);   /* PSRAM 数据不直接进 flash 驱动（契约①③） */
    return storage_fs_submit(req);
}

esp_err_t app_storage_file_write_begin(const char *path)
{
    esp_err_t err = storage_fs_validate_path(path);
    if (err != ESP_OK) return err;

    storage_request_t *req = storage_fs_request_alloc(STORAGE_OP_FS_TRUNCATE,
                                                      path, 0, true);
    if (req == NULL) return ESP_ERR_NO_MEM;
    return storage_fs_submit(req);
}

esp_err_t app_storage_file_write_append(const char *path, const void *data, size_t len)
{
    esp_err_t err = storage_fs_validate_path(path);
    if (err != ESP_OK) return err;
    if (data == NULL || len == 0 || len > APP_STORAGE_FILE_CHUNK) {
        return (len > APP_STORAGE_FILE_CHUNK) ? ESP_ERR_INVALID_SIZE : ESP_ERR_INVALID_ARG;
    }

    storage_request_t *req = storage_fs_request_alloc(STORAGE_OP_FS_APPEND,
                                                      path, len, true);
    if (req == NULL) return ESP_ERR_NO_MEM;
    memcpy(req->buf, data, len);
    return storage_fs_submit(req);
}

esp_err_t app_storage_file_read(const char *path, void *out, size_t *len)
{
    esp_err_t err = storage_fs_validate_path(path);
    if (err != ESP_OK) return err;
    if (out == NULL || len == NULL || *len == 0 || *len > APP_STORAGE_FILE_MAX_RW) {
        return (*len > APP_STORAGE_FILE_MAX_RW) ? ESP_ERR_INVALID_SIZE : ESP_ERR_INVALID_ARG;
    }
    const size_t capacity = *len;

    storage_request_t *req = storage_fs_request_alloc(STORAGE_OP_FS_READ,
                                                      path, capacity, true);
    if (req == NULL) return ESP_ERR_NO_MEM;

    if (!s_fs_ready || s_queue == NULL) {
        storage_request_free(req);
        return ESP_ERR_INVALID_STATE;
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

esp_err_t app_storage_file_delete(const char *path)
{
    esp_err_t err = storage_fs_validate_path(path);
    if (err != ESP_OK) return err;

    storage_request_t *req = storage_fs_request_alloc(STORAGE_OP_FS_DELETE,
                                                      path, 0, true);
    if (req == NULL) return ESP_ERR_NO_MEM;
    return storage_fs_submit(req);
}

esp_err_t app_storage_file_size(const char *path, size_t *size)
{
    esp_err_t err = storage_fs_validate_path(path);
    if (err != ESP_OK) return err;
    if (size == NULL) return ESP_ERR_INVALID_ARG;

    storage_request_t *req = storage_fs_request_alloc(STORAGE_OP_FS_SIZE,
                                                      path, 0, true);
    if (req == NULL) return ESP_ERR_NO_MEM;

    if (!s_fs_ready || s_queue == NULL) {
        storage_request_free(req);
        return ESP_ERR_INVALID_STATE;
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
    if (err == ESP_OK) *size = req->actual_len;
    xSemaphoreGive(s_state_lock);
    storage_request_free(req);
    return err;
}

esp_err_t app_storage_dir_create(const char *path)
{
    esp_err_t err = storage_fs_validate_path(path);
    if (err != ESP_OK) return err;

    storage_request_t *req = storage_fs_request_alloc(STORAGE_OP_FS_MKDIR,
                                                      path, 0, true);
    if (req == NULL) return ESP_ERR_NO_MEM;
    return storage_fs_submit(req);
}

esp_err_t app_storage_file_rename(const char *from, const char *to)
{
    esp_err_t err = storage_fs_validate_path(from);
    if (err != ESP_OK) return err;
    err = storage_fs_validate_path(to);
    if (err != ESP_OK) return err;

    storage_request_t *req = storage_fs_request_alloc(STORAGE_OP_FS_RENAME,
                                                      from, 0, true);
    if (req == NULL) return ESP_ERR_NO_MEM;
    strlcpy(req->path2, to, sizeof(req->path2));
    return storage_fs_submit(req);
}

esp_err_t app_storage_file_write_async(const char *path, const void *data, size_t len)
{
    esp_err_t err = storage_fs_validate_path(path);
    if (err != ESP_OK) return err;
    if (data == NULL || len == 0 || len > APP_STORAGE_FILE_CHUNK) {
        return (len > APP_STORAGE_FILE_CHUNK) ? ESP_ERR_INVALID_SIZE : ESP_ERR_INVALID_ARG;
    }

    storage_request_t *req = storage_fs_request_alloc(STORAGE_OP_FS_WRITE_ATOMIC,
                                                      path, len, false);
    if (req == NULL) return ESP_ERR_NO_MEM;
    memcpy(req->buf, data, len);   /* PSRAM 数据不直接进 flash 驱动（契约①③） */
    return storage_fs_submit(req);
}

/* 文件系统余量（缓存值）:任意任务可调,不碰 flash;没挂上返回 INVALID_STATE */
esp_err_t app_storage_fs_info(size_t *total, size_t *used)
{
    if (total == NULL || used == NULL) return ESP_ERR_INVALID_ARG;
    if (!s_fs_ready || s_fs_total == 0) return ESP_ERR_INVALID_STATE;
    *total = s_fs_total;
    *used = s_fs_used;
    return ESP_OK;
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
