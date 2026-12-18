/* Theme, fonts and small widgets shared by all UI modules. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "platform.h"
#include "ui_int.h"
#include "oh_tokens.h"

extern const unsigned char montserrat_medium_ttf[];
extern const unsigned int montserrat_medium_ttf_len;

theme_t T;
const lv_font_t *F20, *F24, *F32, *N64, *N104, *N132;

static lv_font_t *ttf(int size) {
    return lv_tiny_ttf_create_data(montserrat_medium_ttf, montserrat_medium_ttf_len, size);
}

/* Text: the built-in (pre-rendered) Montserrat Medium has ASCII and the LV_SYMBOL_*
 * glyphs and is fastest; the same face from the TTF fills in ä ö å · – … as fallback. */
static const lv_font_t *text_font(lv_font_t *copy, const lv_font_t *builtin, int size) {
    *copy = *builtin;
    copy->fallback = ttf(size);
    return copy;
}

void ui_theme_init(void) {
    if (F20) return;
    /* nothing under 20 px: the stems are about 2 px there, only 1.5 px (blurry) at 16 */
    static lv_font_t f20, f24, f32;
    F20 = text_font(&f20, &lv_font_montserrat_20, 20);
    F24 = text_font(&f24, &lv_font_montserrat_24, 24);
    F32 = text_font(&f32, &lv_font_montserrat_32, 32);
    /* big digits: only the TTF goes this large */
    lv_font_t *n;
    N64 = (n = ttf(64)) ? n : &lv_font_montserrat_48;
    N104 = (n = ttf(104)) ? n : &lv_font_montserrat_48;
    N132 = (n = ttf(132)) ? n : &lv_font_montserrat_48;
}

void ui_theme_apply(theme_kind_t k) {
    /* Colours come from the shared design tokens (design/tokens.json -> oh_tokens.h):
     * white ECG and "go", magenta symptom, red only for recording, stopping and deleting,
     * green only for a good signal, heart-rate blue for the zones. */
    const oh_theme_t *o = k == THEME_SUN ? &OH_THEME_SUN : k == THEME_NIGHT ? &OH_THEME_NIGHT : &OH_THEME_NORMAL;
    T.kind = k;
    T.bg = lv_color_hex(o->bg);
    T.text = lv_color_hex(o->text);
    T.dim = lv_color_hex(o->dim);
    T.faint = lv_color_hex(o->faint);
    T.panel = lv_color_hex(o->panel);
    T.panel_hi = lv_color_hex(o->panel_hi);   /* neutral buttons */
    T.accent = lv_color_hex(o->primary);      /* "go" and switches: white, never a hue */
    T.on_accent = lv_color_hex(o->on_primary);
    T.danger = lv_color_hex(o->danger);       /* stop and delete only */
    T.on_danger = lv_color_hex(o->on_danger);
    T.ecg = lv_color_hex(o->ecg);
    T.symptom = lv_color_hex(o->symptom);
    T.heart = lv_color_hex(o->zones[3]);
    T.rec = lv_color_hex(o->rec);
    T.rec_dark = lv_color_mix(T.rec, T.bg, LV_OPA_20);
    T.warn = lv_color_hex(o->warn);
    T.ok = lv_color_hex(o->ok);
    T.ecg_width = o->ecg_width;
}

uint32_t ui_zone_color(int zone) {
    const oh_theme_t *o = T.kind == THEME_SUN ? &OH_THEME_SUN : T.kind == THEME_NIGHT ? &OH_THEME_NIGHT : &OH_THEME_NORMAL;
    return o->zones[zone < 0 ? 0 : zone > 5 ? 5 : zone];
}

/* ---------- helpers ---------- */

lv_obj_t *ui_label(lv_obj_t *parent, const lv_font_t *f, lv_color_t c, const char *txt) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    /* a little air between wrapped lines (single lines are unaffected) */
    lv_obj_set_style_text_line_space(l, lv_font_get_line_height(f) / 7, 0);
    lv_label_set_text(l, txt);
    return l;
}

void ui_set_text(lv_obj_t *l, const char *t) {
    if (strcmp(lv_label_get_text(l), t) != 0) lv_label_set_text(l, t);
}

void ui_set_textf(lv_obj_t *l, const char *fmt, ...) {
    char b[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    ui_set_text(l, b);
}

lv_obj_t *ui_box(lv_obj_t *parent) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

lv_obj_t *ui_button(lv_obj_t *parent, const char *text, int w, int h, lv_color_t bg, lv_color_t fg) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *l = ui_label(b, F20, fg, text);
    lv_obj_center(l);
    return b;
}

