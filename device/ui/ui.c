/* Top level: screen tree, timers, theme switching, pixel orbit, page dots. */
#include <stdio.h>
#include <string.h>

#include "platform.h"
#include "recorder.h"
#include "session_store.h"
#include "oh_tokens.h"
#include "ui_int.h"

lv_obj_t *ui_root;
static lv_obj_t *tv, *tiles[3], *dots_box, *dots[3];
static int cur_tile;
static uint32_t dots_until;
static bool usb_was;

/* ---------- pixel orbit ----------
 * The whole UI moves in a 9-step loop of ±2 px, one step a minute, like the
 * always-on modes of watches. It costs one full redraw per minute. */
static const int8_t ORBIT[9][2] = {{0, 0}, {1, 1}, {2, 0}, {1, -1}, {0, -2}, {-1, -1}, {-2, 0}, {-1, 1}, {0, 2}};
static int orbit_i;
static uint32_t orbit_last;

static void orbit_tick(void) {
    uint32_t now = lv_tick_get();
    if (lv_tick_diff(now, orbit_last) < 60000) return;
    orbit_last = now;
    orbit_i = (orbit_i + 1) % 9;
    lv_obj_set_pos(ui_root, ORBIT[orbit_i][0], ORBIT[orbit_i][1]);
}

/* ---------- dip to black ----------
 * View changes (sheets opening / closing, pairing, theme switches) fade the screen to
 * black, swap the content at the darkest point and fade back in. A black cover is one
 * cheap fill per frame; a real cross-fade would need a full-screen layer buffer.
 * The cover lives on lv_layer_sys(), so rebuilding lv_layer_top() never touches it,
 * and it swallows touches while it runs. */
#define DIP_OUT_MS 110
#define DIP_IN_MS 180
#define DIP_MAX 6

static lv_obj_t *cover;
static struct {
    void (*cb)(void *);
    void *arg;
} dip_q[DIP_MAX];
static int dip_n;
static enum { DIP_IDLE, DIP_OUT, DIP_IN } dip_phase;
static bool dip_at_dark;   /* the swaps are running: the screen is black now */

/* With a background scene the cover carries the scene too, so only the content dips and
 * the background stays: at v the scene is drawn at v * s (s = the scene's own opacity)
 * over black at a = 1 - (1 - v) / (1 - v * s), which keeps a scene pixel unchanged all the
 * way (scene * s under the cover, scene * s on it). Without a scene: plain black. */
static lv_opa_t cover_scene_s;

static void cover_opa(void *o, int32_t v) {
    if (!cover_scene_s) {
        lv_obj_set_style_bg_opa(o, (lv_opa_t)v, 0);
        return;
    }
    int32_t s = cover_scene_s;
    int32_t b = v * s / 255;                                       /* image opacity */
    int32_t a = b >= 255 ? 255 : 255 - (255 - v) * 255 / (255 - b);   /* black under it */
    lv_obj_set_style_bg_opa(o, (lv_opa_t)LV_CLAMP(0, a, 255), 0);
    lv_obj_set_style_bg_image_opa(o, (lv_opa_t)b, 0);
}

/* at the start of a dip: take the background that is showing now */
static void cover_take_scene(void) {
    const lv_image_dsc_t *src = ui_scene_current();
    cover_scene_s = src ? ui_scene_opa() : 0;
    lv_obj_set_style_bg_image_src(cover, src, 0);
    lv_obj_set_style_bg_image_opa(cover, LV_OPA_TRANSP, 0);
}

static void dip_start(int32_t from, int32_t to, uint32_t ms, lv_anim_completed_cb_t done) {
    lv_anim_delete(cover, cover_opa);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, cover);
    lv_anim_set_exec_cb(&a, cover_opa);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, to > from ? lv_anim_path_ease_in : lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}

static void dip_in_done(lv_anim_t *a) {
    (void)a;
    dip_phase = DIP_IDLE;
    lv_obj_add_flag(cover, LV_OBJ_FLAG_HIDDEN);
}

static void dip_out_done(lv_anim_t *a) {
    (void)a;
    /* darkest point: run the swaps (they may queue more; run those too) */
    dip_at_dark = true;
    for (int i = 0; i < dip_n; i++) dip_q[i].cb(dip_q[i].arg);
    dip_at_dark = false;
    dip_n = 0;
    dip_phase = DIP_IN;
    cover_take_scene();   /* the swap may have changed the background (tile, rebuild) */
    lv_obj_set_style_bg_image_opa(cover, cover_scene_s, 0);
    dip_start(LV_OPA_COVER, LV_OPA_TRANSP, DIP_IN_MS, dip_in_done);
}

