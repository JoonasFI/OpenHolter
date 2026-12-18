# LVGL 9.5 from third_party/, configured by lv_conf.h next to this file (not by Kconfig),
# so the firmware and the simulator build the same library.
set(LVGL_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../third_party/lvgl)
file(GLOB_RECURSE LVGL_SRCS ${LVGL_ROOT}/src/*.c)
idf_component_register(SRCS ${LVGL_SRCS}
                       INCLUDE_DIRS . ${LVGL_ROOT} ${LVGL_ROOT}/src
                       PRIV_REQUIRES esp_timer)
target_compile_definitions(${COMPONENT_LIB} PUBLIC LV_CONF_INCLUDE_SIMPLE LV_KCONFIG_IGNORE)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-variable -Wno-unused-function -Wno-format -Wno-maybe-uninitialized)
