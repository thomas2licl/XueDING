/* app_web_api — 接口实现（说明见 app_web_api.h）。JSON 用 IDF 自带的 cJSON。 */

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "app_alarm.h"
#include "app_audio.h"
#include "app_event.h"
#include "app_js.h"
#include "app_net.h"
#include "app_power.h"
#include "app_storage.h"
#include "app_voice.h"
#include "bsp_lcd.h"
#include "ui_page_settings.h"

#include "app_web_api.h"

static const char *TAG = "app_web";

/* 设置类接口的正文上限（显示 / 声音 / 闹钟都是几十到几百字节的小 JSON）;地点一条最多 72 字节地名,放宽到 768 */
#define WEB_BODY_SET_MAX   512
#define WEB_BODY_LOCS_MAX  768

/* 地点库:上限和网页上的一致。存在脚本的键值存储里（键 locs）,天气脚本读 */
#define WEB_LOC_MAX        5
#define WEB_LOC_SHOW_MAX   4
#define WEB_LOC_NAME_MAX   72      /* 字节（UTF-8,24 个汉字） */
#define WEB_LOC_KEY        "locs"

/* 管理密码:用户 2026-12-24 定的,就是字面的这一串。页面本身谁都能打开,取数据要带对密码。
 * 明文编在固件里、走不加密的 HTTP——局域网自用的口径（同 WiFi 凭证不加密）。输错不做限速。 */
#define WEB_AUTH_SCHEME   "Bearer "
#define WEB_PASSWORD      "xxxXue"

/* 脚本的键值存储（app_js 的 store.*）所在的 NVS 命名空间:地点库 locs 和天气缓存 wx 都在那里 */
#define WEB_STORE_NS      "js"

/* 应答一个 JSON 错误:status 是 HTTP 状态行（如 "401 Unauthorized"）,必须是字符串常量 */
static esp_err_t web_reply_error(httpd_req_t *req, const char *status, const char *msg)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, HTTPD_TYPE_JSON);
    char body[96];
    snprintf(body, sizeof(body), "{\"error\":\"%s\"}", msg);
    return httpd_resp_sendstr(req, body);
}

/* 应答 {"ok":true} */
static esp_err_t web_reply_ok(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, HTTPD_TYPE_JSON);
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

/* JSON 的嵌套深度上限:cJSON_Parse 是递归的（它自己的上限是 1000 层）,而 httpd 任务的栈只有 8KB,
 * 正文里一串 "[" 就能把栈打穿。这几处的正文最深也就三层,超过 WEB_JSON_DEPTH_MAX 的不解析。
 * 括号在字符串里面的不算（地名里带个引号或括号是常事） */
#define WEB_JSON_DEPTH_MAX  8

static bool web_json_depth_ok(const char *s)
{
    int depth = 0;
    bool in_str = false;

    for (; *s != '\0'; s++) {
        if (in_str) {
            if (*s == '\\' && s[1] != '\0') s++;   // 转义:连后面的字符一起跳过,免得把转义的引号当成结束
            else if (*s == '"') in_str = false;
            continue;
        }
        if (*s == '"') in_str = true;
        else if (*s == '{' || *s == '[') {
            if (++depth > WEB_JSON_DEPTH_MAX) return false;
        } else if (*s == '}' || *s == ']') {
            depth--;                                // 括号不配对的不管,交给 cJSON 报 bad json
        }
    }
    return true;
}

/* 收请求正文并解析成 JSON（对象或数组）。超过 max_len 回 413、不是 JSON 或嵌套太深回 400,这些情况返回 NULL
 * （已经应答过了,调用方直接返回即可）。没读完的正文 httpd 在请求结束后自己丢弃（httpd_req_delete） */