/* true while a dip is darkening: what is put on screen now would be covered and shown again */
bool ui_dip_closing(void) { return dip_phase == DIP_OUT && !dip_at_dark; }

void ui_dip(void (*mid)(void *), void *arg) {
    if (!cover || !ui_screen_on() || dip_n >= DIP_MAX) {   /* nothing to see: swap now */
        mid(arg);
        return;
    }
    dip_q[dip_n].cb = mid;
    dip_q[dip_n].arg = arg;
    dip_n++;
    if (dip_phase == DIP_OUT) return;   /* joins the running fade-out */
    int32_t from = dip_phase == DIP_IN ? lv_obj_get_style_bg_opa(cover, 0) : LV_OPA_TRANSP;
    if (dip_phase == DIP_IDLE) cover_take_scene();
    dip_phase = DIP_OUT;
    lv_obj_remove_flag(cover, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(cover);
    dip_start(from, LV_OPA_COVER, DIP_OUT_MS * (LV_OPA_COVER - from) / LV_OPA_COVER + 1, dip_out_done);
}

static void cover_create(void) {
    cover = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(cover);
    lv_obj_set_size(cover, SCR, SCR);
    lv_obj_set_style_bg_color(cover, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(cover, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(cover, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
}

/* ---------- page dots ---------- */

/* The dots fade in and out (opacity on a 60×10 box: a tiny layer, cheap). */
static bool dots_shown;

static void dots_opa(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }
static void dots_hidden(lv_anim_t *a) { lv_obj_add_flag(a->var, LV_OBJ_FLAG_HIDDEN); }

static void dots_fade(bool show) {
    dots_shown = show;
    int32_t from = lv_obj_has_flag(dots_box, LV_OBJ_FLAG_HIDDEN) ? 0 : lv_obj_get_style_opa(dots_box, 0);
    lv_anim_delete(dots_box, dots_opa);
    lv_obj_remove_flag(dots_box, LV_OBJ_FLAG_HIDDEN);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, dots_box);
    lv_anim_set_exec_cb(&a, dots_opa);
    lv_anim_set_values(&a, from, show ? LV_OPA_COVER : LV_OPA_TRANSP);
    lv_anim_set_duration(&a, show ? 200 : 450);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    if (!show) lv_anim_set_completed_cb(&a, dots_hidden);
    lv_anim_start(&a);
}

static void dots_update(void) {
    bool show = (int32_t)(dots_until - lv_tick_get()) > 0;   /* now is before dots_until */
    if (show != dots_shown) dots_fade(show);
    for (int i = 0; i < 3; i++) {
        lv_obj_set_style_bg_color(dots[i], i == cur_tile ? T.text : T.faint, 0);
        lv_obj_set_width(dots[i], i == cur_tile ? 18 : 8);
    }
}

static void tile_changed(lv_event_t *e) {
    lv_obj_t *act = lv_tileview_get_tile_active(tv);
    for (int i = 0; i < 3; i++)
        if (tiles[i] == act) cur_tile = i;
    ui_scene_set_tile(cur_tile);
    dots_until = lv_tick_get() + 2000;
    dots_update();
    if (cur_tile == 1) ui_list_refresh(true);
    if (cur_tile == 2) ui_device_refresh();
}

/* ---------- theme ---------- */

static theme_kind_t wanted_theme(void) {
    if (app_mode() == MODE_NIGHT) return THEME_NIGHT;
    if (g_settings.sun_mode) return THEME_SUN;
    return THEME_NORMAL;
}

static void build(void) {
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, T.bg, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    ui_root = ui_box(scr);
    lv_obj_set_size(ui_root, SCR, SCR);
    lv_obj_set_pos(ui_root, ORBIT[orbit_i][0], ORBIT[orbit_i][1]);
    ui_scene_build(ui_root);   /* behind everything */

    tv = lv_tileview_create(ui_root);
    lv_obj_set_size(tv, SCR, SCR);
    lv_obj_set_style_bg_opa(tv, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollbar_mode(tv, LV_SCROLLBAR_MODE_OFF);
    for (int i = 0; i < 3; i++) {
        tiles[i] = lv_tileview_add_tile(tv, i, 0, (i > 0 ? LV_DIR_LEFT : 0) | (i < 2 ? LV_DIR_RIGHT : 0));
        lv_obj_set_style_bg_opa(tiles[i], LV_OPA_TRANSP, 0);
        lv_obj_set_scrollbar_mode(tiles[i], LV_SCROLLBAR_MODE_OFF);
    }
    lv_obj_add_event_cb(tv, tile_changed, LV_EVENT_VALUE_CHANGED, NULL);

    ui_live_build(tiles[0]);
    ui_list_build(tiles[1]);
    ui_device_build(tiles[2]);

    dots_box = ui_box(ui_root);
    lv_obj_set_size(dots_box, 60, 10);
    lv_obj_align(dots_box, LV_ALIGN_BOTTOM_MID, 0, -24);
    lv_obj_set_flex_flow(dots_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dots_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(dots_box, 6, 0);
    lv_obj_remove_flag(dots_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(dots_box, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(dots_box, LV_OBJ_FLAG_HIDDEN);
    dots_shown = false;
    for (int i = 0; i < 3; i++) {
        dots[i] = ui_box(dots_box);
        lv_obj_set_size(dots[i], 8, 8);
        lv_obj_set_style_radius(dots[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(dots[i], LV_OPA_COVER, 0);
    }
    lv_obj_set_tile_id(tv, cur_tile, 0, LV_ANIM_OFF);
    dots_update();

    ui_sheets_build();
    ui_lock_build();
}

static void rebuild_now(void *unused) {
    (void)unused;
    ui_sheet_close();
    lv_obj_clean(lv_layer_top());
    lv_obj_clean(lv_screen_active());
    ui_theme_apply(wanted_theme());
    build();
    lv_obj_invalidate(lv_screen_active());
}

static bool rebuild_pending;

static void rebuild_mid(void *unused) {
    rebuild_pending = false;
    rebuild_now(unused);
}

/* theme change: fade to black, rebuild, fade in */
void ui_rebuild(void) {
    if (rebuild_pending) return;
    rebuild_pending = true;
    ui_dip(rebuild_mid, NULL);
}

void ui_goto_tile(int index) {
    if (index < 0 || index > 2) return;
    cur_tile = index;
    ui_scene_set_tile(index);
    lv_obj_set_tile_id(tv, index, 0, LV_ANIM_ON);
    dots_until = lv_tick_get() + 2000;
    dots_update();
    if (index == 1) ui_list_refresh(true);
    if (index == 2) ui_device_refresh();
}

void ui_show_tile(int index) { ui_goto_tile(index); }
int ui_current_tile(void) { return cur_tile; }

/* ---------- timers ---------- */

static void fast_timer(lv_timer_t *t) {
    if (!ui_screen_on()) return;
    if (cur_tile == 0) ui_live_fast();
}

static void slow_timer(lv_timer_t *t) {
    ui_lock_tick();
    if (wanted_theme() != T.kind) {
        ui_rebuild();   /* dips to black; the rebuild happens at the darkest point */
        if (rebuild_pending) return;
    }
    rec_summary_t s;
    bool had_rec, saved;
    if (app_battery_empty(&had_rec, &saved)) {
        app_take_stop_event(NULL);   /* no summary: the board is about to switch off */
        ui_wake();
        ui_sheet_battery_empty(had_rec, saved);
        return;
    }
    if (app_take_stop_event(&s)) ui_sheet_summary(&s);
    /* battery critical: wake the screen once so the line is seen, but never at night */
    static bool crit;
    int db = plat_device_battery_pct();
    bool powered = plat_usb_power() || plat_device_charging();
    bool now_crit = db >= 0 && !powered && db < (crit ? OH_BATTERY_CRITICAL + OH_BATTERY_HYSTERESIS : OH_BATTERY_CRITICAL + 1);
    if (now_crit && !crit && T.kind != THEME_NIGHT) ui_wake_for(OH_BATTERY_WAKE_MS);
    crit = now_crit;
    bool usb = plat_usb_connected();
    if (usb != usb_was) {
        usb_was = usb;
        if (OH_HAS_MSC) ui_sheet_usb(usb);
    }
    if (!ui_screen_on()) return;
    orbit_tick();
    dots_update();
    if (cur_tile == 0) ui_live_slow();
    if (cur_tile == 1) ui_list_refresh(false);
    if (cur_tile == 2) ui_device_refresh();
}

/* Momentum ("inertia") scrolling: LVGL's default throw slows a flick down by 10 %
 * per input read, which stops lists almost at once. 3 % lets a quick swipe glide on
 * and ease to a stop, like on a phone. Applies to every pointer (touch) input. */
#define SCROLL_THROW 3

static void scroll_feel(void) {
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER) lv_indev_set_scroll_throw(i, SCROLL_THROW);
}

static void battery_note_cb(lv_timer_t *t) { ui_sheet_battery_note(); }

/* No clock after a power loss (and no computer to set it over USB): ask for the time.
 * Checked until the clock is valid, so the view comes back after a theme rebuild or
 * another sheet (battery note, summary) has replaced it. Recording never waits for it. */
static void clock_check_cb(lv_timer_t *t) {
    if (plat_clock_valid()) {
        lv_timer_delete(t);
        return;
    }
    if (plat_usb_connected() || ui_sheet_open()) return;
    ui_sheet_time();
}

void ui_init(void) {
    scroll_feel();
    ui_theme_init();
    ui_theme_apply(wanted_theme());
    plat_set_brightness(g_settings.brightness_pct);
    orbit_last = lv_tick_get();
    cover_create();
    build();
    lv_timer_create(fast_timer, 50, NULL);   /* ECG sweep at 20 Hz: half the CPU of 30+ */
    lv_timer_create(slow_timer, 500, NULL);
    lv_timer_t *note = lv_timer_create(battery_note_cb, 600, NULL);   /* once the first frame is up */
    lv_timer_set_repeat_count(note, 1);
    lv_timer_create(clock_check_cb, 700, NULL);   /* after the battery note had its turn */
}

/* ---------- simulator hooks ---------- */

bool ui_debug_open(const char *w) {
    if (!strcmp(w, "stop")) { ui_sheet_stop(); return true; }
    if (!strcmp(w, "symptom")) {
        int n = app_mark_symptom();
        if (!n) return false;
        ui_sheet_symptom(n);
        return true;
    }
    if (!strcmp(w, "summary")) {
        rec_summary_t s = app_summary();
        ui_sheet_summary(&s);
        return true;
    }
    if (!strcmp(w, "warnings")) {
        char b[256];
        if (!app_start_warnings(b, sizeof b)) snprintf(b, sizeof b, "Vyön paristo 12 %%, ei ehkä riitä koko päivään\nTilaa noin 6 t");
        ui_sheet_warnings(b);
        return true;
    }
    if (!strcmp(w, "session")) {
        session_info_t s;
        if (session_list(&s, 1) < 1) return false;
        ui_sheet_session(s.id);
        return true;
    }
    if (!strcmp(w, "delete")) {
        if (!ui_debug_delete_newest(false)) return false;
        ui_sheet_delete_confirm();
        return true;
    }
    if (!strcmp(w, "pairing")) { ui_pairing_open(); return true; }
    if (!strcmp(w, "toast")) { ui_toast("Merkintä tallennettu"); return true; }
    if (!strcmp(w, "demo-off")) return app_demo_set(false);
    if (!strcmp(w, "poweroff")) { ui_sheet_power_off(); return true; }
    if (!strcmp(w, "poweroff-yes")) { ui_sheet_power_off(); ui_debug_power_off(); return true; }
    if (!strcmp(w, "settings-end")) { ui_debug_device_end(); return true; }
    if (!strcmp(w, "usb")) { ui_sheet_usb(true); return true; }
    if (!strcmp(w, "time")) { ui_sheet_time(); return true; }
    if (!strcmp(w, "time-date")) { ui_debug_time(true, false); return true; }
    if (!strcmp(w, "time-ok")) { ui_debug_time(false, true); return true; }
    if (!strcmp(w, "picker")) {
        ui_sheet_picker("Maksimisyke", &g_settings.hr_max, 120, 230, 1, "bpm", NULL);
        return true;
    }
    if (!strcmp(w, "close")) {
        ui_sheet_close();
        return true;
    }
    if (!strcmp(w, "lockhold")) {
        ui_lock_set(true);
        ui_debug_lock_press();
        return true;
    }
    if (!strcmp(w, "lock")) {
        ui_lock_set(true);
        ui_lock_show_hint();
        return true;
    }
    return false;
}
