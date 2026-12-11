/* ui_panel_network — 网络面板 + 密码键盘页（U8 配网第二步,2026-12-04 用户定稿）
 *
 * 位置:设置页"网络"分类的右面板（470×149）。同一面板内两个视图切换:
 *   ① 主视图:当前热点名(24px)/状态行(16px 五态配色 + 一句说明)/IP·信号(4 格柱) + 底部 [扫描添加热点] [忘记网络]
 *   ② 扫描列表:[返回] "选择网络" [刷新];列表纵向滚动,每行 锁图标/热点名/4 格信号柱,已保存的热点名
 *      品牌蓝;点开放网络直接连,点加密网络进密码键盘页。最多列 12 个（已按信号排序）
 *   ③ 密码键盘页（二级页 push/pop,常驻单例,首次用到才建）:顶行 返回 | 热点名 | 密码框（明文,无光标）
 *      | 连接（右上角,离键盘远）;4 行键盘（字母页小写 + "Aa" 单次大写;"#?=" 符号页;⌫ 长按连删;空格/.）
 * 数据/逻辑全归 app_net（凭证/状态机/扫描都在 net 任务）;本面板 1s tick 读快照刷新,变了才重写控件。
 * 线程纪律:SCAN_DONE 事件回调跑在 sys_evt 任务（栈余量 ~660B,#36）,只置标志,列表重建在 tick（LVGL 任务）做。
 * 键盘页整屏打拖动归属标（ui_gesture_owner_mark）:屏幕上任何滑动都不触发"左边缘右滑=返回",
 *   返回只靠按钮——输密码时手指从左缘起滑会把页退掉、密码白输。
 * 内存:LVGL 内存 2026-12-04 起走 PSRAM（bsp_lcd/lv_mem_psram.c;原内置 64KB 池装不下列表+键盘,
 *   耗尽时 LV_ASSERT_NULL 的 while(1) 会挂死 LVGL 任务）;键盘 31 键用"可点击 label"而非
 *   button+label,一键一个对象;建完记一次池水位日志。开键盘前先释放扫描列表行。
 * 字体里没有锁字形（lv_symbol_def 也无 LOCK）,锁图标用 2 个小矩形拼（弓+体）。 */

#include <stdio.h>
#include <string.h>
#include <ctype.h>

#include "esp_log.h"
#include "lvgl.h"

#include "app_event.h"
#include "app_net.h"
#include "app_ui_nav.h"
#include "ui_panel_network.h"
#include "ui_style.h"

static const char *TAG = "ui_network";

/* ------------------------------------------------------------------ */
/* 共用工具（主页 WiFi 卡也用）                                          */
/* ------------------------------------------------------------------ */
void ui_net_status_get(app_net_state_t st, ui_net_status_t *out)
{
    if (out == NULL) return;
    switch (st) {
    case NET_CONNECTED:    *out = (ui_net_status_t){ "已连接",   "互联网可用",            UI_COL_GREEN  }; break;
    case NET_CONNECTING:   *out = (ui_net_status_t){ "连接中",   "正在连接热点",          UI_COL_SKY    }; break;
    case NET_NO_INTERNET:  *out = (ui_net_status_t){ "无网络",   "已连上热点,但上不了网", UI_COL_ORANGE }; break;
    case NET_AP_NOT_FOUND: *out = (ui_net_status_t){ "未连接",   "找不到热点,自动重试",    UI_COL_WEAK   }; break;
    case NET_AUTH_FAILED:  *out = (ui_net_status_t){ "密码错误", "请重新输入密码",        UI_COL_RED    }; break;
    default:               *out = (ui_net_status_t){ "未配置",   "扫描并选择热点",        UI_COL_WEAK   }; break;
    }
}

/* 单行文本像素宽（LVGL 9.5 没有 lv_txt_get_width,只有 lv_text_get_size;lv_api_map_v8 的
 * 同名宏指向不存在的函数,别用） */
