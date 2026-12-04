idf_component_register(
    SRCS "bsp_lcd.c" "lv_mem_psram.c"
    INCLUDE_DIRS "."
    REQUIRES bsp_common bsp_exio i2c_bsp lcd_bl_pwm_bsp lvgl espressif__esp_lcd_axs15231b esp_timer)

# 强制链接器拉入 lv_mem_psram.c.obj:本组件排在 lvgl 之前且 bsp_lcd.c 不直接引用其符号,
# 不加 -u 会导致 liblvgl__lvgl.a 解析 lv_mem_init/lv_malloc_core 时回不去扫 libbsp_lcd.a
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_mem_init")
