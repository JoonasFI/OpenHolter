/* Screen lock, auto-lock, dimming and screen-off.
 *
 * The overlay is the topmost child of lv_layer_top() (ui.c builds it after the
 * sheets). It is transparent and full screen:
 *  - locked: clickable, eats every touch; a 96 px hold ring at the bottom
 *    unlocks after a 1 s hold; "Pidä avataksesi" shows for 3 s after a tap.
 *  - screen off (locked or not): clickable with the ring hidden, so the touch that
 *    wakes the screen never acts on anything underneath.
 *  - unlocked and screen on: hidden.
 * State lives in statics outside the widgets, so it survives ui_lock_build() after
 * a theme rebuild. */
#include <stdlib.h>
#include "platform.h"
#include <string.h>

#include "oh_tokens.h"
#include "recorder.h"
#include "ui_int.h"

#define HINT_MS 3000
#define DIM_LEAD_S 5

static bool locked;
static bool screen_on = true;
static bool dimmed;
static bool swallowing;        /* the press that woke the screen is still down */
static uint32_t hint_until;
static bool indev_hooked;

static lv_obj_t *overlay, *ring, *hint, *hit;

/* Rest while recording: instead of a black screen only "● 3 h 02 min" stays, at the lowest
 * readable brightness, wandering slowly against burn-in. A black screen then always means
 * that nothing is being recorded. */
#define REST_BRIGHTNESS 15     /* % — 4 % was unreadable on the panel */
static lv_obj_t *rest, *rest_row, *rest_lbl;
static bool resting;           /* panel on in the rest view */
static uint32_t rest_shown_min = UINT32_MAX;
static uint64_t last_wake_ns;

#define LOCK_HINT 0
#define LOCK_BOTTOM 34   /* ring and target centred at y 384, where the 56 px ring was */

/* ---------- brightness ---------- */

static int wanted_brightness(void) {
    int b = g_settings.sun_mode ? 100 : g_settings.brightness_pct;
    if (app_mode() == MODE_NIGHT && b > 25) b = 25;   /* night: low, but readable at a glance */
    /* at rest (locked) everything dims to 75 %, like the background fading out; the panel
     * brightness does it for free. Not in sun mode: that is for reading outdoors. */
    if (locked && !g_settings.sun_mode) b = b * 75 / 100;
    if (b < 1) b = 1;
    return b;
}

/* Brightness changes are ramped so the screen fades out and in instead of
 * snapping. cur_b is what the panel is set to right now. */
#define FADE_IN_MS 250
#define FADE_OUT_MS 450
#define FADE_DIM_MS 600
static int32_t cur_b = -1;

static void bright_exec(void *var, int32_t v) {
    cur_b = v;
    plat_set_brightness((int)v);
}

static void fade_out_done(lv_anim_t *a) {
    (void)a;
    plat_display_power(false);
}

static void bright_to(int target, uint32_t ms, bool power_off_after) {
    lv_anim_delete(&cur_b, bright_exec);
    if (cur_b < 0) cur_b = target;   /* first call: no ramp */
    if (cur_b == target && !power_off_after) {
        plat_set_brightness(target);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &cur_b);
    lv_anim_set_exec_cb(&a, bright_exec);
    lv_anim_set_values(&a, cur_b, target);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    if (power_off_after) lv_anim_set_completed_cb(&a, fade_out_done);
    lv_anim_start(&a);
}

static void brightness_full(void) {
    dimmed = false;
    bright_to(wanted_brightness(), FADE_IN_MS, false);
}

static void brightness_dim(void) {
    int b = wanted_brightness() * 30 / 100;
    dimmed = true;
    bright_to(b < 1 ? 1 : b, FADE_DIM_MS, false);
}

static int screen_timeout_s(void) {
    if (app_mode() == MODE_NIGHT) return 10;
    return g_settings.screen_timeout_s;
}

/* ---------- overlay state ---------- */

