#ifndef APP_STORAGE_H
#define APP_STORAGE_H

#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* NVS 只承载设置/闹钟等小键值数据；大文件走 LittleFS 分块接口。 */
#define APP_STORAGE_NVS_MAX_BLOB      4096
#define APP_STORAGE_NVS_TIMEOUT_MS    5000

/* LittleFS 大文件接口（2026-12-03 第二阶段,板载 storage 分区 3M）：
 * 单次读写载荷上限——更大的数据由调用方分块调用;
 * 读路径:先 file_size 再按需分块读,避免盲目分配。 */
#define APP_STORAGE_FILE_MAX_RW       (512 * 1024)
#define APP_STORAGE_FS_MOUNT          "/store"

/* 创建内部 RAM 栈的 storage_task，并等待它完成 NVS 与 LittleFS 初始化
 * （LittleFS 挂载失败不报错,仅 FS 接口返回 INVALID_STATE,NVS 照常可用）。 */
esp_err_t app_storage_init(void);

/* ---- LittleFS 大文件接口（路径必须以 "/store/" 开头）----
 * 语义与 NVS 接口同构:任务上下文调用、同步、5s 超时、数据经内部 RAM 中转
 * （调用方缓冲可在 PSRAM）。write 整文件覆盖;read 按容量读回,实际长度写回 *len;
 * delete 删除;size 查询（不存在返回 ESP_ERR_NOT_FOUND）。 */
esp_err_t app_storage_file_write(const char *path, const void *data, size_t len);
/* 分块写大文件（2026-12-24,设备管理页上传脚本用）:先 write_begin 建空文件（有同名文件就清空）,
 * 再一块块 append（每块 ≤ APP_STORAGE_FILE_CHUNK）。每块都同步等 storage_task 写完,
 * 内部 RAM 只占当前这一块——整块写的 file_write 要在内部 RAM 一次凑齐整份,几十 KB 撞上
 * 取网页在途会 ESP_ERR_NO_MEM（PROJECT_MEMORY #106）。中途失败由调用方删掉半个文件。 */
#define APP_STORAGE_FILE_CHUNK   4096
esp_err_t app_storage_file_write_begin(const char *path);
esp_err_t app_storage_file_write_append(const char *path, const void *data, size_t len);
esp_err_t app_storage_file_read(const char *path, void *out, size_t *len);
esp_err_t app_storage_file_delete(const char *path);
esp_err_t app_storage_file_size(const char *path, size_t *size);
/* 改名（2026-12-25,脚本键值存储搬文件用）:同目录内 <键>.tmp → <键>。LittleFS 的改名是原子的,
 * 所以"先写 .tmp 再改名"= 要么是旧的一份、要么是新的整份,掉电不会留半截。源文件没有返回 NOT_FOUND */
esp_err_t app_storage_file_rename(const char *from, const char *to);
/* 原子的整文件写（异步,2026-12-25）:数据入队前拷进内部 RAM,storage_task 里写 <path>.tmp、再改名成 path,
 * 两步在同一次执行里做完——排在它后面的读一定看到新值。返回 ESP_OK 只表示已入队,写失败只记日志
 * （和 nvs_set_blob_async 一个路数）。值上限 APP_STORAGE_FILE_CHUNK。调用方:脚本 store.set */
esp_err_t app_storage_file_write_async(const char *path, const void *data, size_t len);
/* 建目录（如 "/store/js"）:只建一层,父目录必须已存在;已是目录视为成功。
 * file_write 不会自动建父目录,写新目录下的文件前要先调它（2026-12-22）。 */
esp_err_t app_storage_dir_create(const char *path);
/* 文件系统余量（总字节 / 已用字节）。读的是缓存:挂载时取一次,每次写入 / 删除后由 storage_task 刷新——
 * 所以任意任务都能调,不碰 flash（2026-12-24,设备管理页的状态接口用）;没挂上返回 INVALID_STATE。 */
esp_err_t app_storage_fs_info(size_t *total, size_t *used);

/* 以下接口仅供任务上下文调用，禁止在 ISR 中使用。
 * 调用方不得自行调用 nvs_*：实际 Flash 操作统一由 storage_task 执行。
 * 同步接口超时返回时，后台请求可能已经完成，调用方不得假定写入未发生。 */
esp_err_t app_storage_nvs_get_blob(const char *ns, const char *key,
                                   void *out, size_t *len);
esp_err_t app_storage_nvs_set_blob(const char *ns, const char *key,
                                   const void *data, size_t len);

/* 异步写：数据在入队前复制，返回 ESP_OK 仅表示成功入队，不代表已落盘。
 * 实际写入结果由 storage_task 记录日志（失败不回报、不重试）。
 * 现役调用方：闹钟单次响完自删（slow_tick 上下文）、声音音量与显示配置、语音灵敏度（界面任务松手/点选时,不宜原地等写完）；自定义界面槽位开关 ll/custom（app_js,2026-12-25 起;脚本 store.set 同日起改走 LittleFS 文件接口,不再写 NVS）；板上网页服务写地点库 js/locs（httpd 任务,先入队再发 LL_EV_STORE_CHANGED,2026-12-24）。
 * 队列满时入队最多阻塞 APP_STORAGE_NVS_TIMEOUT_MS（与同步接口同一超时）。 */
esp_err_t app_storage_nvs_set_blob_async(const char *ns, const char *key,
                                         const void *data, size_t len);

esp_err_t app_storage_nvs_erase_key(const char *ns, const char *key);

#ifdef __cplusplus
}
#endif

#endif /* APP_STORAGE_H */