static int32_t text_width(const char *s, const lv_font_t *font)
{
    lv_point_t sz = { 0, 0 };
    lv_text_get_size(&sz, s, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return sz.x;
}

void ui_net_ssid_fit(char *dst, size_t dst_len, const char *ssid,
                     const lv_font_t *font, int32_t max_px)
{
    if (dst == NULL || dst_len == 0) return;
    if (ssid == NULL) ssid = "";
    const size_t n = strlen(ssid);
    if (text_width(ssid, font) <= max_px || n == 0) {
        strlcpy(dst, ssid, dst_len);
        return;
    }
    /* 放不下:逐字（UTF-8 整字）累加宽度,给末尾"…"留位 */
    static const char k_ell[] = "…";
    const int32_t ell_w = text_width(k_ell, font);
    char tmp[NET_SSID_MAX + 1];
    size_t fit = 0;
    for (size_t i = 0; i < n && i + 4 <= sizeof(tmp); ) {
        size_t next = i + 1;
        while (next < n && ((uint8_t)ssid[next] & 0xC0) == 0x80) next++;   /* 跳过 UTF-8 续字节 */
        memcpy(tmp, ssid, next);
        tmp[next] = '\0';
        if (text_width(tmp, font) + ell_w > max_px) break;
        fit = next;
        i = next;
    }
    if (fit >= dst_len) fit = dst_len - 1;
    memcpy(dst, ssid, fit);
    dst[fit] = '\0';
    strlcat(dst, k_ell, dst_len);
}

#define SIG_BAR_W   5
#define SIG_BAR_GAP 2
static const int16_t k_sig_h[UI_SIG_BARS] = { 5, 9, 13, 17 };

void ui_net_sig_create(lv_obj_t *parent, lv_obj_t *bars[UI_SIG_BARS], int32_t x, int32_t bottom_y)
{
    for (int i = 0; i < UI_SIG_BARS; i++) {
        lv_obj_t *b = lv_obj_create(parent);
        lv_obj_set_size(b, SIG_BAR_W, k_sig_h[i]);
        lv_obj_set_pos(b, x + i * (SIG_BAR_W + SIG_BAR_GAP), bottom_y - k_sig_h[i]);
        lv_obj_set_style_bg_color(b, lv_color_hex(UI_COL_WEAK), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_50, 0);
        lv_obj_set_style_radius(b, 1, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        bars[i] = b;
    }
}

void ui_net_sig_set(lv_obj_t *bars[UI_SIG_BARS], int8_t rssi)
{
    int lit = 0;
    if (rssi != 0) {
        if (rssi >= -55)      lit = 4;
        else if (rssi >= -67) lit = 3;
        else if (rssi >= -80) lit = 2;
        else                  lit = 1;
    }
    for (int i = 0; i < UI_SIG_BARS; i++) {
        lv_obj_set_style_bg_color(bars[i], lv_color_hex(i < lit ? UI_COL_FG : UI_COL_WEAK), 0);
        lv_obj_set_style_bg_opa(bars[i], i < lit ? LV_OPA_COVER : LV_OPA_50, 0);
    }
}

void ui_net_sig_show(lv_obj_t *bars[UI_SIG_BARS], bool show)
{
    for (int i = 0; i < UI_SIG_BARS; i++) {
        (show ? lv_obj_clear_flag : lv_obj_add_flag)(bars[i], LV_OBJ_FLAG_HIDDEN);
    }
}

/* ------------------------------------------------------------------ */
/* 小工厂（样式与显示/闹钟面板一致）                                       */
/* ------------------------------------------------------------------ */
static lv_obj_t *cont_make(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_size(c, w, h);
    lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(c, 0, 0);
    lv_obj_set_style_shadow_width(c, 0, 0);
    lv_obj_set_style_pad_all(c, 0, 0);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

static lv_obj_t *label_make(lv_obj_t *parent, const lv_font_t *font, uint32_t color,
                            int32_t x, int32_t y, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    lv_obj_set_pos(l, x, y);
    return l;
}

static lv_obj_t *button_make(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                             uint32_t bg, uint32_t fg, const lv_font_t *font,
                             const char *text, lv_event_cb_t cb, void *user)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 6, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(fg), 0);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return b;
}

/* 锁图标（加密热点）:8×8 圆角空心弓 + 10×7 实心体,用弱化灰;不挡行点击 */
static void lock_icon_make(lv_obj_t *parent, int32_t x, int32_t y)
{
    lv_obj_t *sh = cont_make(parent, x + 2, y, 8, 8);
    lv_obj_set_style_radius(sh, 4, 0);
    lv_obj_set_style_border_width(sh, 1, 0);
    lv_obj_set_style_border_color(sh, lv_color_hex(UI_COL_WEAK), 0);
    lv_obj_t *body = cont_make(parent, x + 1, y + 6, 10, 8);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(body, lv_color_hex(UI_COL_WEAK), 0);
    lv_obj_set_style_radius(body, 1, 0);
}

/* ------------------------------------------------------------------ */
/* 密码键盘页（二级页）                                                  */
/* ------------------------------------------------------------------ */
#define KEY_H       27
#define KEY_GAP     4
#define KEY_W       58
#define KB_Y        44                                  /* 键盘顶:4 行 × 27 + 3 × 4 = 120 → 底 164 */
#define ROW_Y(r)    (KB_Y + (r) * (KEY_H + KEY_GAP))    /* 44/75/106/137 */
#define KB_TITLE_W  150                                 /* 热点名最长 32 字,超宽截成"…" */
#define FIELD_X     262
#define FIELD_W     238
#define FIELD_TAIL  20                                  /* 密码框只显示末尾 20 字符（16px ≈ 200px） */
#define CONN_X      508                                 /* 连接键在右上角（2026-12-04 用户定:放键盘右下太容易误触） */
#define CONN_W      124

enum { IDX_R1 = 0, IDX_R2 = 10, IDX_SHIFT = 19, IDX_R3 = 20, IDX_BS = 27,
       IDX_PAGE = 28, IDX_SPACE = 29, IDX_DOT = 30, KEY_CNT = 31 };

static lv_obj_t *s_kb = NULL;
static lv_obj_t *s_kb_title, *s_kb_field;
static lv_obj_t *s_key[KEY_CNT];
static char s_key_chr[27];                              /* 字母/数字键当前字符（下标 = 键下标,19 号 shift 位空着） */
static char s_kb_ssid[NET_SSID_MAX + 1];
static char s_kb_pass[NET_PASS_MAX + 1];
static bool s_kb_sym = false, s_kb_shift = false;
static uint8_t s_bs_rep = 0;                            /* ⌫ 长按连删计数（松手时据此跳过多删一个） */

static void kb_field_update(void)
{
    const size_t n = strlen(s_kb_pass);
    if (n == 0) {
        lv_label_set_text(s_kb_field, "请输入密码");
        lv_obj_set_style_text_color(s_kb_field, lv_color_hex(UI_COL_WEAK), 0);
        return;
    }
    const char *p = (n > FIELD_TAIL) ? s_kb_pass + (n - FIELD_TAIL) : s_kb_pass;
    /* 明文、无光标:曾经跟一个"_"当光标,用户会以为是密码的一部分（2026-12-04 用户定去掉） */
    lv_label_set_text(s_kb_field, p);
    lv_obj_set_style_text_color(s_kb_field, lv_color_hex(UI_COL_FG), 0);
}

static void key_char_set(int idx, char c)
{
    s_key_chr[idx - IDX_R1] = c;
    if (s_kb_shift && !s_kb_sym && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    char t[2] = { c, '\0' };
    lv_label_set_text(s_key[idx], t);
}

/* 两页键盘:字母页（小写,Aa 亮时大写）/符号页;shift 键符号页隐藏 */
static void keys_page_apply(void)
{
    static const char k_let1[] = "qwertyuiop", k_let2[] = "asdfghjkl", k_let3[] = "zxcvbnm";
    static const char k_sym1[] = "1234567890", k_sym2[] = "@#$_&-+()", k_sym3[] = "=%^~[]!";
    const char *r1 = s_kb_sym ? k_sym1 : k_let1;
    const char *r2 = s_kb_sym ? k_sym2 : k_let2;
    const char *r3 = s_kb_sym ? k_sym3 : k_let3;
    for (int i = 0; i < 10; i++) key_char_set(IDX_R1 + i, r1[i]);
    for (int i = 0; i < 9; i++)  key_char_set(IDX_R2 + i, r2[i]);
    for (int i = 0; i < 7; i++)  key_char_set(IDX_R3 + i, r3[i]);
    (s_kb_sym ? lv_obj_add_flag : lv_obj_clear_flag)(s_key[IDX_SHIFT], LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(s_key[IDX_SHIFT],
        lv_color_hex(s_kb_shift ? UI_COL_BRAND : UI_COL_PANEL), 0);
    lv_label_set_text(s_key[IDX_PAGE], s_kb_sym ? "ABC" : "#?=");
}

static void kb_connect_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    const esp_err_t err = app_net_set_cred(s_kb_ssid, s_kb_pass);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save cred failed: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "connect '%s' (pass %u chars)", s_kb_ssid, (unsigned)strlen(s_kb_pass));
    s_kb_pass[0] = '\0';
    app_ui_nav_pop();                 /* 设置页 on_show → 面板回主视图,tick 1s 内显示"连接中" */
}

static void key_cb(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    const int idx = (int)(intptr_t)lv_event_get_user_data(e);

    if (idx == IDX_BS) {
        /* ⌫:长按连删;LVGL 长按后松手仍发 CLICKED（lv_indev.c indev_proc_release）,
         * 用连删计数拦住,否则松手多删一个 */
        if (code == LV_EVENT_PRESSED) { s_bs_rep = 0; return; }
        if (code == LV_EVENT_LONG_PRESSED_REPEAT) {
            s_bs_rep++;
            const size_t n = strlen(s_kb_pass);
            if (n > 0) { s_kb_pass[n - 1] = '\0'; kb_field_update(); }
            return;
        }
        if (code != LV_EVENT_CLICKED) return;
        if (s_bs_rep > 0) { s_bs_rep = 0; return; }
        const size_t n = strlen(s_kb_pass);
        if (n > 0) { s_kb_pass[n - 1] = '\0'; kb_field_update(); }
        return;
    }
    if (code != LV_EVENT_CLICKED) return;

    if (idx == IDX_SHIFT) { s_kb_shift = !s_kb_shift; keys_page_apply(); return; }
    if (idx == IDX_PAGE)  { s_kb_sym = !s_kb_sym; s_kb_shift = false; keys_page_apply(); return; }

    char c;
    if (idx == IDX_SPACE) c = ' ';
    else if (idx == IDX_DOT) c = '.';
    else c = s_key_chr[idx - IDX_R1];
    if (s_kb_shift && !s_kb_sym) { c = (char)toupper((unsigned char)c); s_kb_shift = false; keys_page_apply(); }
    const size_t n = strlen(s_kb_pass);
    if (n >= NET_PASS_MAX) return;
    s_kb_pass[n] = c;
    s_kb_pass[n + 1] = '\0';
    kb_field_update();
}

static void kb_back_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    s_kb_pass[0] = '\0';
    app_ui_nav_pop();
}

