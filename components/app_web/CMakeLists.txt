# app_web — 板上网页服务"设备管理页"（2026-12-24 起;设计与任务分解见 设计/设备管理页设计.md）
#
# 用 IDF 自带的 esp_http_server（明文 HTTP,80 口）,开机即起、常开;页面是内嵌固件的单个 HTML。
# httpd 任务栈放 PSRAM（app_web.c 的 task_caps）→ 处理函数里不直接碰 flash / NVS / 文件系统 / LVGL,
# 读写一律经 app_storage,界面变化走事件或锁内入口。
# 前置:CONFIG_LWIP_MAX_SOCKETS ≥ 5（服务器自己占 3 个 fd + 会话 2 个;现为 16——2026-12-25 起脚本取网页名额 8 个也要从这里出）。
# app_web_api.c 读各组件的现成接口组状态、改设置;cJSON 是 IDF 自带的组件 json。
#   改完设置要刷设置页的面板:app_ui（ui_settings_external_change）+ bsp_lcd（LVGL 锁）。
# esp_http_client 只给 app_web.c 里的开发自测（WEB_SELFTEST,默认关）用。
idf_component_register(
    SRCS "app_web.c" "app_web_api.c" "app_web_page.c"
    EMBED_TXTFILES "web/index.html"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_http_server esp_http_client esp_app_format esp_timer json
                  app_net app_storage app_power app_alarm app_audio app_voice app_js app_event
                  app_ui bsp_lcd)
