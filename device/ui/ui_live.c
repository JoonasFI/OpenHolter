/* Live tile (tile 0): one thing at a time.
 *
 *  MODE_REST      heart rate, ECG from edge to edge
 *  MODE_NIGHT     clock, recording state, heart rate; nothing moves
 *
 * Batteries show up only when they run low. The layout is switched by hiding / moving
 * objects, never by rebuilding. Searching for the strap and "no skin contact" put a
 * message on top of the view; the view stays visible below a single 80 % black object.
 *
 * ui_live_fast (30 Hz) touches only the ECG chart and its head marker. All texts
 * are updated in ui_live_slow (2 Hz) through ui_set_text, which invalidates only
 * on change. */
#include <stdio.h>
#include <string.h>

#include "activity.h"
#include "platform.h"
#include "recorder.h"
#include "oh_tokens.h"
#include "src/misc/lv_area_private.h"   /* lv_area_intersect */
#include "ui_int.h"

/* ---------- geometry ---------- */

#define ECG_W SCR              /* the round glass cuts the ends */
#define ECG_H 86
#define ECG_Y 250
#define ECG_SECONDS 4
#define ECG_POINTS (130 * ECG_SECONDS)
#define ECG_GAP 22             /* blank samples ahead of the pen (~20 px) */

#define STATUS_W 300
#define STATUS_H 48             /* touch area 48..96: clear of the battery icon at 26..44 */
#define BAT_CY 35              /* battery icon centre from the top */
#define BTN_H 72
#define BTN_PILL_H 76
#define BTN_Y 350
#define LEARN_MARKS 5          /* the symptom button keeps its text this many times */
#define STOP_HOLD_MS 600

/* ---------- objects ---------- */

static lv_obj_t *tile;
static lv_obj_t *status_box, *rec_dot, *status_lbl, *bat_icon;
static lv_obj_t *clock_lbl;
static lv_obj_t *ecg_chart, *ecg_head;
static int32_t ecg_pen_x;   /* write position, px from the left of the trace */
#define ECG_NONE INT32_MIN
static int32_t ecg_v[ECG_POINTS];   /* the sweep, in uV; ECG_NONE = nothing (gap, unplayed) */
static uint32_t ecg_wi;             /* next write index */
static lv_obj_t *hr_val, *hr_unit, *low_lbl;
static int hr_y;   /* top of the number */
static int shown_bpm = -1;   /* what hr_val holds; -1 after a rebuild */
static lv_obj_t *mask, *msg_title, *msg_sub, *msg_note;
static lv_obj_t *btn, *btn_lbl;

typedef enum { BTN_NONE = -1, BTN_START, BTN_SYMPTOM, BTN_SYMPTOM_TEXT, BTN_CANCEL } btn_kind_t;
static btn_kind_t btn_kind;
static int cur_mode;              /* app_mode_t, -1 = not laid out yet */
static bool dot_breathing;
static uint32_t slow_n;

static bool ecg_on;               /* ui_live_fast plays the ECG; decided in ui_live_slow */

/* ---------- small helpers ---------- */