void ui_fmt_duration(char *buf, size_t n, uint32_t s) {
    if (s < 60) snprintf(buf, n, "%u s", (unsigned)s);
    else if (s < 3600) snprintf(buf, n, "%u min", (unsigned)(s / 60));
    else snprintf(buf, n, "%u t %02u min", (unsigned)(s / 3600), (unsigned)(s / 60 % 60));
}

void ui_fmt_clock(char *buf, size_t n, uint64_t wall_ns) {
    time_t t = (time_t)(wall_ns / 1000000000ULL);
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(buf, n, "%d.%02d", tm.tm_hour, tm.tm_min);
}

static bool same_day(const struct tm *a, const struct tm *b) {
    return a->tm_year == b->tm_year && a->tm_yday == b->tm_yday;
}

void ui_fmt_day(char *buf, size_t n, time_t t) {
    static const char *const WD[7] = {"su", "ma", "ti", "ke", "to", "pe", "la"};
    struct tm tm;
    localtime_r(&t, &tm);
    uint64_t wall = plat_wall_ns();
    if (wall) {
        time_t now = (time_t)(wall / 1000000000ULL);
        struct tm d;
        localtime_r(&now, &d);
        bool today = same_day(&d, &tm);
        d.tm_mday -= 1;   /* noon yesterday: safe across daylight saving changes */
        d.tm_hour = 12;
        d.tm_isdst = -1;
        mktime(&d);
        if (today || same_day(&d, &tm)) {
            snprintf(buf, n, "%s %d.%02d", today ? "Tänään" : "Eilen", tm.tm_hour, tm.tm_min);
            return;
        }
    }
    snprintf(buf, n, "%s %d.%d. %d.%02d", WD[tm.tm_wday % 7], tm.tm_mday, tm.tm_mon + 1, tm.tm_hour, tm.tm_min);
}

/* ---------- lists ---------- */

lv_obj_t *ui_list_title(lv_obj_t *scroller, const char *text) {
    lv_obj_t *t = ui_label(scroller, F24, T.dim, text);
    lv_obj_set_height(t, LIST_TITLE_H);
    /* the flex row gap and this margin together put the first row at LIST_FIRST_ROW */
    int gap = lv_obj_get_style_pad_row(scroller, 0);
    lv_obj_set_style_margin_bottom(t, LIST_FIRST_ROW - LIST_TITLE_TOP - LIST_TITLE_H - gap, 0);
    return t;
}

/* Scroll position on the right edge: radius 224, 4 px, 70 degrees around 3 o'clock. The
 * track is faint, the part of the list on screen dim. Shown while scrolling, gone 1 s
 * later (fading in OH_MS_CHANGE); never when the whole list fits. */
#define SA_SPAN 70
#define SA_MIN 8                /* shortest thumb, degrees */

typedef struct {
    lv_obj_t *arc;
    lv_timer_t *hide;
} scroll_arc_t;

static void sa_opa_cb(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }

static void sa_hide_cb(lv_timer_t *t) {
    scroll_arc_t *sa = lv_timer_get_user_data(t);
    lv_timer_pause(t);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, sa->arc);
    lv_anim_set_exec_cb(&a, sa_opa_cb);
    lv_anim_set_values(&a, lv_obj_get_style_opa(sa->arc, 0), LV_OPA_TRANSP);
    lv_anim_set_duration(&a, OH_MS_CHANGE);
    lv_anim_start(&a);
}

static void sa_event(lv_event_t *e) {
    scroll_arc_t *sa = lv_event_get_user_data(e);
    lv_obj_t *s = lv_event_get_target(e);
    if (lv_event_get_code(e) == LV_EVENT_DELETE) {
        lv_timer_delete(sa->hide);
        lv_free(sa);   /* the arc goes with the tile */
        return;
    }
    int32_t top = lv_obj_get_scroll_top(s), bottom = lv_obj_get_scroll_bottom(s);
    int32_t view = lv_obj_get_height(s);
    if (top < 0) top = 0;
    if (bottom < 0) bottom = 0;
    if (top + bottom <= 0) return;   /* everything fits */
    int32_t content = view + top + bottom;
    int len = SA_SPAN * view / content;
    if (len < SA_MIN) len = SA_MIN;
    int start = -SA_SPAN / 2 + (SA_SPAN - len) * top / (top + bottom);
    lv_arc_set_angles(sa->arc, (start + 360) % 360, (start + len + 360) % 360);
    lv_anim_delete(sa->arc, sa_opa_cb);
    lv_obj_set_style_opa(sa->arc, LV_OPA_COVER, 0);
    lv_timer_reset(sa->hide);
    lv_timer_resume(sa->hide);
}

