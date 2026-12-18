/* Waveshare ESP32-S3-Touch-AMOLED-1.75C: CO5300 466×466 AMOLED on QSPI and a
 * CST9217 touch controller on I2C, wired to LVGL. Pins and the panel init sequence
 * follow Waveshare's BSP (waveshare/esp32_s3_touch_amoled_1_75c 3.0.1). */
#pragma once
#include <stdbool.h>

#include "lvgl.h"

/* Panel, touch and the LVGL display / input device. lv_init() first. */
bool board_init(void);
void board_brightness(int pct);   /* 0..100, the panel's own brightness register */
void board_panel_on(bool on);

/* Board battery from the AXP2101 PMIC (I2C 0x34, same bus as the touch).
 * pct -1 when there is no battery or no PMIC. Cached; reads the chip at most every 2 s. */
typedef struct {
    int pct;
    bool charging, vbus;
} board_battery_t;
board_battery_t board_battery(void);
void board_power_off(void);   /* AXP2101 cuts all rails */