/* 按键=可点击 label:深色块 + 居中字,按下变品牌蓝 */
static lv_obj_t *key_make(int32_t x, int32_t y, int32_t w, const char *txt, int idx)
{
    lv_obj_t *k = lv_label_create(s_kb);
    lv_obj_set_style_text_font(k, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(k, lv_color_hex(UI_COL_FG), 0);
    lv_obj_set_style_bg_color(k, lv_color_hex(UI_COL_PANEL), 0);
    lv_obj_set_style_bg_opa(k, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(k, lv_color_hex(UI_COL_BRAND), LV_STATE_PRESSED);
    lv_obj_set_style_radius(k, 4, 0);
    lv_obj_set_style_pad_all(k, 0, 0);
    lv_obj_set_style_pad_top(k, 4, 0);           /* 16px 字 ≈19 行高,(27-19)/2:文字垂直居中 */
    lv_obj_set_style_text_align(k, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(k, w, KEY_H);
    lv_obj_set_pos(k, x, y);
    lv_label_set_text(k, txt);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, key_cb, LV_EVENT_PRESSED, (void *)(intptr_t)idx);
    lv_obj_add_event_cb(k, key_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    lv_obj_add_event_cb(k, key_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)idx);
    return k;
}

static void kb_create(void)
{
    s_kb = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_kb, lv_color_hex(UI_COL_BG), 0);
    lv_obj_clear_flag(s_kb, LV_OBJ_FLAG_SCROLLABLE);
    ui_gesture_owner_mark(s_kb);              /* 整屏忽略滑动手势,返回只靠按钮（见头注释） */

    button_make(s_kb, 8, 6, 84, 30, UI_COL_PANEL, UI_COL_FG, UI_FONT_TEXT, "返回", kb_back_cb, NULL);
    s_kb_title = label_make(s_kb, UI_FONT_TITLE, UI_COL_FG, 100, 9, "");

    lv_obj_t *field = cont_make(s_kb, FIELD_X, 6, FIELD_W, 30);
    lv_obj_set_style_bg_opa(field, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(field, lv_color_hex(UI_COL_PANEL), 0);
    lv_obj_set_style_radius(field, 6, 0);
    s_kb_field = label_make(field, UI_FONT_TEXT, UI_COL_WEAK, 10, 5, "");
    /* 连接:右上角品牌蓝主按钮,离键盘区远,不会打字时误触 */
    button_make(s_kb, CONN_X, 6, CONN_W, 30, UI_COL_BRAND, UI_COL_FG, UI_FONT_TITLE, "连接", kb_connect_cb, NULL);

    /* 行起点:10 键行 x=12（616 宽居中）;9 键行 x=43（554 宽居中） */
    static const int16_t k_x10 = 12, k_x9 = 43;
    for (int i = 0; i < 10; i++) s_key[IDX_R1 + i] = key_make(k_x10 + i * (KEY_W + KEY_GAP), ROW_Y(0), KEY_W, "-", IDX_R1 + i);
    for (int i = 0; i < 9; i++)  s_key[IDX_R2 + i] = key_make(k_x9 + i * (KEY_W + KEY_GAP), ROW_Y(1), KEY_W, "-", IDX_R2 + i);
    s_key[IDX_SHIFT] = key_make(k_x9, ROW_Y(2), KEY_W, "Aa", IDX_SHIFT);
    for (int i = 0; i < 7; i++)  s_key[IDX_R3 + i] = key_make(k_x9 + (i + 1) * (KEY_W + KEY_GAP), ROW_Y(2), KEY_W, "-", IDX_R3 + i);
    s_key[IDX_BS] = key_make(k_x9 + 8 * (KEY_W + KEY_GAP), ROW_Y(2), KEY_W, LV_SYMBOL_BACKSPACE, IDX_BS);
    /* 第四行:#?= / 空格（加宽到 . 键）/ . ——右端原来是连接键,已挪到右上角 */
    s_key[IDX_PAGE]   = key_make(12, ROW_Y(3), 94, "#?=", IDX_PAGE);
    s_key[IDX_SPACE]  = key_make(110, ROW_Y(3), 458, "空格", IDX_SPACE);
    s_key[IDX_DOT]    = key_make(572, ROW_Y(3), KEY_W, ".", IDX_DOT);

    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    ESP_LOGI(TAG, "keyboard built: lvgl pool free %u/%u bytes, max block %u",
             (unsigned)mon.free_size, (unsigned)mon.total_size, (unsigned)mon.free_biggest_size);
}

static void scan_list_release(void);    /* 定义在面板段（变量在后）:开键盘前释放列表行,省 LVGL 池 */

static void kb_open(const char *ssid)
{
    /* 先释放扫描列表行再建键盘:两者叠加超出 LVGL 池（2026-12-04 真机:61KB 池,开机 31KB + 列表 12 行
     * + 键盘 31 键 → lv_malloc 返回 NULL → LV_ASSERT_NULL 的 while(1) 把 LVGL 任务挂死）。
     * 列表下次扫描会重建,丢掉无妨 */
    scan_list_release();
    if (s_kb == NULL) kb_create();
    strlcpy(s_kb_ssid, ssid, sizeof(s_kb_ssid));
    s_kb_pass[0] = '\0';
    s_kb_sym = false;
    s_kb_shift = false;
    keys_page_apply();
    kb_field_update();
    char ab[NET_SSID_MAX + 4];
    ui_net_ssid_fit(ab, sizeof(ab), ssid, UI_FONT_TITLE, KB_TITLE_W);
    lv_label_set_text(s_kb_title, ab);
    app_ui_nav_push(s_kb);
}

/* ------------------------------------------------------------------ */
/* 面板（470×149）                                                      */
/* ------------------------------------------------------------------ */
#define MAIN_SSID_Y    10
#define MAIN_STATE_Y   48
#define MAIN_DETAIL_X  104      /* 状态短名最宽"密码错误"64px + 40 */
#define MAIN_INFO_Y    74
#define BTN_Y          106
#define BTN_H          34
#define SCAN_HEAD_Y    4
#define SCAN_LIST_Y    34
#define ROW_H          26
#define ROW_GAP        3
#define SCAN_ROWS_MAX  12       /* 最多列 12 个（已按信号排序;LVGL 内存已迁 PSRAM,上限只为滚动好用+每行 1.5KB 的卫生） */
#define SCAN_TIMEOUT_MS 12000   /* 正常 3~5s;net 任务遇"正在连接"会等 1s 重试,最长 ~13s */

static lv_obj_t *s_root = NULL;
static lv_obj_t *s_view_main, *s_view_scan;
static lv_obj_t *s_ssid_lab, *s_state_lab, *s_detail_lab, *s_info_lab, *s_sig_lab, *s_btn_forget;
static lv_obj_t *s_sig_bar[UI_SIG_BARS];
static lv_obj_t *s_list, *s_hint;
static lv_timer_t *s_tick = NULL;
static volatile bool s_scan_evt = false;   /* SCAN_DONE 事件回调置位（sys_evt 上下文,不碰 LVGL） */
static bool s_scanning = false;
static uint32_t s_scan_ms = 0;
/* 去重缓存:变了才重写控件 */
static app_net_state_t s_cache_st = NET_UNCONFIGURED;
static char s_cache_ssid[NET_SSID_MAX + 1] = "";
static char s_cache_ip[16] = "";
static int8_t s_cache_rssi = 1;

static void main_update(void)
{
    app_net_info_t info;
    app_net_get_info(&info);
    const bool st_changed = (info.state != s_cache_st);

    if (strcmp(info.ssid, s_cache_ssid) != 0) {
        strlcpy(s_cache_ssid, info.ssid, sizeof(s_cache_ssid));
        if (info.ssid[0]) {
            char ab[NET_SSID_MAX + 4];
            ui_net_ssid_fit(ab, sizeof(ab), info.ssid, UI_FONT_TITLE, 440);
            lv_label_set_text(s_ssid_lab, ab);
        } else {
            lv_label_set_text(s_ssid_lab, "未配置网络");
        }
        (info.ssid[0] ? lv_obj_clear_flag : lv_obj_add_flag)(s_btn_forget, LV_OBJ_FLAG_HIDDEN);
    }

    if (st_changed) {
        s_cache_st = info.state;
        ui_net_status_t s;
        ui_net_status_get(info.state, &s);
        lv_label_set_text(s_state_lab, s.name);
        lv_obj_set_style_text_color(s_state_lab, lv_color_hex(s.color), 0);
        lv_label_set_text(s_detail_lab, s.detail);
    }

    if (st_changed || strcmp(info.ip, s_cache_ip) != 0 || info.rssi != s_cache_rssi) {
        strlcpy(s_cache_ip, info.ip, sizeof(s_cache_ip));
        s_cache_rssi = info.rssi;
        const bool assoc = (info.state == NET_CONNECTED || info.state == NET_NO_INTERNET);
        if (assoc && info.ip[0])
            lv_label_set_text_fmt(s_info_lab, "IP %s", info.ip);
        else if (assoc)
            lv_label_set_text(s_info_lab, "未拿到 IP");
        else
            lv_label_set_text(s_info_lab, "");
        (assoc ? lv_obj_clear_flag : lv_obj_add_flag)(s_sig_lab, LV_OBJ_FLAG_HIDDEN);
        ui_net_sig_show(s_sig_bar, assoc);
        if (assoc) ui_net_sig_set(s_sig_bar, info.rssi);
    }
}

static void view_main(void)
{
    lv_obj_add_flag(s_view_scan, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_view_main, LV_OBJ_FLAG_HIDDEN);
    main_update();
}

static void list_rebuild(void);

/* 扫描列表轮询:事件标志置位 → 重建列表;超时 → 提示重试 */
static void scan_poll(void)
{
    if (!s_scanning) return;
    if (s_scan_evt) {
        s_scan_evt = false;
        s_scanning = false;
        list_rebuild();
        return;
    }
    if (lv_tick_elaps(s_scan_ms) >= SCAN_TIMEOUT_MS) {
        s_scanning = false;
        lv_label_set_text(s_hint, "扫描失败,点刷新重试");
    }
}

static void tick_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    main_update();
    scan_poll();
}

static void scan_start(void)
{
    s_scanning = true;
    s_scan_ms = lv_tick_get();
    s_scan_evt = false;
    lv_obj_clean(s_list);
    lv_label_set_text(s_hint, "扫描中…");
    lv_obj_clear_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_view_main, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_view_scan, LV_OBJ_FLAG_HIDDEN);
    app_net_scan_start();
}

