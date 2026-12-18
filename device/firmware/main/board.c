#include <string.h>
#include "board.h"

#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch_cst9217.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "board";

#define LCD_W 466
#define LCD_H 466
#define LCD_HOST SPI2_HOST
#define PIN_LCD_CS 12
#define PIN_LCD_PCLK 38
#define PIN_LCD_D0 4
#define PIN_LCD_D1 5
#define PIN_LCD_D2 6
#define PIN_LCD_D3 7
#define PIN_LCD_RST 1
#define PIN_TP_RST 2
#define PIN_TP_INT 11
#define PIN_I2C_SCL 14
#define PIN_I2C_SDA 15

/* Two partial buffers in internal DMA memory; LVGL draws one while the other is sent. */
#define BUF_LINES 48

static const co5300_lcd_init_cmd_t lcd_init_cmds[] = {
    {0xFE, (uint8_t[]){0x20}, 1, 0},
    {0x19, (uint8_t[]){0x10}, 1, 0},
    {0x1C, (uint8_t[]){0xA0}, 1, 0},
    {0xFE, (uint8_t[]){0x00}, 1, 0},
    {0xC4, (uint8_t[]){0x80}, 1, 0},
    {0x3A, (uint8_t[]){0x55}, 1, 0},   /* RGB565 */
    {0x35, (uint8_t[]){0x00}, 1, 0},
    {0x53, (uint8_t[]){0x20}, 1, 0},
    {0x51, (uint8_t[]){0xFF}, 1, 0},   /* brightness */
    {0x63, (uint8_t[]){0xFF}, 1, 0},
    {0x2A, (uint8_t[]){0x00, 0x06, 0x01, 0xD7}, 4, 0},
    {0x2B, (uint8_t[]){0x00, 0x00, 0x01, 0xD1}, 4, 600},
    {0x11, NULL, 0, 600},
    {0x29, NULL, 0, 0},
};

static esp_lcd_panel_io_handle_t io;
static esp_lcd_panel_handle_t panel;
static esp_lcd_touch_handle_t touch;
static lv_display_t *disp;
static i2c_master_bus_handle_t i2c_bus;
static i2c_master_dev_handle_t pmic;

/* ---------- display ---------- */

static bool trans_done(esp_lcd_panel_io_handle_t h, esp_lcd_panel_io_event_data_t *e, void *ctx) {
    lv_display_flush_ready(disp);
    return false;
}

#ifdef OH_FPS_TEST
static uint32_t fps_frames, fps_px;
int64_t fps_handler_us;
static int64_t fps_t0;
#endif


static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
#ifdef OH_FPS_TEST
    fps_px += lv_area_get_size(a);
    if (lv_display_flush_is_last(d)) fps_frames++;
#endif
    /* the panel wants big-endian RGB565 */
    lv_draw_sw_rgb565_swap(px, lv_area_get_size(a));
    esp_lcd_panel_draw_bitmap(panel, a->x1, a->y1, a->x2 + 1, a->y2 + 1, px);
}

