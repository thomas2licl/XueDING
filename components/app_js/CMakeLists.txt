# app_js — JS 底座（验证期）
#
# 引擎 = QuickJS-NG（espressif/quickjs-ng）。2026-12-22 与 makgordon/esp-mquickjs 同批对比后定,
# 过程与数据见进度 §6.9 十九。
idf_component_register(
    SRCS "app_js_spike.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES bsp_common bsp_lcd esp_timer heap espressif__quickjs-ng)
