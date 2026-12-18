/* Generated from design/tokens.json by design/generate.py. Do not edit. */
#pragma once
#include <stdint.h>

typedef struct {
    uint32_t bg, text, dim, faint, panel, panel_hi, primary, on_primary, danger, on_danger, ecg, symptom, rec, warn, ok;
    uint32_t zones[6];
    int ecg_width;
} oh_theme_t;

static const oh_theme_t OH_THEME_NORMAL = {
    .bg = 0x000000,
    .text = 0xF2F4F5,
    .dim = 0x8E9296,
    .faint = 0x34373A,
    .panel = 0x141516,
    .panel_hi = 0x26282A,
    .primary = 0xF2F4F5,
    .on_primary = 0x0B0E12,
    .danger = 0xD42F50,
    .on_danger = 0xFFFFFF,
    .ecg = 0xE8EDF7,
    .symptom = 0xF06AD0,
    .rec = 0xFF5470,
    .warn = 0xFBBF24,
    .ok = 0x34D399,
    .zones = {0x43566A, 0x3D68A8, 0x4F82CC, 0x6A9BE6, 0x83B3F9, 0xB5D2FF},
    .ecg_width = 2,
};

static const oh_theme_t OH_THEME_SUN = {
    .bg = 0x000000,
    .text = 0xFFFFFF,
    .dim = 0xC5CCD1,
    .faint = 0x4A545C,
    .panel = 0x1C2226,
    .panel_hi = 0x2A3238,
    .primary = 0xFFFFFF,
    .on_primary = 0x0B0E12,
    .danger = 0xD42F50,
    .on_danger = 0xFFFFFF,
    .ecg = 0xFFFFFF,
    .symptom = 0xFF8FE0,
    .rec = 0xFF5470,
    .warn = 0xFBBF24,
    .ok = 0x34D399,
    .zones = {0x6F8499, 0x5F8FD6, 0x6A9BE6, 0x83B3F9, 0x9FC5FF, 0xCFE2FF},
    .ecg_width = 3,
};

static const oh_theme_t OH_THEME_NIGHT = {
    .bg = 0x000000,
    .text = 0xFF4A3D,
    .dim = 0xD0453A,
    .faint = 0x3D0E0A,
    .panel = 0x1E0605,
    .panel_hi = 0x2E0A07,
    .primary = 0x9A2A20,
    .on_primary = 0xFFD2CC,
    .danger = 0x7A1E16,
    .on_danger = 0xFFB0A8,
    .ecg = 0xE53B2E,
    .symptom = 0xFF4A3D,
    .rec = 0xFF4A3D,
    .warn = 0xD9822B,
    .ok = 0xE53B2E,
    .zones = {0x5A1610, 0x6E1C14, 0x8A2419, 0xA82D1F, 0xC93626, 0xE8402E},
    .ecg_width = 2,
};

#define OH_FONT_CAPTION 20
#define OH_FONT_LABEL 24
#define OH_FONT_BODY 24
#define OH_FONT_TITLE 32
#define OH_FONT_VALUE 64
#define OH_FONT_HERO 132
#define OH_MS_PRESS 120
#define OH_MS_CHANGE 240
#define OH_MS_ENTER 420
#define OH_MS_HOLD 2000
#define OH_MS_DRAIN_MIN 300
#define OH_MS_DRAIN_MAX 800
#define OH_MS_UNDO 5000
#define OH_BATTERY_LOW 20
#define OH_BATTERY_CRITICAL 10
#define OH_BATTERY_EMPTY 3
#define OH_BATTERY_HYSTERESIS 3
#define OH_BATTERY_WAKE_MS 5000
#define OH_REST_STEP_PX 5
#define OH_REST_RANGE_X 40
#define OH_REST_RANGE_Y 24
#define OH_REST_STEP_MS 60000
#define OH_REST_CYCLE_MIN 60
#define OH_REST_DOT_ONLY_AFTER_H 12
#define OH_SCENE_HEART 0x83B3F9
#define OH_SCENE_HRV 0xB7A2F1
#define OH_SCENE_BREATH 0x6AC1CD
#define OH_SCENE_POSTURE_HI 0x9B5533
#define OH_SCENE_TEXT 0xE8EDF7
