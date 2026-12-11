idf_component_register(
    SRCS "bsp_codec.c"
    INCLUDE_DIRS "."
    # esp_codec_dev 用全名（组件管理器目录名）;driver 提供 I2S 新驱动
    REQUIRES bsp_common bsp_exio i2c_bsp driver espressif__esp_codec_dev)
