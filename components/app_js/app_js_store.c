/* app_js_store — 原生接口 store.*（2026-12-22）:脚本的小键值存储
 *
 *   2026-12-25 起搬 LittleFS 文件（设计/自定义界面与脚本槽位设计.md §4.3,方案 B）:每个脚本实例一个目录
 *   /store/js/<实例名>（wx0~wx3、c0~c3）,键 = 文件名、值 = 文件内容;各实例的存储互相看不见。
 *   locs（地点库）是共享的只读键:仍在 NVS js/locs（设备管理页写）,所有实例读同一份,set / del 它抛异常。
 *
 *   store.get(key) → string | null    没有返回 null。同步读,经 storage_task,最多等 5 秒（平时几毫秒）
 *   store.set(key, value) → bool      异步写:返回 true 只表示已交给 storage_task 落盘——那边写 <键>.tmp、
 *                                     再改名成 <键>（两步在同一次执行里做完,排在它后面的读一定看到新值;
 *                                     掉电最坏留一个 .tmp,读的时候不理它,下次写同名键时覆盖）。
 *                                     值传空串 = 删掉这个键
 *   store.del(key) → bool
 * 键名 1~15 个字符、只许 A-Z a-z 0-9 _ -(它们就是文件名);值 ≤4000 字节。只有"显式保存"这一个口子,
 * 不做 localStorage 式自动落盘（架构文档 2026-12-02 补注定的）。实际 flash 操作全在 storage_task,本任务不碰 flash 驱动。
 *
 * 换固件后的搬迁（app_js_init 调一次,幂等）:老的 NVS js/wx、wxd、wxloc 是天气缓存的三个键,开机搬到
 * /store/js/wx0/ 下的同名文件、再清掉 NVS 里的（省 85 个条目）;搬过就没有了,不会再走。 */

#include <string.h>
#include <stdio.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs.h"       /* ESP_ERR_NVS_NOT_FOUND（nvs_get_blob 原样返回的错误码） */

#include "quickjs.h"
#include "app_storage.h"

#include "app_js.h"
#include "app_js_internal.h"

static const char *TAG = "app_js_store";

#define STORE_LOC_KEY    "locs"      /* 共享的只读键（NVS,设备管理页写） */
#define STORE_PATH_MAX    (APP_JS_DIR_MAX + APP_JS_STORE_KEY_MAX + 1)

