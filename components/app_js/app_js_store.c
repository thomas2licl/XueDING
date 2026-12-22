/* app_js_store — 原生接口 store.*（2026-12-22）:脚本的小键值存储,落 NVS 命名空间 "js"
 *
 *   store.get(key) → string | null    没有返回 null
 *   store.set(key, value) → bool      异步写:返回 true 只表示已交给 storage_task 落盘
 *                                     （值传空串 = 删掉这个键）
 *   store.del(key) → bool
 * 键名 ≤15 字符、值 ≤4000 字节。只有"显式保存"这一个口子,不做 localStorage 式自动落盘
 * （架构文档 2026-12-02 补注定的）。实际 flash 操作全在 storage_task,本任务不碰 flash 驱动。 */

#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs.h"       /* ESP_ERR_NVS_NOT_FOUND（nvs_get_blob 原样返回的错误码） */

#include "quickjs.h"
#include "app_storage.h"

#include "app_js_internal.h"

static const char *TAG = "app_js_store";

#define STORE_NS        "js"
#define STORE_KEY_MAX   15         /* NVS 键名上限 */
#define STORE_VAL_MAX   4000       /* 值上限（< APP_STORAGE_NVS_MAX_BLOB） */

/* 取键名:非法返回 NULL（已抛异常） */
static const char *get_key(JSContext *ctx, JSValueConst v)
{
    const char *key = JS_ToCStringLen2(ctx, NULL, v, 0);

    if (key == NULL)
        return NULL;
    if (key[0] == '\0' || strlen(key) > STORE_KEY_MAX) {
        JS_FreeCString(ctx, key);
        JS_ThrowTypeError(ctx, "store: key must be 1..%d characters", STORE_KEY_MAX);
        return NULL;
    }
    return key;
}

static JSValue store_get(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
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
    buf = heap_caps_malloc(APP_STORAGE_NVS_MAX_BLOB, MALLOC_CAP_SPIRAM);
    if (buf == NULL) {
        JS_FreeCString(ctx, key);
        return JS_ThrowInternalError(ctx, "store.get: no memory");
    }
    len = APP_STORAGE_NVS_MAX_BLOB;
    err = app_storage_nvs_get_blob(STORE_NS, key, buf, &len);
    JS_FreeCString(ctx, key);
    if (err == ESP_OK) {
        out = JS_NewStringLen(ctx, buf, len);
    } else if (err == ESP_ERR_NVS_NOT_FOUND || err == ESP_ERR_NOT_FOUND) {
        out = JS_NULL;
    } else {
        ESP_LOGE(TAG, "get failed: %s", esp_err_to_name(err));
        out = JS_ThrowInternalError(ctx, "store.get failed (%s)", esp_err_to_name(err));
    }
    heap_caps_free(buf);
    return out;
}

static JSValue store_set(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *key;
    const char *val;
    size_t vlen;
    esp_err_t err;

    (void)this_val;
    if (argc < 2)
        return JS_ThrowTypeError(ctx, "store.set(key, value)");
    key = get_key(ctx, argv[0]);
    if (key == NULL)
        return JS_EXCEPTION;
    val = JS_ToCStringLen2(ctx, &vlen, argv[1], 0);
    if (val == NULL) {
        JS_FreeCString(ctx, key);
        return JS_EXCEPTION;
    }
    if (vlen > STORE_VAL_MAX) {
        JS_FreeCString(ctx, val);
        JS_FreeCString(ctx, key);
        return JS_ThrowTypeError(ctx, "store.set: value too long (max %d bytes)", STORE_VAL_MAX);
    }
    err = (vlen == 0) ? app_storage_nvs_erase_key(STORE_NS, key)
                      : app_storage_nvs_set_blob_async(STORE_NS, key, val, vlen);
    JS_FreeCString(ctx, val);
    JS_FreeCString(ctx, key);
    return JS_NewBool(ctx, err == ESP_OK);
}

static JSValue store_del(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *key;
    esp_err_t err;

    (void)this_val;
    if (argc < 1)
        return JS_ThrowTypeError(ctx, "store.del(key)");
    key = get_key(ctx, argv[0]);
    if (key == NULL)
        return JS_EXCEPTION;
    err = app_storage_nvs_erase_key(STORE_NS, key);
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