static cJSON *web_read_body_json(httpd_req_t *req, size_t max_len)
{
    if (req->content_len == 0) {
        web_reply_error(req, "400 Bad Request", "empty body");
        return NULL;
    }
    if (req->content_len > max_len) {
        web_reply_error(req, "413 Payload Too Large", "too large");
        return NULL;
    }
    char *buf = heap_caps_malloc(req->content_len + 1, MALLOC_CAP_SPIRAM);
    if (buf == NULL) {
        web_reply_error(req, "500 Internal Server Error", "no memory");
        return NULL;
    }

    size_t got = 0;
    while (got < req->content_len) {
        const int n = httpd_req_recv(req, buf + got, req->content_len - got);
        if (n <= 0) {                    /* 对端断了或超时:连接已不可用,应答失败也无所谓 */
            heap_caps_free(buf);
            web_reply_error(req, "400 Bad Request", "incomplete body");
            return NULL;
        }
        got += (size_t)n;
    }
    buf[req->content_len] = '\0';

    if (!web_json_depth_ok(buf)) {
        heap_caps_free(buf);
        web_reply_error(req, "400 Bad Request", "too deeply nested");
        return NULL;
    }
    cJSON *root = cJSON_Parse(buf);
    heap_caps_free(buf);
    /* 对象或数组都收（闹钟 / 地点是数组）,具体结构由各接口自己核 */
    if (root == NULL || !(cJSON_IsObject(root) || cJSON_IsArray(root))) {
        cJSON_Delete(root);
        web_reply_error(req, "400 Bad Request", "bad json");
        return NULL;
    }
    return root;
}

/* 取一个整数（true/false 也算,按 1/0）:字段必须有、是数字或布尔、在 [lo, hi] 内,否则返回 false */
static bool web_get_int(const cJSON *obj, const char *name, int lo, int hi, int *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, name);
    int n;
    if (cJSON_IsBool(v)) n = cJSON_IsTrue(v) ? 1 : 0;
    else if (cJSON_IsNumber(v)) n = v->valueint;
    else return false;
    if (n < lo || n > hi) return false;
    *out = n;
    return true;
}

/* 同上,小数（经纬度） */
static bool web_get_num(const cJSON *obj, const char *name, double lo, double hi, double *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, name);
    if (!cJSON_IsNumber(v)) return false;
    if (v->valuedouble < lo || v->valuedouble > hi) return false;
    *out = v->valuedouble;
    return true;
}

/* 改完设置:设置页正停在 cat 这一块就把面板的控件刷成新值（只刷对得上的那一块——停在"网络"里
 * 挑热点时,网页上改闹钟不该把扫描列表收回去）。要 LVGL 锁,最多等 200ms（LVGL 任务每帧只持锁几毫秒）;
 * 还拿不到就跳过,下次进面板会刷 */
static void web_refresh_settings(int cat)
{
    if (bsp_lcd_lock(200)) {
        ui_settings_external_change(cat);
        bsp_lcd_unlock();
    }
}

/* 传完 / 退回脚本后重启板子生效:先把应答发出去,过一秒再重启（一次性定时器的回调跑在 esp_timer 任务里,
 * 内部 RAM 栈）。这一秒也让 storage_task 手上排着的异步写落完 */
#define WEB_REBOOT_DELAY_US   1000000

static void web_reboot_cb(void *arg)
{
    (void)arg;
    esp_restart();
}

static void web_reboot_later(void)
{
    const esp_timer_create_args_t args = {
        .callback = web_reboot_cb,
        .name = "web_reboot",
    };
    esp_timer_handle_t timer = NULL;
    if (esp_timer_create(&args, &timer) != ESP_OK || esp_timer_start_once(timer, WEB_REBOOT_DELAY_US) != ESP_OK) {
        esp_restart();   /* 定时器都建不出来就直接重启,应答发没发出去顾不上了 */
    }
}

static bool web_authorized(httpd_req_t *req)
{
    char got[64];
    if (httpd_req_get_hdr_value_str(req, "Authorization", got, sizeof(got)) != ESP_OK)
        return false;

    const char expect[] = WEB_AUTH_SCHEME WEB_PASSWORD;
    const size_t n = sizeof(expect) - 1;
    if (strnlen(got, sizeof(got)) != n) return false;

    /* 定长比较:不因为哪一位不同而提前返回 */
    uint8_t diff = 0;
    for (size_t i = 0; i < n; i++) diff |= (uint8_t)got[i] ^ (uint8_t)expect[i];
    return diff == 0;
}

