/* LVGL configuration for the firmware. Same as sim/lv_conf.h except
 * for the SDL driver. Keep the two in step. */
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_DEPTH 16
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB
#define LV_DEF_REFR_PERIOD 16
#define LV_USE_OS LV_OS_NONE   /* one task runs LVGL, the core and the strap */
#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

#define LV_FONT_MONTSERRAT_12 1
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_16 1
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_24 1
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_MONTSERRAT_32 1
#define LV_FONT_MONTSERRAT_48 1
#define LV_FONT_DEFAULT &lv_font_montserrat_14

#define LV_USE_ARCLABEL 1
#define LV_USE_CHART 1
#define LV_USE_TILEVIEW 1
#define LV_USE_SWITCH 1

/* Montserrat Medium from a TTF in flash, so Finnish ä ö å render (ui/fonts) */
#define LV_USE_TINY_TTF 1
#define LV_TINY_TTF_CACHE_GLYPH_CNT 256


#define LV_BUILD_EXAMPLES 0
#define LV_BUILD_DEMOS 0

#endif