static void set_hidden(lv_obj_t *o, bool hide) {
    if (!o) return;
    if (hide == lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (hide) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void apply(void) {
    if (!overlay) return;
    bool show = locked || !screen_on || swallowing;
    set_hidden(overlay, !show);
    set_hidden(rest, !(resting && !screen_on));
    set_hidden(ring, !(locked && screen_on));
    /* the padlock's touch target only while locked and lit: the overlay also shows while
     * the screen is off (to swallow the waking touch), and that touch must not start a hold */
    set_hidden(hit, !(locked && screen_on));
    /* "Pidä avataksesi" is hidden for now (looked messy over the live texts);
     * set LOCK_HINT to 1 to bring it back. */
    bool hint_on = LOCK_HINT && locked && screen_on && (int32_t)(hint_until - lv_tick_get()) > 0;
    set_hidden(hint, !hint_on);
}

static void rest_update(bool force) {
    if (!rest) return;
    uint64_t now = plat_mono_ns();
    uint32_t min = (uint32_t)(now / 60000000000ULL);   /* OH_REST_STEP_MS steps */
    if (!force && min == rest_shown_min) return;
    rest_shown_min = min;
    /* duration in minutes; dropped after a very long rest without a wake */
    bool dot_only = now - last_wake_ns >= (uint64_t)OH_REST_DOT_ONLY_AFTER_H * 3600000000000ULL;
    uint32_t m = (uint32_t)((now - recorder_started_mono_ns()) / 60000000000ULL);
    if (m < 60) ui_set_textf(rest_lbl, "%u min", (unsigned)m);
    else ui_set_textf(rest_lbl, "%u h %02u min", (unsigned)(m / 60), (unsigned)(m % 60));
    set_hidden(rest_lbl, dot_only);
    /* a Lissajous figure-8 over +-RANGE_X x +-RANGE_Y, one round per OH_REST_CYCLE_MIN
     * minutes: about OH_REST_STEP_PX per step */
    int32_t deg = (int32_t)((min % OH_REST_CYCLE_MIN) * 360 / OH_REST_CYCLE_MIN);
    int32_t x = OH_REST_RANGE_X * lv_trigo_sin((int16_t)deg) / LV_TRIGO_SIN_MAX;
    int32_t y = OH_REST_RANGE_Y * lv_trigo_sin((int16_t)((2 * deg) % 360)) / LV_TRIGO_SIN_MAX;
    lv_obj_align(rest_row, LV_ALIGN_CENTER, x, y);
}

static void rest_enter(void) {
    resting = true;
    lv_anim_delete(&cur_b, bright_exec);
    plat_display_power(true);
    rest_update(true);
    bright_to(REST_BRIGHTNESS, FADE_OUT_MS, false);
    apply();
}

static void rest_leave_to_black(void) {
    resting = false;
    bright_to(0, FADE_OUT_MS, true);
    apply();
}

static void screen_set(bool on) {
    if (on == screen_on) return;
    screen_on = on;
    if (on) {
        resting = false;
        last_wake_ns = plat_mono_ns();
        lv_anim_delete(&cur_b, bright_exec);   /* a fade-out in progress is cancelled */
        if (cur_b <= 0) {
            cur_b = 0;
            plat_set_brightness(0);            /* panel on at black, then fade in */
        }
        plat_display_power(true);
        lv_obj_invalidate(lv_screen_active());
        lv_obj_invalidate(lv_layer_top());
        brightness_full();
    } else if (recorder_active()) {
        rest_enter();
    } else {
        bright_to(0, FADE_OUT_MS, true);       /* fade to black, then panel off */
    }
    apply();
}

/* ---------- events ---------- */

static void overlay_event(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) {
        if (!screen_on) {
            swallowing = true;
            ui_wake();
        }
        if (locked) hint_until = lv_tick_get() + HINT_MS;
        apply();
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        swallowing = false;
        apply();
    }
}

/* At rest only the padlock shows; the ring appears while a finger holds it. */
static void ring_visible(bool on) {
    (void)on;   /* never shown: the rim round the glass shows the hold */
    lv_obj_set_style_arc_opa(ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_arc_opa(ring, LV_OPA_TRANSP, LV_PART_INDICATOR);
}

/* the touch target hands its presses to the ring's button */
static void hit_event(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED && !(locked && screen_on)) return;
    if (c == LV_EVENT_PRESSED || c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST)
        lv_obj_send_event(lv_event_get_user_data(e), c, NULL);
}

/* The rim is RIM_SEGS arcs, each with its own fixed colour from red at 12 o'clock to green
 * at the end. Changing one arc's colour would redraw the whole 452 px ring and the
 * background under it on every step (100–200 ms per frame on the board); this way only
 * the head of the ring is drawn each frame. */
#define RIM_SEGS 24
#define RIM_SEG_DEG (360 / RIM_SEGS)
static lv_obj_t *rim[RIM_SEGS];

static void rim_follow(int32_t v, void *user) {
    int deg = (int)(v * 360 / 1000);
    for (int k = 0; k < RIM_SEGS; k++) {
        if (!rim[k]) return;
        int d = deg - k * RIM_SEG_DEG;
        d = d < 0 ? 0 : d > RIM_SEG_DEG ? RIM_SEG_DEG : d;
        if (lv_arc_get_value(rim[k]) != d) lv_arc_set_value(rim[k], d);
    }
}

static void ring_event(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) {
        ring_visible(true);
        /* a press on the ring also counts as a tap: show the hint */
        if (locked) {
            hint_until = lv_tick_get() + HINT_MS;
            apply();
        }
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        ring_visible(false);
    }
}