/* 读脚本存储里的一个键并解析成 JSON;没有或解析不了返回 NULL。
 * 同步读:经 storage_task,最多等 5 秒（平时几毫秒）;缓冲放 PSRAM */
static cJSON *web_read_json(const char *key)
{
    char *buf = heap_caps_malloc(APP_STORAGE_NVS_MAX_BLOB + 1, MALLOC_CAP_SPIRAM);
    if (buf == NULL) return NULL;

    size_t len = APP_STORAGE_NVS_MAX_BLOB;
    cJSON *out = NULL;
    if (app_storage_nvs_get_blob(WEB_STORE_NS, key, buf, &len) == ESP_OK &&
        len > 0 && len <= APP_STORAGE_NVS_MAX_BLOB) {
        buf[len] = '\0';
        if (web_json_depth_ok(buf)) out = cJSON_Parse(buf);   // 存储里的东西也过一道深度（脚本写的,不一定是自己拼的）
    }
    heap_caps_free(buf);
    return out;
}

/* 组全量状态（字段见 设计/设备管理页设计.md §4.3）。失败返回 NULL */
static cJSON *web_build_state(void)
{
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) return NULL;

    /* device:版本就是开机日志里的 App version（git 提交号） */
    const esp_app_desc_t *desc = esp_app_get_description();
    char built[48];
    snprintf(built, sizeof(built), "%s %s", desc->date, desc->time);
    cJSON *dev = cJSON_AddObjectToObject(root, "device");
    if (dev == NULL) goto fail;
    cJSON_AddStringToObject(dev, "version", desc->version);
    cJSON_AddStringToObject(dev, "built", built);
    cJSON_AddNumberToObject(dev, "up_s", (double)(esp_timer_get_time() / 1000000));

    /* net:rssi 每 30 秒才刷一次,不是实时值 */
    app_net_info_t info;
    app_net_get_info(&info);
    cJSON *net = cJSON_AddObjectToObject(root, "net");
    if (net == NULL) goto fail;
    cJSON_AddNumberToObject(net, "state", info.state);
    cJSON_AddStringToObject(net, "ssid", info.ssid);
    cJSON_AddNumberToObject(net, "rssi", info.rssi);
    cJSON_AddStringToObject(net, "ip", info.ip);

    /* mem:内部堆 / PSRAM / 文件系统余量（余量读的是 app_storage 的缓存,不碰 flash） */
    cJSON *mem = cJSON_AddObjectToObject(root, "mem");
    if (mem == NULL) goto fail;
    size_t fs_total = 0, fs_used = 0;
    const bool fs_ok = app_storage_fs_info(&fs_total, &fs_used) == ESP_OK;
    cJSON_AddNumberToObject(mem, "heap", esp_get_free_internal_heap_size());
    cJSON_AddNumberToObject(mem, "psram", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    cJSON_AddNumberToObject(mem, "store_total", fs_ok ? fs_total : 0);
    cJSON_AddNumberToObject(mem, "store_free", fs_ok ? fs_total - fs_used : 0);

    /* locs:地点库原样是 JSON（设备管理页写、天气脚本读）;没有就给空数组 */
    cJSON *locs = web_read_json("locs");
    if (locs == NULL || !cJSON_IsArray(locs)) {
        if (locs != NULL) cJSON_Delete(locs);
        locs = cJSON_CreateArray();
    }
    if (locs == NULL) goto fail;
    cJSON_AddItemToObject(root, "locs", locs);

    /* alarms:有效闹钟连同槽位号 */
    ll_alarm_t al[APP_ALARM_MAX];
    int ids[APP_ALARM_MAX];
    const int n = app_alarm_get_with_ids(al, ids, APP_ALARM_MAX);
    cJSON *alarms = cJSON_AddArrayToObject(root, "alarms");
    if (alarms == NULL) goto fail;
    for (int i = 0; i < n; i++) {
        cJSON *a = cJSON_CreateObject();
        if (a == NULL) goto fail;
        cJSON_AddNumberToObject(a, "id", ids[i]);
        cJSON_AddBoolToObject(a, "on", al[i].enabled);
        cJSON_AddNumberToObject(a, "h", al[i].hour);
        cJSON_AddNumberToObject(a, "m", al[i].minute);
        cJSON_AddNumberToObject(a, "rep", al[i].repeat_mode);
        cJSON_AddItemToArray(alarms, a);
    }

    /* disp:两档亮度 10~100、夜间开关、时段（整点） */
    const ll_display_cfg_t *dc = app_power_display_cfg();
    cJSON *disp = cJSON_AddObjectToObject(root, "disp");
    if (disp == NULL) goto fail;
    cJSON_AddNumberToObject(disp, "b_day", dc->normal_pct);
    cJSON_AddNumberToObject(disp, "b_night", dc->night_pct);
    cJSON_AddBoolToObject(disp, "n_on", dc->night_en);
    cJSON_AddNumberToObject(disp, "n_start", dc->night_start_h);
    cJSON_AddNumberToObject(disp, "n_end", dc->night_end_h);

    /* sound */
    cJSON *snd = cJSON_AddObjectToObject(root, "sound");
    if (snd == NULL) goto fail;
    cJSON_AddNumberToObject(snd, "sys", app_audio_get_vol(LL_AUDIO_SYS));
    cJSON_AddNumberToObject(snd, "al", app_audio_get_vol(LL_AUDIO_ALARM));
    cJSON_AddNumberToObject(snd, "voice", app_voice_get_sensitivity());

    /* script:当前脚本来自固件还是板上,多大 */
    const char *src = NULL;
    size_t slen = 0;
    app_js_script_info(&src, &slen);
    cJSON *scr = cJSON_AddObjectToObject(root, "script");
    if (scr == NULL) goto fail;
    cJSON_AddStringToObject(scr, "src", src != NULL ? src : "none");
    cJSON_AddNumberToObject(scr, "size", slen);

    /* wx:天气脚本最近一次存的缓存（js/wx）里的当前天气;没有缓存就是 null */
    cJSON *wx_all = web_read_json("wx");
    const cJSON *cur = (wx_all != NULL) ? cJSON_GetObjectItem(wx_all, "current") : NULL;
    if (cur != NULL) {
        const cJSON *t = cJSON_GetObjectItem(cur, "temperature_2m");
        const cJSON *code = cJSON_GetObjectItem(cur, "weather_code");
        const cJSON *tm = cJSON_GetObjectItem(cur, "time");
        cJSON *wx = cJSON_AddObjectToObject(root, "wx");
        if (wx == NULL) { cJSON_Delete(wx_all); goto fail; }
        if (cJSON_IsNumber(t)) cJSON_AddNumberToObject(wx, "t", t->valuedouble);
        if (cJSON_IsNumber(code)) cJSON_AddNumberToObject(wx, "code", code->valueint);
        if (cJSON_IsString(tm) && tm->valuestring != NULL)
            cJSON_AddStringToObject(wx, "time", tm->valuestring);
    } else {
        cJSON_AddNullToObject(root, "wx");
    }
    cJSON_Delete(wx_all);
    return root;

fail:
    cJSON_Delete(root);
    return NULL;
}