static void show(lv_obj_t *o, bool on) {
    if (on == lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) {
        if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

static void set_color(lv_obj_t *l, lv_color_t c) {
    if (!lv_color_eq(lv_obj_get_style_text_color(l, 0), c)) lv_obj_set_style_text_color(l, c, 0);
}

static lv_obj_t *centered_label(lv_obj_t *parent, const lv_font_t *f, lv_color_t c, int w) {
    lv_obj_t *l = ui_label(parent, f, c, "");
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

static void fmt_ms(char *b, size_t n, uint32_t s) {   /* minutes.seconds: "32.10" */
    snprintf(b, n, "%u.%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

/* ---------- ECG sweep with a playback jitter buffer ---------- */

static uint32_t ecg_seen;
static int32_t ecg_lo = -600, ecg_hi = 1400;
static int32_t win_min = INT32_MAX, win_max = INT32_MIN;
static int32_t last_v;

/* The H10 delivers ECG in bursts of 73 samples (~0.56 s). Drawing each burst as it
 * arrives makes the sweep jump twice a second, so samples are played out at a
 * steady 130 Hz, ECG_DELAY samples behind the newest, with a gentle drift correction
 * (the strap's clock and ours never agree exactly). */
#define ECG_FS 130.04
#define ECG_DELAY 110          /* one H10 frame (73) + BLE jitter margin */

static double ecg_play = -1;   /* playback position, in samples */
static uint32_t ecg_last_tick;
static uint32_t dbg_frames, dbg_moved, dbg_max_step, dbg_samples;

void ui_debug_ecg_steps(uint32_t *frames, uint32_t *moved, uint32_t *max_step, uint32_t *samples, bool reset) {
    *frames = dbg_frames;
    *moved = dbg_moved;
    *max_step = dbg_max_step;
    *samples = dbg_samples;
    if (reset) dbg_frames = dbg_moved = dbg_max_step = dbg_samples = 0;
}

/* ---- the trace ----
 * Own drawing instead of lv_chart: each frame only the strip from the old pen through the
 * blank gap ahead of the new one is invalidated, and the draw handler walks only the
 * columns under it. One min/max point pair per ECG_COL px (the panel has fewer columns
 * than samples), one opaque polyline, square ends. The blank gap ahead of the pen keeps
 * the new sweep from seeming to draw over the old one (no fade: per-segment opacity is
 * what made the old chart heavy). */
#define ECG_COL 2   /* px per drawn point */

static inline int32_t ecg_x(int32_t i) { return i * (ECG_W - 1) / (ECG_POINTS - 1); }

static inline int32_t ecg_y(int32_t v) {
    int32_t y = ECG_H - 1 - (v - ecg_lo) * (ECG_H - 2) / (ecg_hi - ecg_lo);
    return y < 1 ? 1 : y > ECG_H - 2 ? ECG_H - 2 : y;
}

static void ecg_clear(void) {
    for (int i = 0; i < ECG_POINTS; i++) ecg_v[i] = ECG_NONE;
    if (ecg_chart) lv_obj_invalidate(ecg_chart);
}

/* invalidate trace columns x0 .. x0 + len (trace px; wraps past the right end) */
static void ecg_invalidate(int32_t x0, int32_t len) {
    if (len >= ECG_W) {
        lv_obj_invalidate(ecg_chart);
        return;
    }
    lv_area_t c, a;
    lv_obj_get_coords(ecg_chart, &c);
    int32_t pad = T.ecg_width + 1;
    x0 = ((x0 % ECG_W) + ECG_W) % ECG_W;
    a.y1 = c.y1;
    a.y2 = c.y2;
    a.x1 = c.x1 + x0 - pad;
    a.x2 = c.x1 + LV_MIN(x0 + len, ECG_W - 1) + pad;
    lv_obj_invalidate_area(ecg_chart, &a);
    if (x0 + len >= ECG_W) {   /* wrapped */
        a.x1 = c.x1 - pad;
        a.x2 = c.x1 + (x0 + len - ECG_W) + pad;
        lv_obj_invalidate_area(ecg_chart, &a);
    }
}

static void ecg_draw(lv_event_t *e) {
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(ecg_chart, &c);
    lv_area_t clip;
    if (!lv_area_intersect(&clip, &layer->_clip_area, &c)) return;
    /* one min/max pair per ECG_COL px column (R peaks keep their height), one polyline */
    int32_t pad = T.ecg_width + ECG_COL;
    int32_t x0 = LV_MAX(0, clip.x1 - c.x1 - pad) / ECG_COL, x1 = LV_MIN(ECG_W - 1, clip.x2 - c.x1 + pad) / ECG_COL;
    static lv_point_precise_t pts[ECG_W / ECG_COL * 3 + 8];
    int32_t n = 0;
    bool open = false;
    for (int32_t col = x0; col <= x1; col++) {
        int32_t i0 = col * ECG_COL * (ECG_POINTS - 1) / (ECG_W - 1);
        int32_t i1 = ((col + 1) * ECG_COL * (ECG_POINTS - 1) + ECG_W - 2) / (ECG_W - 1);
        if (i1 > ECG_POINTS) i1 = ECG_POINTS;
        int32_t lo = INT32_MAX, hi = INT32_MIN, ilo = 0, ihi = 0;
        bool gap = i1 <= i0;
        for (int32_t i = i0; i < i1; i++) {
            int32_t v = ecg_v[i];
            if (v == ECG_NONE) { gap = true; break; }
            if (v < lo) { lo = v; ilo = i; }
            if (v > hi) { hi = v; ihi = i; }
        }
        if (gap) {
            if (open) pts[n++] = (lv_point_precise_t){LV_DRAW_LINE_POINT_NONE, LV_DRAW_LINE_POINT_NONE};
            open = false;
            continue;
        }
        int32_t x = c.x1 + col * ECG_COL;
        int32_t ya = c.y1 + ecg_y(ilo < ihi ? lo : hi), yb = c.y1 + ecg_y(ilo < ihi ? hi : lo);
        pts[n++] = (lv_point_precise_t){x, ya};
        if (yb != ya) pts[n++] = (lv_point_precise_t){x, yb};
        open = true;
    }
    if (n < 2) return;
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = T.ecg;
    d.width = T.ecg_width;
    d.points = pts;
    d.point_cnt = n;
    lv_draw_line(layer, &d);   /* copies the points */
}

static void ecg_push(int32_t v) {
    ecg_v[ecg_wi] = v;
    for (int k = 1; k <= ECG_GAP; k++) ecg_v[(ecg_wi + k) % ECG_POINTS] = ECG_NONE;
    ecg_wi = (ecg_wi + 1) % ECG_POINTS;
}

static void update_ecg(void) {
    uint32_t c = g_app.ecg_count;
    uint32_t now = lv_tick_get();
    dbg_frames++;
    if (ecg_play < 0) {
        if (c < ECG_DELAY) return;
        ecg_play = (double)c - ECG_DELAY;
        ecg_seen = (uint32_t)ecg_play;
        ecg_last_tick = now;
        return;
    }
    ecg_play += lv_tick_diff(now, ecg_last_tick) * (ECG_FS / 1000.0);
    ecg_last_tick = now;
    double err = ((double)c - ECG_DELAY) - ecg_play;
    if (err > ECG_FS || err < -ECG_FS) ecg_play = (double)c - ECG_DELAY;   /* after a gap or a stall: resync */
    else ecg_play += err * 0.03;
    if (ecg_play > c) ecg_play = c;
    uint32_t upto = (uint32_t)ecg_play;
    if (upto <= ecg_seen) return;
    if (upto - ecg_seen > ECG_POINTS) ecg_seen = upto - ECG_POINTS;
    uint32_t step = upto - ecg_seen;
    dbg_moved++;
    dbg_samples += step;
    if (step > dbg_max_step) dbg_max_step = step;
    while (ecg_seen != upto) {
        int32_t v = g_app.ecg[ecg_seen & (APP_ECG_RING - 1)];
        ecg_push(v);
        if (v < win_min) win_min = v;
        if (v > win_max) win_max = v;
        last_v = v;
        ecg_seen++;
    }

    /* redraw from the old pen through the gap and the fade zone ahead of the new one */
    uint32_t idx = (ecg_wi + ECG_POINTS - 1) % ECG_POINTS;
    int32_t old_x = ecg_pen_x;
    ecg_pen_x = ecg_x((int32_t)idx);
    int32_t moved = ((ecg_pen_x - old_x) % ECG_W + ECG_W) % ECG_W;
    /* the new trace, then a strip at each fade step: a segment changes opacity only where
     * its step boundary moved past it */
    ecg_invalidate(old_x - ECG_COL - 2, moved + ecg_x(ECG_GAP + 1) + 2 * ECG_COL + 4);   /* new trace + newly blanked gap */

    /* head marker at the write position */
    int32_t y0 = lv_obj_get_y(ecg_chart);
    int32_t x = lv_obj_get_x(ecg_chart) + ecg_pen_x;
    lv_obj_set_pos(ecg_head, x - 6, y0 + ecg_y(last_v) - 6);
}

/* every ECG_SECONDS: fit the vertical range to what was played, smoothly */
static void rescale_ecg(void) {
    if (win_max <= win_min) return;
    int32_t span = win_max - win_min;
    if (span < 900) span = 900;
    int32_t mid = (win_max + win_min) / 2;
    int32_t lo = mid - span * 6 / 10, hi = mid + span * 6 / 10;
    ecg_lo = (ecg_lo * 2 + lo) / 3;
    ecg_hi = (ecg_hi * 2 + hi) / 3;
    if (ecg_on) lv_obj_invalidate(ecg_chart);   /* the whole trace at the new scale */
    win_min = INT32_MAX;
    win_max = INT32_MIN;
}

void ui_live_fast(void) {
    if (tile && ecg_on) update_ecg();
}

/* ---------- events ---------- */

static uint32_t stop_press_t;
static bool stop_fired;

/* Stopping is behind a 0.6 s press on the status line; the sheet then asks. */
static void status_event(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) {
        stop_press_t = lv_tick_get();
        stop_fired = false;
    } else if (c == LV_EVENT_PRESSING) {
        if (!stop_fired && recorder_active() && lv_tick_elaps(stop_press_t) >= STOP_HOLD_MS) {
            stop_fired = true;
            ui_sheet_stop();
        }
    } else if (c == LV_EVENT_PRESS_LOST) {
        stop_fired = true;   /* became a swipe */
    } else if (c == LV_EVENT_RELEASED) {
        if (!stop_fired && recorder_active()) ui_toast("Lopeta: pidä painettuna");
        stop_fired = true;
    }
}

static void btn_event(lv_event_t *e) {
    switch (btn_kind) {
    case BTN_SYMPTOM:
    case BTN_SYMPTOM_TEXT: {
        int n = app_mark_symptom();
        if (!n) break;
        if (g_settings.symptom_marks < LEARN_MARKS) {
            g_settings.symptom_marks++;
            settings_save();
        }
        ui_sheet_symptom(n);
        break;
    }
    case BTN_START: {
        char b[256];
        if (app_start_warnings(b, sizeof b) > 0) ui_sheet_warnings(b);
        else if (!app_record_start(true)) ui_toast("Tallennus ei alkanut");
        break;
    }
    case BTN_CANCEL: app_autostart_cancel(); break;
    default: break;
    }
}


/* The recording dot breathes (2 s in, 2 s out) in ~12 steps a second from a timer: an
 * lv_anim would redraw at the full frame rate, 50-60 frames a second for a 12 px dot,
 * and keep doing so with the screen off. Paused while the screen is not on. */
static lv_timer_t *dot_timer;

static void dot_timer_cb(lv_timer_t *t) {
    (void)t;
    if (!dot_breathing || !rec_dot || !ui_screen_on()) return;
    uint32_t ph = lv_tick_get() % 4000;                        /* 0..4000 ms */
    int32_t deg = (int32_t)(ph * 360 / 4000);
    int32_t c = lv_trigo_cos((int16_t)deg);                    /* 1 .. -1 .. 1 */
    int32_t opa = 70 + (255 - 70) * (c + LV_TRIGO_SIN_MAX) / (2 * LV_TRIGO_SIN_MAX);
    lv_opa_t o = (lv_opa_t)(opa & ~7);                         /* fewer redraws for equal steps */
    if (lv_obj_get_style_bg_opa(rec_dot, 0) != o) lv_obj_set_style_bg_opa(rec_dot, o, 0);
}

static void dot_breathe(bool on) {
    if (!dot_timer) dot_timer = lv_timer_create(dot_timer_cb, 80, NULL);
    if (on == dot_breathing) return;
    dot_breathing = on;
    if (!on) lv_obj_set_style_bg_opa(rec_dot, LV_OPA_COVER, 0);
}

/* ---------- build ---------- */

void ui_live_build(lv_obj_t *t) {
    tile = t;
    cur_mode = -1;
    shown_bpm = -1;
    btn_kind = BTN_NONE;
    dot_breathing = false;
    ecg_on = false;
    ecg_play = -1;
    slow_n = 0;
    lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);

    /* status line: breathing REC dot and text; long-press target */
    status_box = ui_box(t);
    lv_obj_set_size(status_box, STATUS_W, STATUS_H);
    lv_obj_set_flex_flow(status_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(status_box, 10, 0);
    lv_obj_add_flag(status_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(status_box, status_event, LV_EVENT_ALL, NULL);

    rec_dot = ui_box(status_box);
    lv_obj_remove_flag(rec_dot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(rec_dot, 12, 12);
    lv_obj_set_style_radius(rec_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(rec_dot, T.rec, 0);
    lv_obj_set_style_bg_opa(rec_dot, LV_OPA_COVER, 0);
    status_lbl = ui_label(status_box, F24, T.dim, "");

    /* device battery: always, alone, centred at the top; the exact figure is in Asetukset */
    bat_icon = ui_battery_icon(t, T.dim);
    lv_obj_align(bat_icon, LV_ALIGN_TOP_MID, 0, BAT_CY - 17 / 2);
    lv_obj_add_flag(bat_icon, LV_OBJ_FLAG_HIDDEN);

    /* night: the clock sits where the ECG is in the other themes */
    clock_lbl = ui_label(t, F32, T.dim, "");
    lv_obj_align(clock_lbl, LV_ALIGN_TOP_MID, 0, ECG_Y + ECG_H / 2 - lv_font_get_line_height(F32) / 2);

    /* ECG sweep */
    ecg_chart = ui_box(t);
    lv_obj_set_size(ecg_chart, ECG_W, ECG_H);
    lv_obj_align(ecg_chart, LV_ALIGN_TOP_MID, 0, ECG_Y);
    lv_obj_remove_flag(ecg_chart, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(ecg_chart, ecg_draw, LV_EVENT_DRAW_MAIN, NULL);
    ecg_clear();

    /* write-position marker: soft halo + small bright core. No LVGL shadow: on an
     * object this small its corner tiles render as stray grey strokes. */
    ecg_head = ui_box(t);
    lv_obj_remove_flag(ecg_head, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(ecg_head, 12, 12);
    lv_obj_set_style_radius(ecg_head, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ecg_head, T.ecg, 0);
    lv_obj_set_style_bg_opa(ecg_head, 90, 0);
    lv_obj_t *core = ui_box(ecg_head);
    lv_obj_remove_flag(core, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(core, 7, 7);
    lv_obj_center(core);
    lv_obj_set_style_radius(core, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(core, T.kind == THEME_NIGHT ? T.text : lv_color_white(), 0);
    lv_obj_set_style_bg_opa(core, LV_OPA_COVER, 0);
    lv_obj_add_flag(ecg_head, LV_OBJ_FLAG_HIDDEN);

    hr_val = centered_label(t, N132, T.text, 300);   /* "188" fits; corners stay 16 px inside the glass */
    hr_unit = ui_label(t, F24, T.dim, "bpm");         /* outside the centring, after the digits */
    low_lbl = centered_label(t, F20, T.warn, 340);   /* only when a battery runs low */

    /* status states: one half-transparent black object over the data view */
    mask = ui_box(t);   /* kept hidden: the status message no longer has a dark cover */
    lv_obj_remove_flag(mask, LV_OBJ_FLAG_CLICKABLE);
    /* the whole screen: over a background scene a band would show hard edges; the
     * symptom button is created later and stays on top */
    lv_obj_set_size(mask, SCR, SCR);
    lv_obj_set_pos(mask, 0, 0);
    lv_obj_set_style_bg_color(mask, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(mask, LV_OPA_80, 0);
    lv_obj_add_flag(mask, LV_OBJ_FLAG_HIDDEN);

    msg_title = centered_label(t, F32, T.text, 360);
    lv_obj_align(msg_title, LV_ALIGN_TOP_MID, 0, 148);
    msg_sub = centered_label(t, F20, T.text, 340);
    lv_obj_align(msg_sub, LV_ALIGN_TOP_MID, 0, 196);
    msg_note = centered_label(t, F20, T.dim, 340);
    lv_label_set_long_mode(msg_note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(msg_note, LV_ALIGN_TOP_MID, 0, 230);
    show(msg_title, false);
    show(msg_sub, false);
    show(msg_note, false);

    /* main button; no outline (burn-in) */
    btn = ui_button(t, "", BTN_H, BTN_H, T.panel_hi, T.text);
    lv_obj_set_ext_click_area(btn, 16);   /* the plain "+" is small: ~10 mm target */
    lv_obj_align(btn, LV_ALIGN_TOP_MID, 0, BTN_Y);
    btn_lbl = lv_obj_get_child(btn, 0);
    lv_obj_set_style_text_font(btn_lbl, F24, 0);
    lv_obj_add_event_cb(btn, btn_event, LV_EVENT_CLICKED, NULL);

    ui_live_slow();
}

/* ---------- layout per mode (only on a mode change) ---------- */

/* The message block. Positions match the design prototype (design/prototype.html), centre
 * to centre. msg_lift: the longest strap hint needs a 412 px wide box; under "Tallennus
 * jatkuu" its corners would reach past the edge rule, so the block moves up a little. */
static int msg_lift;

static void place_msg(void) {
    int my = 166 - msg_lift;
    lv_obj_align(msg_title, LV_ALIGN_TOP_MID, 0, my);
    lv_obj_align(msg_sub, LV_ALIGN_TOP_MID, 0, my + 46);
    lv_obj_align(msg_note, LV_ALIGN_TOP_MID, 0, my + 78);
}

static void apply_layout(int mode) {
    /* the same layout in every theme (night only swaps the ECG for a clock) */
    cur_mode = mode;
    lv_obj_align(status_box, LV_ALIGN_TOP_MID, 0, 48);   /* centre 72 */
    place_msg();

    /* the number: centred between the status line and the ECG */
    hr_y = 91;
    lv_obj_align(hr_val, LV_ALIGN_TOP_MID, 0, hr_y);
    lv_obj_align(low_lbl, LV_ALIGN_TOP_MID, 0, 224);
}

/* "bpm" 8 px after the digits' real width, on their baseline; the number never moves */
static void place_unit(const char *txt) {
    lv_point_t sz, usz;
    lv_text_get_size(&sz, txt, N132, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_text_get_size(&usz, "bpm", F24, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int32_t w = sz.x, uw = usz.x;
    /* baseline = line height - base_line, from the top of each label */
    int32_t base = hr_y + lv_font_get_line_height(N132) - N132->base_line;
    int32_t uy = base - (lv_font_get_line_height(F24) - F24->base_line);
    lv_obj_align(hr_unit, LV_ALIGN_TOP_MID, w / 2 + 8 + uw / 2, uy);
}

static void set_button(btn_kind_t k) {
    if (k == btn_kind) return;
    btn_kind = k;
    lv_color_t bg = T.panel_hi, fg = T.text;
    const char *txt = "";
    int w = 150;
    switch (k) {
    case BTN_START: txt = "Aloita"; bg = T.accent; fg = T.on_accent; break;
    case BTN_SYMPTOM: txt = LV_SYMBOL_PLUS; w = BTN_H; fg = T.symptom; break;
    case BTN_SYMPTOM_TEXT: txt = "Merkitse oire"; w = 220; fg = T.symptom; break;
    case BTN_CANCEL: txt = "Peru"; break;
    default: break;
    }
    lv_obj_set_size(btn, w, k == BTN_SYMPTOM ? BTN_H : BTN_PILL_H);   /* round plus 72, pills 76 */
    lv_obj_set_style_bg_color(btn, bg, 0);
    lv_obj_set_style_text_color(btn_lbl, fg, 0);
    ui_set_text(btn_lbl, txt);
}

/* ---------- slow update ---------- */

/* "Vyö 12 %": the strap only (the device battery has its icon at the top). A line that
 * has come stays until the battery is OH_BATTERY_HYSTERESIS points above the limit. */
static bool low_battery_text(char *b, size_t n) {
    static bool strap_low;
    int sb = g_app.link == LINK_STREAMING ? g_app.strap.battery : -1;
    strap_low = sb >= 0 && sb < (strap_low ? OH_BATTERY_LOW + OH_BATTERY_HYSTERESIS : OH_BATTERY_LOW + 1);
    if (strap_low) snprintf(b, n, "Vyö %d %%", sb);
    return strap_low;
}

void ui_live_slow(void) {
    if (!tile) return;
    char b[160], d[32];
    int mode = app_mode();
    if (mode != cur_mode) apply_layout(mode);

    bool streaming = g_app.link == LINK_STREAMING;
    bool contact = streaming && g_app.contact;
    bool masked = !contact;
    bool rec = recorder_active();
    int cd = rec ? -1 : app_autostart_countdown();
    int bpm = contact ? g_app.bpm : 0;
    uint64_t wall = plat_wall_ns();
    char clk[16] = "";
    if (wall && plat_clock_valid()) ui_fmt_clock(clk, sizeof clk, wall);
    else snprintf(clk, sizeof clk, "\xE2\x80\x93");   /* "–": the clock is not set */

    /* status line */
    show(rec_dot, rec);
    dot_breathe(rec);
    if (rec) {
        uint32_t secs = (uint32_t)((plat_mono_ns() - recorder_started_mono_ns()) / 1000000000ULL);
        ui_fmt_duration(d, sizeof d, secs);
        if (app_demo()) ui_set_textf(status_lbl, "%s · Demo", d);
        else ui_set_text(status_lbl, d);
        /* storage estimate asks the file system: every 10 s is plenty */
        static bool low_storage;
        if (slow_n % 20 == 0) low_storage = app_hours_left() < 2.0;
        set_color(status_lbl, low_storage ? T.warn : T.text);
    } else if (cd >= 0) {
        ui_set_textf(status_lbl, "Tallennus alkaa %d s", cd);
        set_color(status_lbl, T.text);
    } else {
        if (app_demo()) ui_set_text(status_lbl, "Demovyö");   /* the ECG is not real: say so */
        else ui_set_text(status_lbl, mode == MODE_NIGHT ? "" : clk);   /* night: the clock is below */
        set_color(status_lbl, T.dim);
    }
    /* device battery: always shown at the top (not when unknown). Warn colour at
     * OH_BATTERY_LOW and below, back to dim only at LOW + HYSTERESIS; dim with a bolt on USB. */
    int db = plat_device_battery_pct();
    bool powered = plat_usb_power() || plat_device_charging();
    static bool bat_low;
    bat_low = db >= 0 && !powered && db < (bat_low ? OH_BATTERY_LOW + OH_BATTERY_HYSTERESIS : OH_BATTERY_LOW + 1);
    show(bat_icon, db >= 0);
    if (db >= 0) {
        ui_battery_icon_set(bat_icon, db, powered);
        ui_battery_icon_color(bat_icon, bat_low ? T.warn : T.dim);
    }

    /* which objects belong to this mode */
    bool m_rest = mode == MODE_REST, m_night = mode == MODE_NIGHT;
    show(clock_lbl, m_night);
    if (m_night) ui_set_text(clock_lbl, clk);
    show(ecg_chart, m_rest && !masked);   /* no stale trace behind the message */
    show(hr_val, bpm > 0);
    show(hr_unit, bpm > 0);   /* no unit without a number */
    if (bpm > 0 && bpm != shown_bpm) {
        char b[8];
        snprintf(b, sizeof b, "%d", bpm);
        ui_set_text(hr_val, b);
        place_unit(b);
    }
    shown_bpm = bpm;

    /* ECG playback, only where it is shown */
    bool on = m_rest && !masked;
    if (on != ecg_on) {
        if (on) {
            ecg_clear();   /* stale trace away */
        }
        ecg_play = -1;   /* resync after a pause */
        ecg_on = on;
    }
    show(ecg_head, on && ecg_play >= 0);
    if (++slow_n % (2 * ECG_SECONDS) == 0) rescale_ecg();

    bool low = rec && !masked && low_battery_text(b, sizeof b);
    if (low) ui_set_text(low_lbl, b);
    show(low_lbl, low);

    /* status states on top of the view */
    /* no dark cover: the message sits on the background like any other view (user's choice) */
    show(msg_title, masked);
    show(msg_sub, masked);
    if (masked) {
        bool wide = false;   /* the long strap hint is up */
        b[0] = 0;
        if (!streaming) {
            ui_set_text(msg_title, g_app.link == LINK_CONNECTING ? "Yhdistetään H10:een" : "Etsitään H10:tä");
            const char *nm = g_settings.strap_name[0] ? g_settings.strap_name : g_app.strap.name;
            uint32_t el = (uint32_t)((plat_mono_ns() - g_app.link_since_ns) / 1000000000ULL);
            ui_fmt_duration(d, sizeof d, el);
            if (nm[0]) ui_set_textf(msg_sub, "%s · %s", nm, d);
            else ui_set_text(msg_sub, d);
            if (rec) {
                fmt_ms(d, sizeof d, app_gap_secs());
                snprintf(b, sizeof b, "Tallennus jatkuu · katko %s", d);
            }
            /* one hint at a time, the likeliest first; none in the night theme */
            /* the long one breaks by hand: two lines, 368 and 411 px wide */
            const char *hint = T.kind == THEME_NIGHT ? NULL
                               : el >= 180 ? "Ei vieläkään? Vaihda vyön paristo tai\nkatkaise vyön yhteys toiseen laitteeseen."
                               : el >= 60  ? "Vyö löytyy, kun se on päällä ja elektrodit ovat kosteat."
                                           : NULL;
            if (hint) snprintf(b + strlen(b), sizeof b - strlen(b), "%s%s", b[0] ? "\n" : "", hint);
            wide = hint && el >= 180;
        } else {
            ui_set_text(msg_title, "Ei ihokontaktia");
            ui_set_text(msg_sub, "Kostuta elektrodit");
            if (rec) {
                fmt_ms(d, sizeof d, app_gap_secs());
                snprintf(b, sizeof b, "Tallennus jatkuu · katko %s", d);
            }
        }
        ui_set_text(msg_note, b);
        show(msg_note, b[0] != 0);
        lv_obj_set_width(msg_note, wide ? 412 : 340);
        int lift = wide && rec ? 12 : 0;
        if (lift != msg_lift) {
            msg_lift = lift;
            place_msg();
        }
    } else {
        show(msg_note, false);
    }

    /* main button. Hidden while locked (the padlock sits there) and while there is
     * nothing to start: the message above already says what is missing. */
    show(btn, !ui_locked() && (rec || cd >= 0 || !masked));
    if (rec) set_button(BTN_SYMPTOM);   /* always the round plus, as in the design (the text pill is no longer used) */
    else if (cd >= 0) set_button(BTN_CANCEL);
    else set_button(BTN_START);
}