/* Padlock drawn from two objects (LVGL's symbol font has no lock glyph):
 * a rounded body and a round-topped shackle. Not clickable, so presses reach the button. */
static void lock_icon(lv_obj_t *btn, lv_color_t c) {
    /* the shackle: one box with a round top and no bottom border; the body hides its foot */
    lv_obj_t *shackle = ui_box(btn);
    lv_obj_set_size(shackle, 16, 20);
    lv_obj_set_style_radius(shackle, 8, 0);
    lv_obj_set_style_border_width(shackle, 3, 0);
    lv_obj_set_style_border_side(shackle, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_RIGHT, 0);
    lv_obj_set_style_border_color(shackle, c, 0);
    lv_obj_align(shackle, LV_ALIGN_CENTER, 0, -4);
    lv_obj_remove_flag(shackle, LV_OBJ_FLAG_CLICKABLE);   /* presses must reach the button */

    lv_obj_t *body = ui_box(btn);
    lv_obj_set_size(body, 22, 16);
    lv_obj_set_style_radius(body, 3, 0);
    lv_obj_set_style_bg_color(body, c, 0);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    lv_obj_align(body, LV_ALIGN_CENTER, 0, 9);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_CLICKABLE);
}

static void unlock_done(void *user) {
    ui_lock_set(false);
    ui_activity();
}

/* Any press anywhere: undo the dimming at once (the tick would take up to 500 ms). */
static void indev_event(lv_event_t *e) {
    if (!screen_on) ui_wake();
    else if (dimmed) brightness_full();
}

/* ---------- public ---------- */