esp_err_t app_web_api_state(httpd_req_t *req)
{
    if (!web_authorized(req)) return web_reply_error(req, "401 Unauthorized", "unauthorized");

    cJSON *root = web_build_state();
    if (root == NULL) return web_reply_error(req, "500 Internal Server Error", "no memory");
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (json == NULL) return web_reply_error(req, "500 Internal Server Error", "no memory");

    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, HTTPD_TYPE_JSON);
    const esp_err_t err = httpd_resp_sendstr(req, json);
    cJSON_free(json);
    return err;
}

esp_err_t app_web_api_display(httpd_req_t *req)
{
    if (!web_authorized(req)) return web_reply_error(req, "401 Unauthorized", "unauthorized");

    cJSON *body = web_read_body_json(req, WEB_BODY_SET_MAX);
    if (body == NULL) return ESP_OK;

    int b_day, b_night, n_on, n_start, n_end;
    const bool ok = web_get_int(body, "b_day", 10, 100, &b_day) &&
                    web_get_int(body, "b_night", 10, 100, &b_night) &&
                    web_get_int(body, "n_on", 0, 1, &n_on) &&
                    web_get_int(body, "n_start", 0, 23, &n_start) &&
                    web_get_int(body, "n_end", 0, 23, &n_end);
    cJSON_Delete(body);
    if (!ok) return web_reply_error(req, "400 Bad Request", "bad request");

    /* 和板上设置面板调的是同一组接口（各自落盘经 app_storage,值没变不写）;只调值变了的 */
    const ll_display_cfg_t before = *app_power_display_cfg();
    if (before.normal_pct != (uint8_t)b_day)  app_power_set_brightness((uint8_t)b_day, false);
    if (before.night_pct != (uint8_t)b_night) app_power_set_brightness((uint8_t)b_night, true);
    if (before.night_en != (n_on != 0))       app_power_set_night_enabled(n_on != 0);
    if (before.night_start_h != (uint8_t)n_start || before.night_end_h != (uint8_t)n_end)
        app_power_set_night_window((uint8_t)n_start, (uint8_t)n_end);

    /* 背光马上变:set_brightness 要等 2 秒预览超时才应用,所以当前模式那一档的值变了就立即预览它;
     * 不是当前那一档的不动（免得屏幕闪一下别的档）。夜间开关拨动引起的进 / 退夜间由 app_power
     * 自己立即应用。小夜灯亮着不碰背光（灯是另一路极限亮度） */
    const ll_display_cfg_t *after = app_power_display_cfg();
    const bool night = app_power_is_night();
    const bool cur_changed = night ? (before.night_pct != after->night_pct)
                                   : (before.normal_pct != after->normal_pct);
    if (cur_changed && !app_power_is_nightlight()) {
        app_power_preview_brightness(night ? after->night_pct : after->normal_pct);
    }

    ESP_LOGI(TAG, "display <- day %u night %u, night %s %02u:00-%02u:00",
             after->normal_pct, after->night_pct, after->night_en ? "on" : "off",
             after->night_start_h, after->night_end_h);
    web_refresh_settings(UI_SETTINGS_CAT_DISPLAY);
    return web_reply_ok(req);
}