/* 键名合法 = 1~15 个字符、只许文件名用的那几个字符。非法抛异常 */
static bool key_ok(const char *key)
{
    const size_t n = strlen(key);

    if (n == 0 || n > APP_JS_STORE_KEY_MAX)
        return false;
    for (size_t i = 0; i < n; i++) {
        const char c = key[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-'))
            return false;
    }
    return true;
}

/* 取键名:非法返回 NULL（已抛异常） */
static const char *get_key(JSContext *ctx, JSValueConst v)
{
    const char *key = JS_ToCStringLen2(ctx, NULL, v, 0);

    if (key == NULL)
        return NULL;
    if (!key_ok(key)) {
        JS_FreeCString(ctx, key);
        JS_ThrowTypeError(ctx, "store: key must be 1..%d characters, only A-Z a-z 0-9 _ -",
                          APP_JS_STORE_KEY_MAX);
        return NULL;
    }
    return key;
}

/* 某实例某键的文件路径（对外:别的模块按实例名拼） */
esp_err_t app_js_store_path(char *out, size_t cap, const char *inst_name, const char *key)
{
    int n;

    if (out == NULL || cap == 0 || inst_name == NULL || inst_name[0] == '\0' || !key_ok(key))
        return ESP_ERR_INVALID_ARG;
    n = snprintf(out, cap, "%s/%s/%s", APP_JS_STORE_ROOT, inst_name, key);
    return (n > 0 && (size_t)n < cap) ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

/* 这个实例的某键的文件路径:<实例目录>/<键> */
static esp_err_t inst_path(char *out, size_t cap, const app_js_inst_t *in, const char *key)
{
    int n = snprintf(out, cap, "%s/%s", in->dir, key);

    return (n > 0 && (size_t)n < cap) ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

/* 读文件内容成字符串;没有返回 JS_NULL;别的错抛异常 */
static JSValue file_get(JSContext *ctx, const app_js_inst_t *in, const char *key)
{
    char path[STORE_PATH_MAX];
    void *buf;
    size_t len;
    esp_err_t err;
    JSValue out;

    if (inst_path(path, sizeof(path), in, key) != ESP_OK)
        return JS_ThrowInternalError(ctx, "store.get: path too long");
    buf = heap_caps_malloc(APP_JS_STORE_VAL_MAX, MALLOC_CAP_SPIRAM);
    if (buf == NULL)
        return JS_ThrowInternalError(ctx, "store.get: no memory");
    len = APP_JS_STORE_VAL_MAX;
    err = app_storage_file_read(path, buf, &len);
    if (err == ESP_OK) {
        out = JS_NewStringLen(ctx, buf, len);
    } else if (err == ESP_ERR_NOT_FOUND) {
        out = JS_NULL;
    } else {
        ESP_LOGE(TAG, "[%s] get %s failed: %s", in->name, key, esp_err_to_name(err));
        out = JS_ThrowInternalError(ctx, "store.get failed (%s)", esp_err_to_name(err));
    }
    heap_caps_free(buf);
    return out;
}

/* 删文件;没有也算成功（幂等） */
static esp_err_t file_del(const app_js_inst_t *in, const char *key)
{
    char path[STORE_PATH_MAX];

    if (inst_path(path, sizeof(path), in, key) != ESP_OK)
        return ESP_ERR_INVALID_SIZE;
    const esp_err_t err = app_storage_file_delete(path);
    return (err == ESP_ERR_NOT_FOUND) ? ESP_OK : err;
}

static JSValue store_get(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    app_js_inst_t *in = app_js_inst_of(ctx);
    const char *key;
    void *buf;
    size_t len;
    esp_err_t err;
    JSValue out;

    (void)this_val;
    if (argc < 1)
        return JS_ThrowTypeError(ctx, "store.get(key)");
    key = get_key(ctx, argv[0]);
    if (key == NULL)
        return JS_EXCEPTION;
    if (strcmp(key, STORE_LOC_KEY) != 0) {
        out = file_get(ctx, in, key);   /* 这个实例自己的目录 */
        JS_FreeCString(ctx, key);
        return out;
    }

    /* locs:共享的只读键,还在 NVS（设备管理页写的就是那里） */
    buf = heap_caps_malloc(APP_STORAGE_NVS_MAX_BLOB, MALLOC_CAP_SPIRAM);
    if (buf == NULL) {
        JS_FreeCString(ctx, key);
        return JS_ThrowInternalError(ctx, "store.get: no memory");
    }
    len = APP_STORAGE_NVS_MAX_BLOB;
    err = app_storage_nvs_get_blob(APP_JS_STORE_NS, key, buf, &len);
    JS_FreeCString(ctx, key);
    if (err == ESP_OK) {
        out = JS_NewStringLen(ctx, buf, len);
    } else if (err == ESP_ERR_NOT_FOUND || err == ESP_ERR_NVS_NOT_FOUND) {
        out = JS_NULL;
    } else {
        ESP_LOGE(TAG, "[%s] get locs failed: %s", in->name, esp_err_to_name(err));
        out = JS_ThrowInternalError(ctx, "store.get failed (%s)", esp_err_to_name(err));
    }
    heap_caps_free(buf);
    return out;
}

static JSValue store_set(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    app_js_inst_t *in = app_js_inst_of(ctx);
    const char *key;
    const char *val;
    size_t vlen;
    char path[STORE_PATH_MAX];
    esp_err_t err;

    (void)this_val;
    if (argc < 2)
        return JS_ThrowTypeError(ctx, "store.set(key, value)");
    key = get_key(ctx, argv[0]);
    if (key == NULL)
        return JS_EXCEPTION;
    if (strcmp(key, STORE_LOC_KEY) == 0) {
        JS_FreeCString(ctx, key);
        return JS_ThrowTypeError(ctx, "store: '%s' is read-only (edit it on the device page)", STORE_LOC_KEY);
    }
    val = JS_ToCStringLen2(ctx, &vlen, argv[1], 0);
    if (val == NULL) {
        JS_FreeCString(ctx, key);
        return JS_EXCEPTION;
    }
    if (vlen > APP_JS_STORE_VAL_MAX) {
        JS_FreeCString(ctx, val);
        JS_FreeCString(ctx, key);
        return JS_ThrowTypeError(ctx, "store.set: value too long (max %d bytes)", APP_JS_STORE_VAL_MAX);
    }
    err = inst_path(path, sizeof(path), in, key);
    if (err == ESP_OK)
        err = (vlen == 0) ? file_del(in, key) : app_storage_file_write_async(path, val, vlen);
    JS_FreeCString(ctx, val);
    if (err != ESP_OK)
        ESP_LOGE(TAG, "[%s] set %s failed: %s", in->name, key, esp_err_to_name(err));
    JS_FreeCString(ctx, key);
    return JS_NewBool(ctx, err == ESP_OK);
}

static JSValue store_del(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    app_js_inst_t *in = app_js_inst_of(ctx);
    const char *key;
    esp_err_t err;

    (void)this_val;
    if (argc < 1)
        return JS_ThrowTypeError(ctx, "store.del(key)");
    key = get_key(ctx, argv[0]);
    if (key == NULL)
        return JS_EXCEPTION;
    if (strcmp(key, STORE_LOC_KEY) == 0) {
        JS_FreeCString(ctx, key);
        return JS_ThrowTypeError(ctx, "store: '%s' is read-only (edit it on the device page)", STORE_LOC_KEY);
    }
    err = file_del(in, key);
    if (err != ESP_OK)
        ESP_LOGE(TAG, "[%s] del %s failed: %s", in->name, key, esp_err_to_name(err));
    JS_FreeCString(ctx, key);
    return JS_NewBool(ctx, err == ESP_OK);
}

bool app_js_store_register(JSContext *ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue obj = JS_NewObject(ctx);

    JS_SetPropertyStr(ctx, obj, "get", JS_NewCFunction(ctx, store_get, "get", 1));
    JS_SetPropertyStr(ctx, obj, "set", JS_NewCFunction(ctx, store_set, "set", 2));
    JS_SetPropertyStr(ctx, obj, "del", JS_NewCFunction(ctx, store_del, "del", 1));
    JS_SetPropertyStr(ctx, global, "store", obj);
    JS_FreeValue(ctx, global);
    return true;
}

esp_err_t app_js_store_migrate(void)
{
    /* 老天气脚本存在 NVS js 里的三个键（components/app_js/scripts/weather.js 的键名没改） */
    static const char *const k_keys[] = { "wx", "wxd", "wxloc" };
    static const char *const k_inst = "wx0";
    void *buf;
    esp_err_t first = ESP_OK;
    char path[STORE_PATH_MAX];
    char dir[APP_JS_DIR_MAX];

    snprintf(dir, sizeof(dir), "%s/%s", APP_JS_STORE_ROOT, k_inst);
    esp_err_t err = app_storage_dir_create(dir);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "migrate: dir %s unusable: %s", dir, esp_err_to_name(err));
        return err;
    }
    buf = heap_caps_malloc(APP_STORAGE_NVS_MAX_BLOB, MALLOC_CAP_SPIRAM);
    if (buf == NULL)
        return ESP_ERR_NO_MEM;
    for (size_t i = 0; i < sizeof(k_keys) / sizeof(k_keys[0]); i++) {
        size_t len = APP_STORAGE_NVS_MAX_BLOB;
        err = app_storage_nvs_get_blob(APP_JS_STORE_NS, k_keys[i], buf, &len);
        if (err != ESP_OK)
            continue;   /* 没有这个键 = 搬过了（或从来没有） */
        if (app_js_store_path(path, sizeof(path), k_inst, k_keys[i]) == ESP_OK)
            err = app_storage_file_write(path, buf, len);
        else
            err = ESP_ERR_INVALID_SIZE;
        if (err == ESP_OK) {
            err = app_storage_nvs_erase_key(APP_JS_STORE_NS, k_keys[i]);
            ESP_LOGI(TAG, "migrated nvs js/%s -> %s (%u B)", k_keys[i], path, (unsigned)len);
        } else {
            ESP_LOGW(TAG, "migrate %s failed: %s (left in nvs)", k_keys[i], esp_err_to_name(err));
        }
        if (err != ESP_OK && first == ESP_OK)
            first = err;
    }
    heap_caps_free(buf);
    return first;
}