static void row_cb(lv_event_t *e)
{
    const uint16_t idx = (uint16_t)(intptr_t)lv_event_get_user_data(e);
    wifi_ap_record_t ap;
    if (!app_net_scan_get(idx, &ap)) return;
    ESP_LOGI(TAG, "pick '%s' auth=%d rssi=%d", (const char *)ap.ssid, (int)ap.authmode, (int)ap.rssi);
    if (ap.authmode == WIFI_AUTH_OPEN) {
        const esp_err_t err = app_net_set_cred((const char *)ap.ssid, "");
        if (err == ESP_OK) { ESP_LOGI(TAG, "open network, connect '%s'", (const char *)ap.ssid); view_main(); }
        else ESP_LOGE(TAG, "save cred failed: %s", esp_err_to_name(err));
    } else {
        kb_open((const char *)ap.ssid);
    }
}

static void list_rebuild(void)
{
    lv_obj_clean(s_list);
    const uint16_t n = app_net_scan_count();
    app_net_info_t cur;
    app_net_get_info(&cur);
    int shown = 0;
    for (uint16_t i = 0; i < n && shown < SCAN_ROWS_MAX; i++) {
        wifi_ap_record_t ap;
        if (!app_net_scan_get(i, &ap)) break;
        if (ap.ssid[0] == '\0') continue;

        lv_obj_t *row = lv_obj_create(s_list);
        lv_obj_set_size(row, lv_pct(100), ROW_H);
        lv_obj_set_style_bg_color(row, lv_color_hex(UI_COL_PANEL), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_shadow_width(row, 0, 0);
        lv_obj_set_style_radius(row, 4, 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(row, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        int32_t x = 10;
        if (ap.authmode != WIFI_AUTH_OPEN) { lock_icon_make(row, x, 5); x += 18; }
        char ab[NET_SSID_MAX + 4];
        ui_net_ssid_fit(ab, sizeof(ab), (const char *)ap.ssid, UI_FONT_TEXT, 404 - x - 8);
        const bool saved = (strcmp((const char *)ap.ssid, cur.ssid) == 0);
        label_make(row, UI_FONT_TEXT, saved ? UI_COL_BRAND : UI_COL_FG, x, 3, ab);
        lv_obj_t *bars[UI_SIG_BARS];
        ui_net_sig_create(row, bars, 412, 21);        /* 行宽 450,右留 12;柱高 5/9/13/17 垂直居中 */
        ui_net_sig_set(bars, ap.rssi);
        shown++;
    }
    if (shown < (int)n) ESP_LOGI(TAG, "scan list: %d of %d APs shown (cap %d)", shown, n, SCAN_ROWS_MAX);
    if (shown > 0) {
        lv_mem_monitor_t mon;
        lv_mem_monitor(&mon);
        ESP_LOGI(TAG, "scan list built (%d rows): lvgl pool free %u, max block %u",
                 shown, (unsigned)mon.free_size, (unsigned)mon.free_biggest_size);
    }
    if (shown == 0) {
        lv_label_set_text(s_hint, "没找到热点");
        lv_obj_clear_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
    }
}

static void scan_list_release(void)
{
    if (s_list == NULL) return;
    lv_obj_clean(s_list);
    s_scanning = false;
}

static void scan_btn_cb(lv_event_t *e)  { LV_UNUSED(e); scan_start(); }
static void refresh_btn_cb(lv_event_t *e) { LV_UNUSED(e); scan_start(); }
static void back_btn_cb(lv_event_t *e)  { LV_UNUSED(e); view_main(); }

static void forget_btn_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    ESP_LOGI(TAG, "forget network");
    app_net_forget();
    main_update();
}

static void on_scan_done(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    LV_UNUSED(arg); LV_UNUSED(base); LV_UNUSED(id); LV_UNUSED(data);
    s_scan_evt = true;                   /* 只置标志:重建列表在 LVGL 任务的 tick 里做 */
}

static void scan_view_create(lv_obj_t *parent)
{
    s_view_scan = cont_make(parent, 0, 0, lv_pct(100), lv_pct(100));
    button_make(s_view_scan, 10, SCAN_HEAD_Y, 60, 24, UI_COL_PANEL, UI_COL_FG, UI_FONT_TEXT, "返回", back_btn_cb, NULL);
    label_make(s_view_scan, UI_FONT_TEXT, UI_COL_FG, 80, SCAN_HEAD_Y + 5, "选择网络");
    s_hint = label_make(s_view_scan, UI_FONT_TEXT, UI_COL_WEAK, 180, SCAN_HEAD_Y + 5, "");
    button_make(s_view_scan, 400, SCAN_HEAD_Y, 60, 24, UI_COL_PANEL, UI_COL_FG, UI_FONT_TEXT, "刷新", refresh_btn_cb, NULL);

    /* 列表:纵向滚动（仅纵向,横向手势留给切一级页）,flex 列 */
    s_list = lv_obj_create(s_view_scan);
    lv_obj_set_pos(s_list, 10, SCAN_LIST_Y);
    lv_obj_set_size(s_list, 450, 149 - SCAN_LIST_Y);
    lv_obj_set_style_bg_opa(s_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_list, 0, 0);
    lv_obj_set_style_pad_all(s_list, 0, 0);
    lv_obj_set_style_pad_row(s_list, ROW_GAP, 0);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_add_flag(s_view_scan, LV_OBJ_FLAG_HIDDEN);
}

lv_obj_t *ui_network_panel_create(lv_obj_t *parent, const char *name)
{
    LV_UNUSED(name);
    s_root = cont_make(parent, 0, 0, lv_pct(100), lv_pct(100));

    /* 主视图 */
    s_view_main = cont_make(s_root, 0, 0, lv_pct(100), lv_pct(100));
    s_ssid_lab = label_make(s_view_main, UI_FONT_TITLE, UI_COL_FG, 10, MAIN_SSID_Y, "未配置网络");
    s_state_lab = label_make(s_view_main, UI_FONT_TEXT, UI_COL_WEAK, 10, MAIN_STATE_Y, "");
    s_detail_lab = label_make(s_view_main, UI_FONT_TEXT, UI_COL_DIM, MAIN_DETAIL_X, MAIN_STATE_Y, "");
    s_info_lab = label_make(s_view_main, UI_FONT_TEXT, UI_COL_WEAK, 10, MAIN_INFO_Y, "");
    s_sig_lab = label_make(s_view_main, UI_FONT_TEXT, UI_COL_WEAK, 200, MAIN_INFO_Y, "信号");
    ui_net_sig_create(s_view_main, s_sig_bar, 240, MAIN_INFO_Y + 16);
    button_make(s_view_main, 10, BTN_Y, 250, BTN_H, UI_COL_BRAND, UI_COL_FG, UI_FONT_TITLE, "扫描添加热点", scan_btn_cb, NULL);
    s_btn_forget = button_make(s_view_main, 300, BTN_Y, 160, BTN_H, UI_COL_PANEL, UI_COL_DIM, UI_FONT_TITLE, "忘记网络", forget_btn_cb, NULL);

    scan_view_create(s_root);

    s_cache_st = (app_net_state_t)0xFF;  /* 不可能值:首次 main_update 必写状态行 */
    s_cache_ssid[0] = '\x01';            /* 不可能的首字节:首次 main_update 必重写热点行 */
    main_update();

    s_tick = lv_timer_create(tick_cb, 1000, NULL);   /* 常驻:快照轮询,变了才重写 */
    app_event_subscribe(LL_EV_WIFI_SCAN_DONE, on_scan_done, NULL);
    return s_root;
}

void ui_network_panel_refresh(void)
{
    if (s_root == NULL) return;
    view_main();
}