esp_err_t app_web_api_sound(httpd_req_t *req)
{
    if (!web_authorized(req)) return web_reply_error(req, "401 Unauthorized", "unauthorized");

    cJSON *body = web_read_body_json(req, WEB_BODY_SET_MAX);
    if (body == NULL) return ESP_OK;

    int sys, al, voice;
    const bool ok = web_get_int(body, "sys", 0, APP_AUDIO_VOL_MAX, &sys) &&
                    web_get_int(body, "al", 0, APP_AUDIO_VOL_MAX, &al) &&
                    web_get_int(body, "voice", 0, (int)LL_VOICE_SENS_HIGH, &voice);
    cJSON_Delete(body);
    if (!ok) return web_reply_error(req, "400 Bad Request", "bad request");

    /* app_audio_set_vol 每调一次就写一次 flash（"同值不写"在调用方）:和当前值不同才调。
     * 不试听（设备管理页上没有"拖动中"这回事） */
    if (app_audio_get_vol(LL_AUDIO_SYS) != (uint8_t)sys)   app_audio_set_vol(LL_AUDIO_SYS, (uint8_t)sys);
    if (app_audio_get_vol(LL_AUDIO_ALARM) != (uint8_t)al) app_audio_set_vol(LL_AUDIO_ALARM, (uint8_t)al);
    app_voice_set_sensitivity((ll_voice_sens_t)voice);     /* 自己同值不写 */

    ESP_LOGI(TAG, "sound <- sys %d alarm %d voice %d", sys, al, voice);
    web_refresh_settings(UI_SETTINGS_CAT_SOUND);
    return web_reply_ok(req);
}

