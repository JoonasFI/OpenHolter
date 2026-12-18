/* What the core and UI need from the platform. Implemented by sim/main.c +
 * sim/platform_sim.c in the simulator and by the ESP-IDF firmware later. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

uint64_t plat_wall_ns(void);   /* Unix time in ns (0 if the clock is not set yet) */
uint64_t plat_mono_ns(void);   /* monotonic ns since boot */
/* Where the wall clock came from, for the settings page: "järjestelmä", "USB 3.12." ... */
const char *plat_clock_source(void);

/* Root directory for sessions, e.g. "./sessions" or "/data/sessions". */
const char *plat_sessions_root(void);
uint64_t plat_storage_total_bytes(void);
uint64_t plat_storage_free_bytes(void);

/* Display: CO5300 brightness 0..100 and panel on/off (off = black, no refresh). */
void plat_set_brightness(int pct);
void plat_display_power(bool on);

/* Board battery from the AXP2101; -1 if unknown. */
int plat_device_battery_pct(void);
bool plat_device_charging(void);
bool plat_usb_connected(void);   /* a computer has the USB data link up (not just a charger) */
bool plat_usb_power(void);       /* USB power present, computer or charger */
bool plat_storage_available(void);
/* The board has no RTC: the time is valid only once set (from the computer over USB, or
 * by hand). Until then plat_wall_ns() runs from a guess (last known time, or build time). */
bool plat_clock_valid(void);
void plat_clock_set(int64_t unix_s);   /* by hand: "Aseta aika" */   /* false while the computer has the disk */
/* Switch the board off (AXP2101); the simulator just quits. */
void plat_power_off(void);

/* Persistent settings blob (NVS on the device, a file in the simulator). */
bool plat_settings_load(void *buf, size_t len);
bool plat_settings_save(const void *buf, size_t len);

/* BLE scanning for strap pairing. Results are Polar H10s heard recently. */
typedef struct {
    char name[40];      /* "Polar H10 A1B2C3D4" */
    char address[24];
    int rssi;           /* dBm */
} plat_ble_dev_t;
void plat_ble_scan(bool on);
int plat_ble_scan_results(plat_ble_dev_t *out, int max);
/* Connect to this strap from now on (and drop any other). "" = none, "demo" = the
 * synthetic strap (core/synth_h10.c). */
void plat_ble_select(const char *address);
