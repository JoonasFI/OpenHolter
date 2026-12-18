/* Internal UI API shared by the ui_*.c modules. Pure LVGL 9.5.
 *
 * Layout rules (466×466 round AMOLED, 1 px ≈ 0.095 mm):
 *  - one thing at a time: a view has one main item; the rest shows only when it matters
 *  - colours from design/tokens.json (oh_tokens.h): white ECG and "go", magenta symptom,
 *    red only for recording, stopping and deleting, green only for a good signal
 *  - black background, no large bright areas, no permanent bright outlines
 *  - text >= 20 px, touch targets >= 64 px tall
 *  - lower-case units, Finnish texts, times with a dot (21.52)
 *  - animations local and small; full redraws only on page change / theme change
 *  - everything must fit inside the circle (content radius ~205 px from centre)
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "app.h"
#include "lvgl.h"
#include "settings.h"
#include "ui.h"

#define SCR 466

/* ---------- theme (ui_theme.c) ---------- */

typedef enum { THEME_NORMAL = 0, THEME_SUN, THEME_NIGHT } theme_kind_t;

typedef struct {
    theme_kind_t kind;
    lv_color_t bg, text, dim, faint, panel, panel_hi;
    lv_color_t ecg, heart, rec, rec_dark, warn, ok, symptom;
    lv_color_t accent, on_accent, danger, on_danger;   /* filled buttons and their text */
    int ecg_width;      /* trace width, px */
} theme_t;

extern theme_t T;

/* Fonts: built-in Montserrat Medium (ASCII + LV_SYMBOL_*) with the same face from a TTF
 * (TinyTTF) as fallback for ä ö å · – …; N* digits come from the TTF only. */
extern const lv_font_t *F20, *F24, *F32;         /* text, never smaller than 20 px */
extern const lv_font_t *N64, *N104, *N132;       /* big numbers */

void ui_theme_init(void);               /* creates fonts once */
void ui_theme_apply(theme_kind_t k);    /* fills T */
uint32_t ui_zone_color(int zone);       /* 0..5, hex; uses the theme for zone 0 */

/* ---------- helpers (ui_theme.c) ---------- */

lv_obj_t *ui_label(lv_obj_t *parent, const lv_font_t *f, lv_color_t c, const char *txt);
void ui_set_text(lv_obj_t *label, const char *txt);   /* only invalidates on change */
void ui_set_textf(lv_obj_t *label, const char *fmt, ...);
lv_obj_t *ui_box(lv_obj_t *parent);                   /* plain transparent container, no style */
/* Filled pill button (no outline), label centred. Returns the button; label is child 0. */
lv_obj_t *ui_button(lv_obj_t *parent, const char *text, int w, int h, lv_color_t bg, lv_color_t fg);
void ui_fmt_duration(char *buf, size_t n, uint32_t secs);   /* "6 t 42 min", "12 min", "45 s" */
void ui_fmt_clock(char *buf, size_t n, uint64_t wall_ns);   /* "21.52" */

void ui_fmt_day(char *buf, size_t n, time_t t);             /* "Tänään 21.52", "Eilen 7.05", "ke 9.12. 21.52" */

/* Hold-to-confirm: a round button with a progress ring around it. The ring fills in
 * hold_ms while pressed; letting go early resets it. done_cb is called once filled
 * (with user). Returns the outer container (ring); the button is its child. */
lv_obj_t *ui_hold_ring(lv_obj_t *parent, int size, const char *symbol, lv_color_t color,
                       lv_color_t bg, uint32_t hold_ms, void (*done_cb)(void *user), void *user);
void ui_hold_ring_reset(lv_obj_t *ring);

/* Lists (Tallenteet, Asetukset): a title that scrolls with the rows, centred 56 px from
 * the top, and the first row 92 px from the top. */
#define OH_FW_VERSION "0.2"
/* USB mass storage. Until it exists the transfer hint and the "Kytketty tietokoneeseen"
 * view stay away: a computer is then just a charger. */
#ifndef OH_HAS_MSC
#define OH_HAS_MSC 1
#endif
#define LIST_TITLE_TOP 42      /* title box 28 px high: centre at 56 */
#define LIST_TITLE_H 28
#define LIST_FIRST_ROW 92
#define LIST_GROUP_GAP 20
lv_obj_t *ui_list_title(lv_obj_t *scroller, const char *text);
/* Thin arc on the right edge that shows where the list is; only while scrolling. */
void ui_scroll_arc(lv_obj_t *scroller);
/* Battery icon: 2 px outline, a fill as wide as the charge (at least 2 px), a bolt instead
 * of the fill while USB is in. Coloured like the text next to it. */
lv_obj_t *ui_battery_icon(lv_obj_t *parent, lv_color_t c);
void ui_battery_icon_set(lv_obj_t *icon, int pct, bool usb);
void ui_battery_icon_color(lv_obj_t *icon, lv_color_t c);
/* Call cb with the hold's progress (0..1000) whenever it changes. */
void ui_hold_ring_follow(lv_obj_t *ring, void (*cb)(int32_t v, void *user), void *user);