/* the CO5300 takes windows that start on an even pixel and are an even number wide */
static void rounder(lv_event_t *e) {
    lv_area_t *a = lv_event_get_param(e);
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

/* ---------- touch ---------- */

static void touch_read(lv_indev_t *i, lv_indev_data_t *data) {
    esp_lcd_touch_point_data_t p;
    uint8_t n = 0;
    esp_lcd_touch_read_data(touch);
    if (esp_lcd_touch_get_data(touch, &p, &n, 1) == ESP_OK && n > 0) {
        data->point.x = p.x;
        data->point.y = p.y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

/* ---------- AXP2101 ---------- */

#define AXP_ADDR 0x34
#define AXP_STATUS1 0x00   /* bit 5 VBUS good, bit 3 battery present */
#define AXP_STATUS2 0x01   /* bits 6:5 01 = charging */
#define AXP_CHIP_ID 0x03   /* 0x4A */
#define AXP_GAUGE_EN 0x18  /* bit 3 fuel gauge */
#define AXP_BAT_PCT 0xA4

static bool pmic_read(uint8_t reg, uint8_t *v) {
    return pmic && i2c_master_transmit_receive(pmic, &reg, 1, v, 1, 50) == ESP_OK;
}

static void pmic_init(void) {
    i2c_device_config_t dc = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = AXP_ADDR, .scl_speed_hz = 400000};
    if (i2c_master_probe(i2c_bus, AXP_ADDR, 50) != ESP_OK ||
        i2c_master_bus_add_device(i2c_bus, &dc, &pmic) != ESP_OK) {
        ESP_LOGW(TAG, "no AXP2101: battery unknown");
        pmic = NULL;
        return;
    }
    uint8_t id = 0, g = 0;
    pmic_read(AXP_CHIP_ID, &id);
    if (pmic_read(AXP_GAUGE_EN, &g) && !(g & 0x08)) {
        uint8_t w[2] = {AXP_GAUGE_EN, (uint8_t)(g | 0x08)};
        i2c_master_transmit(pmic, w, 2, 50);
    }
    ESP_LOGI(TAG, "AXP2101 id 0x%02X", id);
}

board_battery_t board_battery(void) {
    static board_battery_t b = {.pct = -1};
    static int64_t last;
    int64_t now = esp_timer_get_time();
    if (last && now - last < 2000000) return b;
    last = now;
    uint8_t s1, s2, p;
    if (!pmic_read(AXP_STATUS1, &s1) || !pmic_read(AXP_STATUS2, &s2)) return b;
    b.vbus = s1 & 0x20;
    b.charging = ((s2 >> 5) & 3) == 1;
    b.pct = (s1 & 0x08) && pmic_read(AXP_BAT_PCT, &p) && p <= 100 ? p : -1;
    return b;
}

void board_power_off(void) {
    uint8_t v = 0;
    if (pmic && pmic_read(0x10, &v)) {
        uint8_t w[2] = {0x10, (uint8_t)(v | 0x01)};   /* COMMON_CONFIG bit 0: power off */
        i2c_master_transmit(pmic, w, 2, 50);
    }
    ESP_LOGE(TAG, "power off did not happen");
}

static bool touch_init(void) {
    i2c_master_bus_config_t bc = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .i2c_port = I2C_NUM_1,
        .flags.enable_internal_pullup = true,
    };
    if (i2c_new_master_bus(&bc, &i2c_bus) != ESP_OK) return false;
    char found[96] = "";
    for (int ad = 0x08; ad < 0x78; ad++)
        if (i2c_master_probe(i2c_bus, ad, 20) == ESP_OK) snprintf(found + strlen(found), sizeof found - strlen(found), " %02x", ad);
    ESP_LOGI(TAG, "I2C devices:%s", found);
    pmic_init();
    esp_lcd_panel_io_handle_t tio;
    esp_lcd_panel_io_i2c_config_t tc = ESP_LCD_TOUCH_IO_I2C_CST9217_CONFIG();
    tc.scl_speed_hz = 400000;
    if (esp_lcd_new_panel_io_i2c(i2c_bus, &tc, &tio) != ESP_OK) return false;
    esp_lcd_touch_config_t cfg = {
        .x_max = LCD_W,
        .y_max = LCD_H,
        .rst_gpio_num = PIN_TP_RST,
        .int_gpio_num = PIN_TP_INT,
        .levels = {.reset = 0, .interrupt = 0},
        .flags = {.mirror_x = 1, .mirror_y = 1},   /* as in Waveshare's BSP: the touch layer is turned 180° */
    };
    return esp_lcd_touch_new_i2c_cst9217(tio, &cfg, &touch) == ESP_OK;
}

bool board_init(void) {
    size_t buf_bytes = LCD_W * BUF_LINES * 2;
    const spi_bus_config_t bus = CO5300_PANEL_BUS_QSPI_CONFIG(PIN_LCD_PCLK, PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2,
                                                              PIN_LCD_D3, buf_bytes);
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t ioc = CO5300_PANEL_IO_QSPI_CONFIG(PIN_LCD_CS, trans_done, NULL);
    ioc.trans_queue_depth = 4;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &ioc, &io));
    co5300_vendor_config_t vc = {
        .init_cmds = lcd_init_cmds,
        .init_cmds_size = sizeof lcd_init_cmds / sizeof lcd_init_cmds[0],
        .flags.use_qspi_interface = 1,
    };
    const esp_lcd_panel_dev_config_t pc = {
        .reset_gpio_num = PIN_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = &vc,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_co5300(io, &pc, &panel));
    esp_lcd_panel_set_gap(panel, 0x06, 0);
    esp_lcd_panel_reset(panel);
    esp_lcd_panel_init(panel);
    esp_lcd_panel_disp_on_off(panel, true);

    disp = lv_display_create(LCD_W, LCD_H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    void *b1 = heap_caps_malloc(buf_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    void *b2 = heap_caps_malloc(buf_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!b1 || !b2) {
        ESP_LOGE(TAG, "no DMA memory for the display buffers");
        return false;
    }
    lv_display_set_buffers(disp, b1, b2, buf_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush);
    lv_display_add_event_cb(disp, rounder, LV_EVENT_INVALIDATE_AREA, NULL);

    if (touch_init()) {
        lv_indev_t *in = lv_indev_create();
        lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(in, touch_read);
        lv_indev_set_scroll_limit(in, 18);   /* a tap that wobbles stays a tap */
        lv_indev_set_display(in, disp);
    } else {
        ESP_LOGE(TAG, "touch controller not found");
    }
    ESP_LOGI(TAG, "display %dx%d ready", LCD_W, LCD_H);
    return true;
}

#ifdef OH_FPS_TEST
void board_fps_log(void) {
    int64_t now = esp_timer_get_time();
    if (now - fps_t0 < 1000000) return;
    if (fps_frames) ESP_LOGI(TAG, "fps %u, %u kpx/s (%.1f screens/s), LVGL busy %lld ms/s", (unsigned)fps_frames, (unsigned)(fps_px / 1000), fps_px / (466.0 * 466), fps_handler_us / 1000);
    fps_frames = fps_px = 0;
    fps_handler_us = 0;
    fps_t0 = now;
}
#endif

void board_brightness(int pct) {
    if (!io) return;
    pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    uint8_t v = (uint8_t)(pct * 255 / 100);
    esp_lcd_panel_io_tx_param(io, (0x02 << 24) | (0x51 << 8), &v, 1);
}

void board_panel_on(bool on) {
    if (panel) esp_lcd_panel_disp_on_off(panel, on);
}
