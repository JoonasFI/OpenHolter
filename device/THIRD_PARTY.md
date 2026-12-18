# Third-party parts of the recorder

The recorder's own code is AGPL-3.0-or-later, like the rest of OpenHolter. It uses these parts under their own licences.

| Part | Version | Licence | Where it comes from |
|---|---|---|---|
| [LVGL](https://github.com/lvgl/lvgl) | 9.5.0 | MIT | fetched with `tools/get_lvgl.sh` |
| Montserrat Medium | – | SIL Open Font License 1.1 | in this folder: `ui/fonts/`, licence in `ui/fonts/OFL.txt` |
| [esp_tinyusb](https://components.espressif.com/components/espressif/esp_tinyusb) | 1.7.6, changed | Apache-2.0 | in this folder: `firmware/components/esp_tinyusb/`, changes in `OPENHOLTER.md` |
| [TinyUSB](https://components.espressif.com/components/espressif/tinyusb) | 0.21 | MIT | fetched by the ESP-IDF build |
| [esp_lcd_co5300](https://components.espressif.com/components/espressif/esp_lcd_co5300) | 2.2.0 | Apache-2.0 | fetched by the ESP-IDF build |
| [esp_lcd_touch](https://components.espressif.com/components/espressif/esp_lcd_touch) | 1.2.1 | Apache-2.0 | fetched by the ESP-IDF build |
| [esp_lcd_touch_cst9217](https://components.espressif.com/components/waveshare/esp_lcd_touch_cst9217) (Waveshare) | 2.0.0 | Apache-2.0 | fetched by the ESP-IDF build |
| [cmake_utilities](https://components.espressif.com/components/espressif/cmake_utilities) | 0.5.3 | Apache-2.0 | fetched by the ESP-IDF build |
| [zlib](https://components.espressif.com/components/espressif/zlib) | 1.4.0 | zlib | fetched by the ESP-IDF build |
| [ESP-IDF](https://github.com/espressif/esp-idf) | 5.5 | Apache-2.0, with parts under other licences | installed separately |
| [SDL 2](https://www.libsdl.org/) | 2 | zlib | simulator only, installed separately |

The display and power-up settings in `firmware/main/board.c` follow Waveshare's board support package for this board.
