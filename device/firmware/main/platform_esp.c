#include <stdlib.h>
/* platform.h on the ESP32-S3. The strap is in ble_h10.c, USB (disk, serial) in usb_link.c. */
#include <stdio.h>
#include <string.h>
#include <sys/time.h>

#include "board.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "nvs.h"
#include "platform.h"
#include "usb_link.h"

#define DATA_ROOT "/data"

static bool clock_from_build = true;

uint64_t plat_wall_ns(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    if (tv.tv_sec < 1735689600) return 0;   /* before 2025: not set */
    return (uint64_t)tv.tv_sec * 1000000000ULL + (uint64_t)tv.tv_usec * 1000ULL;
}
uint64_t plat_mono_ns(void) { return (uint64_t)esp_timer_get_time() * 1000ULL; }
const char *plat_clock_source(void) { return clock_from_build ? "käännösaika" : "USB"; }

void plat_clock_set_from_usb(double t) {
    struct timeval tv = {.tv_sec = (time_t)t, .tv_usec = (suseconds_t)((t - (double)(time_t)t) * 1e6)};
    settimeofday(&tv, NULL);
    clock_from_build = false;
}
bool plat_clock_is_build(void) { return clock_from_build; }
bool plat_clock_valid(void) { return !clock_from_build; }
void plat_clock_set(int64_t unix_s) { plat_clock_set_from_usb((double)unix_s); }

const char *plat_sessions_root(void) { return DATA_ROOT "/sessions"; }
/* While the computer has the disk /data is not mounted here and the call fails: keep the
 * last good figures (nothing writes meanwhile, as far as the device is concerned). */
static uint64_t st_total, st_free;
static void storage_info(void) {
    uint64_t total = 0, free_b = 0;
    if (esp_vfs_fat_info(DATA_ROOT, &total, &free_b) == ESP_OK && total) {
        st_total = total;
        st_free = free_b;
    }
}
uint64_t plat_storage_total_bytes(void) {
    storage_info();
    return st_total;
}
uint64_t plat_storage_free_bytes(void) {
    storage_info();
    return st_total ? st_free : UINT64_MAX;   /* never read: unknown, not full */
}

void plat_set_brightness(int pct) { board_brightness(pct); }
void plat_display_power(bool on) { board_panel_on(on); }

int plat_device_battery_pct(void) { return board_battery().pct; }
bool plat_device_charging(void) { return board_battery().charging; }
/* the USB Serial/JTAG link sees the host's frames: a computer, not a charger */
bool plat_usb_connected(void) { return usb_link_host(); }
bool plat_usb_power(void) { return board_battery().vbus || (board_battery().pct < 0 && usb_link_host()); }
bool plat_storage_available(void) { return !usb_link_disk_with_computer(); }

bool plat_settings_load(void *buf, size_t len) {
    nvs_handle_t h;
    if (nvs_open("oh", NVS_READONLY, &h) != ESP_OK) return false;
    size_t n = 0;
    bool ok = nvs_get_blob(h, "settings", NULL, &n) == ESP_OK && n == len &&
              nvs_get_blob(h, "settings", buf, &n) == ESP_OK;
    nvs_close(h);
    return ok;
}
bool plat_settings_save(const void *buf, size_t len) {
    nvs_handle_t h;
    if (nvs_open("oh", NVS_READWRITE, &h) != ESP_OK) return false;
    bool ok = nvs_set_blob(h, "settings", buf, len) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

/* BLE comes later; until then the demo strap is the only one */

/* Until the clock can be set over USB, start it from the build time. */
/* The last known time, saved every few minutes while the clock is valid: after a power
 * cut the clock starts from it (still a guess: plat_clock_valid() stays false until the
 * time is set), which beats the build time and makes "Aseta aika" a small correction. */
#define CLOCK_SAVE_S 300
static int64_t nvs_last_time(void) {
    nvs_handle_t h;
    int64_t v = 0;
    if (nvs_open("oh", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_i64(h, "last_time", &v);
        nvs_close(h);
    }
    return v;
}

static int64_t clock_saved;
void plat_clock_tick(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    if (clock_from_build || tv.tv_sec - clock_saved < CLOCK_SAVE_S) return;
    nvs_handle_t h;
    if (nvs_open("oh", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i64(h, "last_time", tv.tv_sec);
        nvs_commit(h);
        nvs_close(h);
    }
    clock_saved = tv.tv_sec;
}

void plat_power_off(void) {
    clock_saved = 0;
    plat_clock_tick();   /* the next boot starts from this time, not one up to 5 min older */
    board_power_off();
}

void plat_clock_init(void) {
    if (plat_wall_ns()) {   /* a reset: the S3's timer kept counting */
        clock_from_build = nvs_last_time() == 0;   /* valid only if it was ever set */
        return;
    }
    struct tm tm = {0};
    char mon[4];
    static const char *M = "JanFebMarAprMayJunJulAugSepOctNovDec";
    sscanf(__DATE__, "%3s %d %d", mon, &tm.tm_mday, &tm.tm_year);
    sscanf(__TIME__, "%d:%d:%d", &tm.tm_hour, &tm.tm_min, &tm.tm_sec);
    tm.tm_mon = (int)((strstr(M, mon) - M) / 3);
    tm.tm_year -= 1900;
    tm.tm_isdst = -1;
    time_t t = mktime(&tm);
    int64_t last = nvs_last_time();
    if (last > t) t = (time_t)last;   /* the later guess */
    struct timeval tv = {.tv_sec = t};
    settimeofday(&tv, NULL);
    clock_from_build = true;
}

bool plat_storage_mount(void) { return usb_link_init(); }   /* the disk is shared with the computer: usb_link.c */