esp_err_t app_web_api_alarms(httpd_req_t *req)
{
    if (!web_authorized(req)) return web_reply_error(req, "401 Unauthorized", "unauthorized");

    cJSON *body = web_read_body_json(req, WEB_BODY_SET_MAX);
    if (body == NULL) return ESP_OK;
    if (!cJSON_IsArray(body)) {
        cJSON_Delete(body);
        return web_reply_error(req, "400 Bad Request", "bad request");
    }

    /* 整份覆盖:数组 ≤8 条 {on, h, m, rep};有一条不合法整份都不收 */
    const int n = cJSON_GetArraySize(body);
    ll_alarm_t list[APP_ALARM_MAX];
    bool ok = (n <= APP_ALARM_MAX);
    for (int i = 0; ok && i < n; i++) {
        const cJSON *it = cJSON_GetArrayItem(body, i);
        int on, h, m, rep;
        ok = cJSON_IsObject(it) &&
             web_get_int(it, "on", 0, 1, &on) && web_get_int(it, "h", 0, 23, &h) &&
             web_get_int(it, "m", 0, 59, &m) && web_get_int(it, "rep", 0, (int)LL_ALARM_MON_SAT, &rep);
        if (ok) {
            list[i] = (ll_alarm_t){ .enabled = (on != 0), .hour = (uint8_t)h,
                                     .minute = (uint8_t)m, .repeat_mode = (uint8_t)rep };
        }
    }
    cJSON_Delete(body);
    if (!ok) return web_reply_error(req, "400 Bad Request", "bad request");

    /* 一次落盘、一次 LL_EV_ALARM_CHANGED:主页时钟卡的"下一条闹钟"和设置里的闹钟列表自己跟着刷 */
    if (app_alarm_replace_all(list, n) < 0) {
        return web_reply_error(req, "500 Internal Server Error", "replace failed");
    }
    ESP_LOGI(TAG, "alarms <- %d", n);
    web_refresh_settings(UI_SETTINGS_CAT_ALARM);
    return web_reply_ok(req);
}

esp_err_t app_web_api_locs(httpd_req_t *req)
{
    if (!web_authorized(req)) return web_reply_error(req, "401 Unauthorized", "unauthorized");

    cJSON *body = web_read_body_json(req, WEB_BODY_LOCS_MAX);
    if (body == NULL) return ESP_OK;
    if (!cJSON_IsArray(body)) {
        cJSON_Delete(body);
        return web_reply_error(req, "400 Bad Request", "bad request");
    }

    /* 整份覆盖:数组 ≤5 条 {n, la, lo, s},开着显示的 ≤4 条;有一条不合法整份都不收。
     * 按规定的字段重新拼一份（不带多余字段）,坐标留两位小数——拼进天气网址的长度有上限 */
    const int n = cJSON_GetArraySize(body);
    int shown = 0;
    cJSON *norm = cJSON_CreateArray();
    bool ok = (norm != NULL) && (n <= WEB_LOC_MAX);
    for (int i = 0; ok && i < n; i++) {
        const cJSON *it = cJSON_GetArrayItem(body, i);
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(it, "n");
        double la = 0, lo = 0;
        int s = 0;
        ok = cJSON_IsString(name) && name->valuestring != NULL && name->valuestring[0] != '\0' &&
             strlen(name->valuestring) <= WEB_LOC_NAME_MAX &&
             web_get_num(it, "la", -90.0, 90.0, &la) && web_get_num(it, "lo", -180.0, 180.0, &lo) &&
             web_get_int(it, "s", 0, 1, &s);
        if (!ok) break;
        shown += s;
        cJSON *e = cJSON_CreateObject();
        ok = (e != NULL);
        if (ok) {
            cJSON_AddStringToObject(e, "n", name->valuestring);
            cJSON_AddNumberToObject(e, "la", round(la * 100.0) / 100.0);
            cJSON_AddNumberToObject(e, "lo", round(lo * 100.0) / 100.0);
            cJSON_AddNumberToObject(e, "s", s);
            cJSON_AddItemToArray(norm, e);
        }
    }
    ok = ok && (shown <= WEB_LOC_SHOW_MAX);
    cJSON_Delete(body);
    if (!ok) {
        cJSON_Delete(norm);
        return web_reply_error(req, "400 Bad Request", "bad request");
    }

    char *json = cJSON_PrintUnformatted(norm);
    cJSON_Delete(norm);
    if (json == NULL) return web_reply_error(req, "500 Internal Server Error", "no memory");

    /* 写进脚本的键值存储:和脚本自己的 store.set 同一个命名空间、同一种格式（不带结尾 0 的字符串）。
     * 先把写入排给 storage_task,再发事件:队列先进先出,脚本收到事件去读的时候这次写已经落地 */
    const esp_err_t err = app_storage_nvs_set_blob_async(WEB_STORE_NS, WEB_LOC_KEY, json, strlen(json));
    cJSON_free(json);
    if (err != ESP_OK) return web_reply_error(req, "500 Internal Server Error", "store failed");
    /* 载荷是键名的 C 字符串,长度要带上结尾的 0——订阅方按字符串读（漏了 0 会读进后面的垃圾字节） */
    app_event_post(LL_EV_STORE_CHANGED, WEB_LOC_KEY, strlen(WEB_LOC_KEY) + 1, 0);

    ESP_LOGI(TAG, "locs <- %d (%d shown)", n, shown);
    return web_reply_ok(req);
}

