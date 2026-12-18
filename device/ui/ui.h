/* LVGL user interface for the 466×466 round AMOLED. Pure LVGL: the same code
 * runs in the desktop simulator and on the ESP32-S3. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

void ui_init(void);
void ui_show_tile(int index);   /* 0 live, 1 recordings, 2 settings */
void ui_toast(const char *text);
/* Tap on the screen or wrist raise (QMI8658 on the board): screen on, stays locked. */
void ui_wake(void);
bool ui_locked(void);
void ui_lock_set(bool locked);

/* ---- simulator hooks ---- */
/* ECG sweep steadiness since the last reset (benchmark) */
void ui_debug_ecg_steps(uint32_t *frames, uint32_t *moved, uint32_t *max_step, uint32_t *samples, bool reset);
/* Open a view for a screenshot: "stop", "symptom", "summary", "warnings", "session",
 * "pairing", "usb", "picker", "lock". Returns false if unknown or not possible now. */
bool ui_debug_open(const char *what);
/* Open the newest finished recording's sheet and, if confirm, delete it. */
bool ui_debug_delete_newest(bool confirm);
