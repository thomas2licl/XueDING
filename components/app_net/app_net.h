#ifndef APP_NET_H
#define APP_NET_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_wifi_types_generic.h"   /* wifi_ap_record_t */

#ifdef __cplusplus
extern "C" {
#endif

/* app_net — WiFi STA 管理（U8 配网,2026-12-04 重写）+ SNTP 对时。
 *
 * 凭证:单组 SSID/密码存 NVS `ll/wifi_cred`（经 app_storage）,没凭证不连（硬编码热点已删）;
 *      设置 → 网络 面板经 app_net_set_cred 保存并立即连接,app_net_forget 清除。
 * 状态机（六态,含"未配置";变化时广播 LL_EV_NET_STATE,载荷 uint8_t = app_net_state_t）:
 *   UNCONFIGURED 未配置 | CONNECTING 连接中（驱动几秒内必出结果,不另设超时）
 *   | CONNECTED 已连接（拿到 IP 且 SNTP 对上时）| NO_INTERNET 无网络（拿到 IP 60s 没对上时,
 *   不重连,每 10 分钟 esp_sntp_restart 重探）
 *   | AP_NOT_FOUND 未连接（断开原因 201/200 找不到热点 → 退避重试 10s/1min/5min/10min 封顶）
 *   | AUTH_FAILED 密码错误（认证类原因连续 3 次 → 停,直到重设凭证或重启;紧随认证失败的 205 也算在内,
 *     驱动对错密码的报法是 15 → 205 交替,2026-12-04 真机）。
 *   边缘:关联后 30s 拿不到 IP（DHCP 卡住）按一次失败进退避。
 * 线程纪律:所有 WiFi 驱动 API 只在内部栈的 net 工作任务里调（LVGL/事件/PSRAM 栈任务只发
 *   命令）——扫描阻塞 3~5s 不能在 UI 任务（驱动配置 nvs_enable=false,凭证不进驱动的 nvs.net80211）。
 * SNTP 同步成功发 LL_EV_TIME_SYNCED（app_clock 写 RTC）;扫描完成发 LL_EV_WIFI_SCAN_DONE
 *   （载荷 uint16_t 数量）。 */

typedef enum {
    NET_UNCONFIGURED = 0,
    NET_CONNECTING,
    NET_CONNECTED,
    NET_NO_INTERNET,
    NET_AP_NOT_FOUND,
    NET_AUTH_FAILED,
} app_net_state_t;

#define NET_SSID_MAX   32
#define NET_PASS_MAX   64
#define NET_SCAN_MAX   20

typedef struct {
    app_net_state_t state;
    char ssid[NET_SSID_MAX + 1];   /* 已保存的凭证 SSID;未配置为空串 */
    int8_t rssi;                   /* 已关联信号 dBm;未知 0 */
    char ip[16];                   /* 点分十进制;无 IP 为空串 */
} app_net_info_t;

esp_err_t app_net_init(void);

/* 互联网可用（= NET_CONNECTED）;时钟卡 WiFi 图标口径 */
bool app_net_is_connected(void);

/* 状态快照（任意任务可调,小结构拷贝,自旋锁保护） */
void app_net_get_info(app_net_info_t *out);

const char *app_net_state_name(app_net_state_t st);

/* 保存凭证并立即连接（覆盖旧的;存储经 storage_task,连接在 net 工作任务） */
esp_err_t app_net_set_cred(const char *ssid, const char *password);

/* 清除凭证并断开 → UNCONFIGURED */
esp_err_t app_net_forget(void);

/* 异步扫描:正常 3~5s 后发 LL_EV_WIFI_SCAN_DONE（正在连接时驱动拒绝,net 任务内等 1s 重试,
 * 最长 ~13s）;结果按信号排序,下次扫描前可读 */
esp_err_t app_net_scan_start(void);
uint16_t app_net_scan_count(void);
bool app_net_scan_get(uint16_t idx, wifi_ap_record_t *out);

#ifdef __cplusplus
}
#endif

#endif /* APP_NET_H */