esp_err_t app_web_api_script(httpd_req_t *req)
{
    if (!web_authorized(req)) return web_reply_error(req, "401 Unauthorized", "unauthorized");
    if (req->content_len == 0) return web_reply_error(req, "400 Bad Request", "empty script");
    if (req->content_len > APP_JS_SCRIPT_MAX_BYTES) {
        /* 超过加载那头的上限:传上去也不会用。没读完的正文 httpd 在请求结束后自己丢弃 */
        return web_reply_error(req, "413 Payload Too Large", "too large");
    }

    /* 目录要在（板子第一次上传时还没有）;已有同名文件清空重写 */
    esp_err_t err = app_storage_dir_create(APP_JS_SCRIPT_DIR);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return web_reply_error(req, "500 Internal Server Error", "no script dir");
    }
    err = app_storage_file_write_begin(APP_JS_SCRIPT_PATH);
    if (err != ESP_OK) return web_reply_error(req, "500 Internal Server Error", "file create failed");

    /* 一边收一边分块写:每块 ≤4KB。内部 RAM 峰值约 8KB——这边的接收缓冲,加上存储请求里拷的那一份 */
    char *chunk = heap_caps_malloc(APP_STORAGE_FILE_CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (chunk == NULL) {
        app_storage_file_delete(APP_JS_SCRIPT_PATH);
        return web_reply_error(req, "500 Internal Server Error", "no memory");
    }

    size_t left = req->content_len;
    int timeouts = 0;
    while (left > 0 && err == ESP_OK) {
        const size_t want = (left < APP_STORAGE_FILE_CHUNK) ? left : APP_STORAGE_FILE_CHUNK;
        const int n = httpd_req_recv(req, chunk, want);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 3) continue;   /* 发送方慢:再等等 */
        if (n <= 0) {
            err = ESP_FAIL;
            break;
        }
        timeouts = 0;
        err = app_storage_file_write_append(APP_JS_SCRIPT_PATH, chunk, (size_t)n);
        left -= (size_t)n;
    }
    heap_caps_free(chunk);

    if (err != ESP_OK) {
        /* 半个文件不能留（下次开机会跑半截脚本）:删掉,板上就没有脚本、回到固件内嵌的 */
        app_storage_file_delete(APP_JS_SCRIPT_PATH);
        ESP_LOGE(TAG, "script upload failed: %s", esp_err_to_name(err));
        return web_reply_error(req, "500 Internal Server Error", "write failed");
    }

    ESP_LOGI(TAG, "script uploaded: %u B, rebooting", (unsigned)req->content_len);
    const esp_err_t rerr = web_reply_ok(req);
    web_reboot_later();
    return rerr;
}

esp_err_t app_web_api_script_reset(httpd_req_t *req)
{
    if (!web_authorized(req)) return web_reply_error(req, "401 Unauthorized", "unauthorized");

    const esp_err_t err = app_storage_file_delete(APP_JS_SCRIPT_PATH);
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        return web_reply_error(req, "500 Internal Server Error", "delete failed");
    }

    ESP_LOGI(TAG, "script reset to embedded, rebooting");
    const esp_err_t rerr = web_reply_ok(req);
    web_reboot_later();
    return rerr;
}
