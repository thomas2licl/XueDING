# For more information about build system see
# https://docs.espressif.com/projects/esp-idf/en/latest/api-guides/build-system.html
# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.5)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(10_LVGL_V9_Test)

# LVGL 断言失败 → abort() 重启,而不是默认的 while(1) 卡死（2026-12-07 用户定;PROJECT_MEMORY #65:
# 内存池耗尽时 LVGL 任务原地自旋、任务看门狗只打印不复位）。LVGL 的 Kconfig 没给处理函数本体开口,
# 只在 lv_conf_internal.h 留了 #ifndef LV_ASSERT_HANDLER,故对全部编译单元强制包含下面这个头先定义它。
idf_build_set_property(COMPILE_OPTIONS "-include;${CMAKE_CURRENT_LIST_DIR}/components/bsp_common/ll_lvgl_assert.h" APPEND)