/* ---------- toasts and sheets (ui_sheets.c) ---------- */

void ui_toast(const char *text);         /* small, centred, for minor things only */

/* Sheets: full-screen views on lv_layer_top() above the tiles. Only one is open. */
void ui_sheets_build(void);              /* create (hidden); called on every (re)build */
bool ui_sheet_open(void);                /* any sheet visible */
void ui_sheet_close(void);

void ui_sheet_stop(void);                /* "Lopeta tallennus?" Kyllä → stop → summary */
void ui_sheet_symptom(int ordinal);      /* time of the mark, undo for 5 s, auto-close */
void ui_sheet_summary(const rec_summary_t *s);   /* "Tallenne valmis" / "Muisti täynnä" */
void ui_sheet_warnings(const char *lines);       /* before a manual start: "Aloita" / "Peru" */
void ui_sheet_delete_confirm(void);   /* "Oletko varma?" for the open session sheet */
void ui_sheet_session(const char *id);   /* details of a recording: delete, or stop if live */
void ui_sheet_picker(const char *title, int *value, int min, int max, int step,
                     const char *unit, void (*on_change)(void));   /* − / + stepper */
void ui_wake_for(uint32_t ms);           /* wake without a touch; off again after ms */
void ui_sheet_battery_empty(bool had_recording, bool saved);
void ui_sheet_battery_note(void);         /* at boot, once, if the last recording ran out of battery */   /* 5 s, then plat_power_off() */
void ui_sheet_power_off(void);           /* "Sammuta laite?" Kyllä → recording closed, board off */
void ui_debug_device_end(void);          /* simulator: scroll the settings to the end */
void ui_debug_power_off(void);           /* simulator: press Kyllä */
void ui_sheet_usb(bool connected);
void ui_sheet_time(void);                /* "Aseta aika": hour / minute rollers, date line, OK */
void ui_debug_time(bool date, bool ok);  /* simulator: day / month rollers, or press OK */       /* USB state: what to copy where, blocked while recording */

/* ---------- lock and screen (ui_lock.c) ---------- */

void ui_lock_build(void);                /* overlay on lv_layer_top(); called on every (re)build */
bool ui_locked(void);
void ui_lock_set(bool locked);
/* Called on every touch / wake; restarts the lock and screen-off timers. */
void ui_activity(void);
/* Once per 500 ms: locks after g_settings.lock_after_s, turns the screen off after
 * screen_timeout_s (night mode: 10 s). */
void ui_lock_tick(void);
void ui_wake(void);                      /* tap / wrist raise: screen on, stays locked */
bool ui_screen_on(void);
void ui_lock_show_hint(void);           /* "Pidä avataksesi" for 3 s (as after a tap) */

/* ---------- pages (ui_list.c, ui_device.c) ---------- */

void ui_list_build(lv_obj_t *tile);
void ui_list_hide(const char *id);         /* hide a row at once (deleted; the refresh follows) */
void ui_list_refresh(bool force);        /* keeps scroll position; rebuilds only if the set changed */
void ui_device_build(lv_obj_t *tile);
void ui_device_refresh(void);
void ui_debug_lock_press(void);         /* simulator: start holding the padlock */
void ui_pairing_open(void);              /* "Valitse vyö": scan list, select → settings */

/* ---------- background (ui_scene.c) ---------- */

void ui_scene_build(lv_obj_t *root);          /* first child of ui_root; nothing if flat / night / sun */
void ui_scene_set_tile(int tile);             /* live: dimmer in the middle; other pages: full */
const lv_image_dsc_t *ui_scene_current(void); /* what the background shows now, or NULL */
void ui_scene_awake(bool on);                 /* unlocked: shown; locked: fades to black */
const lv_image_dsc_t *ui_scene_full(void);    /* for sheets; NULL when there is no scene */
lv_opa_t ui_scene_opa(void);

/* ---------- live (ui_live.c) ---------- */

void ui_live_build(lv_obj_t *tile);
void ui_live_fast(void);                 /* ~30 Hz: ECG sweep */
void ui_live_slow(void);                 /* 2 Hz: texts, mode layout */

/* ---------- top level (ui.c) ----------
 * Screen tree:  lv_screen_active()
 *                 └ ui_root (466×466, moved ±2 px once a minute: pixel orbit against burn-in)
 *                     ├ tileview: tile 0 live, 1 recordings, 2 device
 *                     └ page dots (shown 2 s after a page change)
 *               lv_layer_top(): sheets (ui_sheets.c) and the lock overlay (ui_lock.c)
 * Content must stay inside radius 229 so the orbit never pushes it off the glass. */
extern lv_obj_t *ui_root;

void ui_rebuild(void);                   /* theme change: dip to black, delete and rebuild everything */
/* Fade to black, call mid(arg) at the darkest point, fade back in (~0.3 s). Calls made
 * while a dip runs join it. With the screen off, mid runs at once. */
void ui_dip(void (*mid)(void *), void *arg);
bool ui_dip_closing(void);
void ui_goto_tile(int index);
int ui_current_tile(void);
