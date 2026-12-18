/* OpenHolter band firmware, first step: the display, touch and the whole UI on the
 * board. The strap comes over BLE (ble_h10.c), or the synthetic H10 with "demo", so the
 * heart rate and ECG on the screen are made up; recordings go to /data/sessions. */
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>

#include "app.h"
#include "board.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "nvs_flash.h"
#include "platform.h"
#include "settings.h"
#include "ble_h10.h"
#include "recorder.h"
#include "usb_link.h"
#include "esp_task_wdt.h"
void plat_clock_tick(void);
#include "ui.h"

static const char *TAG = "main";

void plat_clock_init(void);
bool plat_storage_mount(void);

static uint32_t tick_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

extern volatile const char *g_main_stage;
extern volatile uint32_t g_main_loops;

static void strap_step(void) {
    double t = plat_mono_ns() / 1e9;
    g_main_stage = "ble";
    ble_h10_poll();
    g_main_stage = "usb";
    usb_link_poll();
    g_main_stage = "clock";
    plat_clock_tick();
    g_main_stage = "app_tick";
    static double last_tick;
    if (t - last_tick >= 1.0) {
        last_tick = t;
        app_tick();
    }
}

void app_main(void) {
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    setenv("TZ", "EET-2EEST,M3.5.0/3,M10.5.0/4", 1);   /* Finland */
    tzset();
    plat_clock_init();
    if (plat_storage_mount()) mkdir(plat_sessions_root(), 0755);
    else ESP_LOGE(TAG, "storage did not mount; recording will fail");

    lv_init();
    lv_tick_set_cb(tick_ms);
    if (!board_init()) {
        ESP_LOGE(TAG, "display init failed");
        return;
    }

    app_init();
    settings_load();
#ifdef OH_FPS_FLAT
    g_settings.scene = SCENE_FLAT;
#endif
    g_main_stage = "resume";
    if (app_resume()) ESP_LOGI(TAG, "recording %s resumed", recorder_session_id());
    g_main_stage = "ble init";
    ble_h10_init();   /* the paired strap */
    g_main_stage = "ui init";

    ui_init();
    ESP_LOGI(TAG, "UI running, free internal %u, PSRAM %u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

#ifdef OH_FPS_TEST
    void board_fps_log(void);
    void ui_debug_lock_press(void);
    int64_t test_t0 = esp_timer_get_time();
    int step = 0;
#endif
    /* the main loop must come round: if it does not for 15 s the board restarts (and a
     * recording goes on as the same session) */
    esp_task_wdt_config_t wc = {.timeout_ms = 15000, .idle_core_mask = 0, .trigger_panic = true};
    if (esp_task_wdt_reconfigure(&wc) != ESP_OK) esp_task_wdt_init(&wc);
    esp_task_wdt_add(NULL);
    for (;;) {
        esp_task_wdt_reset();
        g_main_loops++;
        g_main_stage = "strap";
#ifdef OH_FPS_TEST
        board_fps_log();
        int64_t dt = esp_timer_get_time() - test_t0;
#ifdef OH_FPS_NOLOCK
        step = 9;
#endif
        if (step == 0 && dt > 6000000) { ESP_LOGI(TAG, "test: lock"); ui_lock_set(true); step = 1; }
        if (step == 1 && dt > 9000000) { ESP_LOGI(TAG, "test: hold"); ui_debug_lock_press(); step = 2; }
#endif
        strap_step();
        g_main_stage = "lvgl";
#ifdef OH_FPS_TEST
        int64_t h0 = esp_timer_get_time();
        uint32_t wait = lv_timer_handler();
        extern int64_t fps_handler_us;
        fps_handler_us += esp_timer_get_time() - h0;
#else
        uint32_t wait = lv_timer_handler();
#endif
        if (wait < 2) wait = 2;
        if (wait > 10) wait = 10;
        vTaskDelay(pdMS_TO_TICKS(wait));
    }
}
