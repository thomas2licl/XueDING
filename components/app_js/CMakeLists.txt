# app_js — JS 脚本运行时底座
#
# 引擎 = QuickJS-NG（espressif/quickjs-ng,2026-12-22 三步验证后选定,进度 §6.9 十九）。
# scripts/weather.js 编进固件作天气页脚本（2026-12-25 由 main.js 改名）;天气 4 个实例只跑它,板上的文件压不住
# （自定义槽位跑板上的 /store/js/custom<X>.js,不在固件里）。
# 依赖 app_ui:脚本的根容器挂在天气页的内容区（app_ui_js_host）,字库和调色板也取自 app_ui（2026-12-23）。
idf_component_register(
    SRCS "app_js.c" "app_js_ui.c" "app_js_net.c" "app_js_store.c"
    EMBED_TXTFILES "scripts/weather.js"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES bsp_common bsp_lcd esp_timer heap app_event app_storage app_net app_ui
                  esp_http_client lwip mbedtls nvs_flash espressif__quickjs-ng)