void ui_scroll_arc(lv_obj_t *scroller) {
    scroll_arc_t *sa = lv_malloc_zeroed(sizeof *sa);
    lv_obj_t *a = lv_arc_create(lv_obj_get_parent(scroller));   /* fixed, not scrolled */
    lv_obj_remove_style_all(a);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(a, 448, 448);
    lv_obj_center(a);
    lv_arc_set_bg_angles(a, 360 - SA_SPAN / 2, SA_SPAN / 2);
    lv_obj_set_style_arc_width(a, 4, 0);
    lv_obj_set_style_arc_color(a, T.faint, 0);
    lv_obj_set_style_arc_rounded(a, true, 0);
    lv_obj_set_style_arc_width(a, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, T.dim, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
    lv_obj_set_style_opa(a, LV_OPA_TRANSP, 0);
    sa->arc = a;
    sa->hide = lv_timer_create(sa_hide_cb, 1000, sa);
    lv_timer_pause(sa->hide);
    lv_obj_add_event_cb(scroller, sa_event, LV_EVENT_SCROLL, sa);
    lv_obj_add_event_cb(scroller, sa_event, LV_EVENT_DELETE, sa);
}

/* ---------- battery icon ---------- */

#define BAT_W 26        /* outline; with the 1 px gap and 3 px nub the icon is 30 x 17 */
#define BAT_H 17
#define BAT_FILL_W 18   /* inside the 2 px outline and a 2 px gap */

/* The USB bolt: a filled 8 x 11 shape centred on the body (13; 8.5), drawn as four
 * triangles. A font glyph sat too high: its line is taller than the 13 px inside.
 * Corners from the design (body coordinates): (14.5; 3) (9; 9.5) (12.5; 9.5)
 * (11.5; 14) (17; 7.5) (13.5; 7.5); half pixels rounded up in x and y alike. */
static void bolt_draw(lv_event_t *e) {
    lv_obj_t *body = lv_event_get_target(e);
    if (!lv_obj_get_user_data(body)) return;
    lv_area_t a;
    lv_obj_get_coords(body, &a);
    static const int16_t P[6][2] = {{15, 3}, {9, 10}, {13, 10}, {12, 14}, {17, 8}, {14, 8}};
    static const uint8_t TRI[4][3] = {{0, 1, 2}, {0, 2, 5}, {2, 3, 5}, {3, 4, 5}};
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_obj_get_style_border_color(body, 0);
    d.opa = LV_OPA_COVER;
    for (int t = 0; t < 4; t++) {
        for (int k = 0; k < 3; k++) {
            d.p[k].x = a.x1 + P[TRI[t][k]][0];
            d.p[k].y = a.y1 + P[TRI[t][k]][1];
        }
        lv_draw_triangle(lv_event_get_layer(e), &d);
    }
}

lv_obj_t *ui_battery_icon(lv_obj_t *parent, lv_color_t c) {
    lv_obj_t *icon = ui_box(parent);
    lv_obj_set_size(icon, BAT_W + 4, BAT_H);   /* 30 x 17 */
    lv_obj_remove_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *body = ui_box(icon);   /* child 0 */
    lv_obj_set_size(body, BAT_W, BAT_H);
    lv_obj_set_style_border_width(body, 2, 0);
    lv_obj_set_style_border_color(body, c, 0);
    lv_obj_set_style_radius(body, 4, 0);
    lv_obj_t *nub = ui_box(icon);    /* child 1 */
    lv_obj_set_size(nub, 3, 7);
    lv_obj_set_pos(nub, BAT_W + 1, (BAT_H - 7) / 2);
    lv_obj_set_style_bg_color(nub, c, 0);
    lv_obj_set_style_bg_opa(nub, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(nub, 1, 0);
    lv_obj_t *fill = ui_box(body);   /* body child 0 */
    lv_obj_set_pos(fill, 2, 2);
    lv_obj_set_height(fill, BAT_H - 8);
    lv_obj_set_style_bg_color(fill, c, 0);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(fill, 1, 0);
    lv_obj_add_event_cb(body, bolt_draw, LV_EVENT_DRAW_MAIN_END, NULL);
    return icon;
}

void ui_battery_icon_color(lv_obj_t *icon, lv_color_t c) {
    lv_obj_t *body = lv_obj_get_child(icon, 0), *nub = lv_obj_get_child(icon, 1);
    if (lv_color_eq(lv_obj_get_style_border_color(body, 0), c)) return;
    lv_obj_set_style_border_color(body, c, 0);
    lv_obj_set_style_bg_color(nub, c, 0);
    lv_obj_set_style_bg_color(lv_obj_get_child(body, 0), c, 0);
}

void ui_battery_icon_set(lv_obj_t *icon, int pct, bool usb) {
    lv_obj_t *body = lv_obj_get_child(icon, 0);
    lv_obj_t *fill = lv_obj_get_child(body, 0);
    pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    int w = BAT_FILL_W * pct / 100;
    if (lv_obj_get_width(fill) != (w < 2 ? 2 : w)) lv_obj_set_width(fill, w < 2 ? 2 : w);
    if (usb != (lv_obj_get_user_data(body) != NULL)) {   /* bolt instead of the fill */
        lv_obj_set_user_data(body, usb ? (void *)1 : NULL);
        if (usb) lv_obj_add_flag(fill, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(fill, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(body);
    }
}

/* ---------- hold-to-confirm ring ---------- */

typedef struct {
    lv_obj_t *arc, *btn;
    uint32_t hold_ms;
    void (*done)(void *);
    void *user;
    bool fired;
    void (*follow)(int32_t v, void *u);   /* optional: something else that shows the hold */
    void *follow_user;
} hold_t;

static void mirror_set(hold_t *h, int32_t v) {
    if (h && h->follow) h->follow(v, h->follow_user);
}

static void hold_anim_cb(void *arc, int32_t v) {
    lv_arc_set_value(arc, v);
    mirror_set(lv_obj_get_user_data(arc), v);
}

static void hold_done_cb(lv_anim_t *a) {
    hold_t *h = lv_anim_get_user_data(a);
    if (h->fired) return;
    h->fired = true;
    if (h->done) h->done(h->user);
}

static void hold_event(lv_event_t *e) {
    hold_t *h = lv_event_get_user_data(e);
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) {
        h->fired = false;
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, h->arc);
        lv_anim_set_exec_cb(&a, hold_anim_cb);
        lv_anim_set_values(&a, lv_arc_get_value(h->arc), 1000);
        lv_anim_set_duration(&a, h->hold_ms * (1000 - lv_arc_get_value(h->arc)) / 1000);
        lv_anim_set_user_data(&a, h);
        lv_anim_set_completed_cb(&a, hold_done_cb);
        lv_anim_start(&a);
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        if (h->fired) return;
        /* let go early: the ring drains back from where it was, slowing down at the end */
        lv_anim_delete(h->arc, hold_anim_cb);
        int32_t v = lv_arc_get_value(h->arc);
        if (v <= 0) return;
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, h->arc);
        lv_anim_set_exec_cb(&a, hold_anim_cb);
        lv_anim_set_values(&a, v, 0);
        lv_anim_set_duration(&a, OH_MS_DRAIN_MIN + (OH_MS_DRAIN_MAX - OH_MS_DRAIN_MIN) * v / 1000);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
    } else if (c == LV_EVENT_DELETE) {
        lv_anim_delete(h->arc, hold_anim_cb);
        lv_free(h);
    }
}

lv_obj_t *ui_hold_ring(lv_obj_t *parent, int size, const char *symbol, lv_color_t color, lv_color_t bg,
                       uint32_t hold_ms, void (*done_cb)(void *user), void *user) {
    hold_t *h = lv_malloc_zeroed(sizeof *h);
    h->hold_ms = hold_ms;
    h->done = done_cb;
    h->user = user;

    lv_obj_t *arc = lv_arc_create(parent);
    h->arc = arc;
    lv_obj_set_size(arc, size, size);
    lv_arc_set_rotation(arc, 270);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_range(arc, 0, 1000);
    lv_arc_set_value(arc, 0);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(arc, 3, 0);   /* thin: crisp on OLED */
    lv_obj_set_style_arc_width(arc, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, T.faint, 0);
    lv_obj_set_style_arc_color(arc, color, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);

    int inner = size - 36;
    lv_obj_t *b = lv_button_create(arc);
    h->btn = b;
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, inner, inner);
    lv_obj_center(b);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_t *l = ui_label(b, inner > 110 ? F32 : F24, color, symbol);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, hold_event, LV_EVENT_ALL, h);
    lv_obj_set_user_data(arc, h);
    return arc;
}

void ui_hold_ring_reset(lv_obj_t *ring) {
    hold_t *h = lv_obj_get_user_data(ring);
    if (!h) return;
    lv_anim_delete(h->arc, hold_anim_cb);
    lv_arc_set_value(h->arc, 0);
    mirror_set(h, 0);
    h->fired = false;
}

void ui_hold_ring_follow(lv_obj_t *ring, void (*cb)(int32_t v, void *user), void *user) {
    hold_t *h = lv_obj_get_user_data(ring);
    if (!h) return;
    h->follow = cb;
    h->follow_user = user;
    mirror_set(h, lv_arc_get_value(ring));
}
