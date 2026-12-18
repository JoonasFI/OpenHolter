set(ROOT ${CMAKE_CURRENT_LIST_DIR}/../..)
file(GLOB CORE_SRCS ${ROOT}/core/*.c)
file(GLOB UI_SRCS ${ROOT}/ui/*.c ${ROOT}/ui/fonts/*.c)
idf_component_register(SRCS main.c board.c platform_esp.c ble_h10.c usb_link.c ${CORE_SRCS} ${UI_SRCS}
                       INCLUDE_DIRS . ${ROOT}/core ${ROOT}/ui
                       REQUIRES lvgl
                       PRIV_REQUIRES bt esp_lcd esp_timer fatfs nvs_flash vfs esp_driver_spi esp_driver_i2c
                                     esp_driver_gpio esp_driver_usb_serial_jtag esp_tinyusb esp_partition wear_levelling)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-parameter -Wno-format-truncation)
