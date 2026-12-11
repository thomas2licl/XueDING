#ifndef UI_PANEL_NETWORK_H
#define UI_PANEL_NETWORK_H

#include "lvgl.h"
#include "app_net.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 网络面板（设置页"网络"分类的右面板内容,U8 配网第二步）——当前热点/状态 + 扫描列表 +
 * 密码键盘二级页,数据/逻辑归 app_net。面板接口约定见 ui_page_settings.c 的 settings_cat_t。
 * 本头同时导出"六态文案/配色"和"热点名截断"两个小工具:主页 WiFi 卡与面板共用同一口径。 */

lv_obj_t *ui_network_panel_create(lv_obj_t *parent, const char *name);
void ui_network_panel_refresh(void);   /* 进面板/切回/二级页 pop 回来时:回主视图并同步 */

typedef struct {
    const char *name;      /* 短名（卡/面板状态行） */
    const char *detail;    /* 一句说明（面板用,可空串） */
    uint32_t color;        /* 文字色（ui_style 配色值） */
} ui_net_status_t;

/* 六态 → 文案/配色。时钟卡 WiFi 图标不走这里（仍是二值:NET_CONNECTED 才算有网） */
void ui_net_status_get(app_net_state_t st, ui_net_status_t *out);

/* 热点名按显示宽度截断:超过 max_px 的部分换成"…"（中英文混排按实际字形宽度,不按字数） */
void ui_net_ssid_fit(char *dst, size_t dst_len, const char *ssid,
                     const lv_font_t *font, int32_t max_px);

/* 4 格信号柱（低→高,未达格淡色填充不消失;2026-12-04 用户定:全界面去 dBm,统一 4 格柱）:
 *   宽 5×4 + 间距 2×3 = 26px,高 5/9/13/17,底边对齐 bottom_y;
 *   门槛:>= -55 → 4 格, >= -67 → 3 格, >= -80 → 2 格, < -80 → 1 格, 0(未知) → 0 格 */
#define UI_SIG_BARS 4
void ui_net_sig_create(lv_obj_t *parent, lv_obj_t *bars[UI_SIG_BARS], int32_t x, int32_t bottom_y);
void ui_net_sig_set(lv_obj_t *bars[UI_SIG_BARS], int8_t rssi);
void ui_net_sig_show(lv_obj_t *bars[UI_SIG_BARS], bool show);

#ifdef __cplusplus
}
#endif

#endif /* UI_PANEL_NETWORK_H */
