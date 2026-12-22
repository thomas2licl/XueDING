# app_js — JS 脚本运行时底座
#
# 引擎 = QuickJS-NG（espressif/quickjs-ng,2026-12-22 三步验证后选定,进度 §6.9 十九）。
# scripts/main.js 编进固件作默认脚本;板上 /store/js/main.js 存在时优先跑它。
idf_component_register(
    SRCS "app_js.c" "app_js_ui.c" "app_js_net.c" "app_js_store.c"
    EMBED_TXTFILES "scripts/main.js"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES bsp_common bsp_lcd esp_timer heap app_event app_storage app_net
                  esp_http_client mbedtls nvs_flash espressif__quickjs-ng)