void ui_lock_build(void) {
    /* lv_layer_top() was just cleaned */
    swallowing = false;

    if (!indev_hooked) {
        for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) {
            if (lv_indev_get_type(i) != LV_INDEV_TYPE_POINTER) continue;
            lv_indev_add_event_cb(i, indev_event, LV_EVENT_PRESSED, NULL);
            indev_hooked = true;
        }
    }

    memset(rim, 0, sizeof rim);   /* the old ones went with lv_layer_top() */
    hit = NULL;
    rest = rest_row = rest_lbl = NULL;
    overlay = ui_box(lv_layer_top());
    lv_obj_set_size(overlay, SCR, SCR);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(overlay, overlay_event, LV_EVENT_ALL, NULL);

    /* Hold ring: 96 px, 3 px thick, shown only while held, filling clockwise from 12.
     * The touch target is its own 128 × 96 px object (about 12 × 9 mm) centred on the
     * padlock: LVGL does not look for a child's extended click area outside its parent,
     * so the ring's own button could never be larger than the ring. The target passes
     * its presses on to the ring's button, which runs the hold. */
    ring = ui_hold_ring(overlay, 96, "", T.dim, T.bg, 1000, unlock_done, NULL);
    lv_obj_t *rb = lv_obj_get_child(ring, 0);
    lv_obj_remove_flag(rb, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(rb, LV_OPA_TRANSP, 0);
    lv_obj_align(ring, LV_ALIGN_BOTTOM_MID, 0, -LOCK_BOTTOM);
    ring_visible(false);
    lv_obj_add_event_cb(rb, ring_event, LV_EVENT_ALL, NULL);

    hit = ui_box(overlay);
    lv_obj_set_size(hit, 128, 96);
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(hit, LV_ALIGN_BOTTOM_MID, 0, -LOCK_BOTTOM);
    lv_obj_add_event_cb(hit, hit_event, LV_EVENT_ALL, rb);
    lock_icon(hit, T.dim);

    /* the same hold on the rim: fills clockwise from 12 o'clock, red turning green */
    for (int k = 0; k < RIM_SEGS; k++) {
        lv_obj_t *a = lv_arc_create(overlay);
        lv_obj_remove_style_all(a);
        lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(a, 452, 452);
        lv_obj_center(a);
        lv_arc_set_rotation(a, 270 + k * RIM_SEG_DEG);
        lv_arc_set_bg_angles(a, 0, RIM_SEG_DEG);
        lv_arc_set_range(a, 0, RIM_SEG_DEG);
        lv_arc_set_value(a, 0);
        lv_obj_set_style_arc_width(a, 6, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(a, lv_color_mix(T.ok, T.danger, (uint8_t)((k * 2 + 1) * 255 / (2 * RIM_SEGS))),
                                   LV_PART_INDICATOR);
        rim[k] = a;
    }
    ui_hold_ring_follow(ring, rim_follow, NULL);

    /* rest view: black, with only the recording's dot and duration */
    rest = ui_box(overlay);
    lv_obj_set_size(rest, SCR, SCR);
    lv_obj_set_style_bg_color(rest, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(rest, LV_OPA_COVER, 0);
    lv_obj_remove_flag(rest, LV_OBJ_FLAG_CLICKABLE);   /* the overlay takes the waking touch */
    rest_row = ui_box(rest);
    lv_obj_set_size(rest_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(rest_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(rest_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(rest_row, 10, 0);
    lv_obj_remove_flag(rest_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *dot = ui_box(rest_row);
    lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(dot, 12, 12);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, T.rec, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    rest_lbl = ui_label(rest_row, F24, T.dim, "");
    lv_obj_add_flag(rest, LV_OBJ_FLAG_HIDDEN);
    rest_shown_min = UINT32_MAX;
    if (resting) rest_update(true);

    /* opaque pill, so it stays readable even if it meets a live text line */
    hint = ui_label(overlay, F20, T.text, "Pidä avataksesi");
    lv_obj_set_style_bg_color(hint, T.bg, 0);
    lv_obj_set_style_bg_opa(hint, LV_OPA_COVER, 0);
    lv_obj_set_width(hint, 340);   /* covers the whole secondary line under it */
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_ver(hint, 4, 0);
    lv_obj_set_style_radius(hint, LV_RADIUS_CIRCLE, 0);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -124);

    if (screen_on && !dimmed) brightness_full();   /* the theme (night / sun) may have changed */
    apply();
}

bool ui_locked(void) { return locked; }

/* simulator: a finger on the padlock that stays there */
void ui_debug_lock_press(void) {
    if (ring) lv_obj_send_event(lv_obj_get_child(ring, 0), LV_EVENT_PRESSED, NULL);
}

void ui_lock_set(bool on) {
    if (on == locked) return;
    locked = on;
    ui_scene_awake(!on);
    if (screen_on && !dimmed) bright_to(wanted_brightness(), on ? FADE_DIM_MS : FADE_IN_MS, false);
    if (ring) ui_hold_ring_reset(ring);
    hint_until = lv_tick_get();
    apply();
}

void ui_activity(void) {
    lv_display_trigger_activity(NULL);
    if (screen_on && dimmed) brightness_full();
}

void ui_wake(void) {
    lv_display_trigger_activity(NULL);
    if (!screen_on) screen_set(true);
    else if (dimmed) brightness_full();
}

/* A wake nobody asked for (battery critical): off again after ms unless touched. */
static uint32_t short_wake_at, short_wake_ms;

void ui_wake_for(uint32_t ms) {
    bool was_on = screen_on;
    ui_wake();
    if (!was_on) {
        short_wake_at = lv_tick_get();
        short_wake_ms = ms;
    }
}

bool ui_screen_on(void) { return screen_on; }

void ui_lock_tick(void) {
    uint32_t idle = lv_display_get_inactive_time(NULL);

    /* auto-lock only while recording (it guards the symptom and stop controls; before a
     * recording there is nothing to guard, and "Aloita" must not need an unlock first),
     * only in the live view and only when no sheet is waiting for input. When the
     * recording ends the lock opens by itself, without the hold animation. */
    static bool was_rec;
    bool rec = recorder_active();
    if (was_rec && !rec && locked) ui_lock_set(false);
    was_rec = rec;
    if (!locked && rec && ui_current_tile() == 0 && !ui_sheet_open() && g_settings.lock_after_s > 0 &&
        idle >= (uint32_t)g_settings.lock_after_s * 1000u)
        ui_lock_set(true);

    if (short_wake_ms) {
        uint32_t since = lv_tick_elaps(short_wake_at);
        if (!screen_on || idle + 200 < since) short_wake_ms = 0;   /* touched: normal timeout */
        else if (since >= short_wake_ms) {
            short_wake_ms = 0;
            screen_set(false);
        }
    }

    if (!screen_on) {
        if (rec && !resting) rest_enter();          /* a recording started in the dark */
        else if (!rec && resting) rest_leave_to_black();   /* ended: black means not recording */
        else if (resting) rest_update(false);       /* once a minute */
    }

    int timeout = screen_timeout_s();
    if (!screen_on) {
        if (idle < 1000) screen_set(true);   /* activity from ui_activity() or the platform */
    } else if (timeout > 0) {
        uint32_t off_ms = (uint32_t)timeout * 1000u;
        uint32_t dim_ms = timeout > DIM_LEAD_S ? off_ms - DIM_LEAD_S * 1000u : off_ms / 2;
        if (idle >= off_ms) screen_set(false);
        else if (idle >= dim_ms && !dimmed) brightness_dim();
        else if (idle < dim_ms && dimmed) brightness_full();
    } else if (dimmed) {
        brightness_full();
    }

    apply();   /* hides the hint once its 3 s are over */
}

void ui_lock_show_hint(void) {
    hint_until = lv_tick_get() + HINT_MS;
    apply();
}
