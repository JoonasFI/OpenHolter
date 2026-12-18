/* Toast and full-screen sheets on lv_layer_top().
 *
 * Layer order on lv_layer_top() (built by ui.c in this order on every rebuild):
 *   host (sheets, one at a time) < toast (big centred text on an 80 % mask) < lock overlay (ui_lock.c)
 * A sheet is created on demand as a child of host and deleted on close, so no
 * pointers into it survive a close or a theme rebuild. */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "platform.h"
#include "recorder.h"
#include "session_store.h"
#include "ui_int.h"

typedef enum {
    SHEET_NONE = 0,
    SHEET_STOP,
    SHEET_SYMPTOM,
    SHEET_SUMMARY,
    SHEET_WARNINGS,
    SHEET_SESSION,
    SHEET_PICKER,
    SHEET_USB,
    SHEET_BATTERY,
    SHEET_BATTERY_NOTE,
    SHEET_TIME,
    SHEET_POWER_OFF,
} sheet_kind_t;

static lv_obj_t *host, *sheet, *toast_box, *toast_lbl;
static lv_timer_t *sheet_timer;   /* owned by the open sheet, deleted on close */
static sheet_kind_t kind;

/* per-sheet widgets (valid only while that sheet is open) */
static lv_obj_t *w_label, *w_label2;

/* picker state */
static int *pk_value;
static int pk_min, pk_max, pk_step;
static void (*pk_on_change)(void);

/* session sheet state */
static char sess_id[24];

#define SESS_MAX 64
static session_info_t sess_buf[SESS_MAX];   /* static: too big for the LVGL task stack */

/* ---------- small helpers ---------- */

static lv_obj_t *at(lv_obj_t *o, int x, int y) {
    lv_obj_align(o, LV_ALIGN_CENTER, x, y);
    return o;
}

static lv_obj_t *text_at(const lv_font_t *f, lv_color_t c, const char *txt, int y) {
    lv_obj_t *l = ui_label(sheet, f, c, txt);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return at(l, 0, y);
}

static lv_obj_t *wrap_at(const lv_font_t *f, lv_color_t c, const char *txt, int w, int y) {
    lv_obj_t *l = text_at(f, c, txt, y);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, w);
    return l;
}

static lv_obj_t *button_at(const char *txt, int w, int y, lv_color_t bg, lv_color_t fg, lv_event_cb_t cb) {
    lv_obj_t *b = ui_button(sheet, txt, w, 64, bg, fg);
    at(b, 0, y);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

static void close_event(lv_event_t *e) { ui_sheet_close(); }

static void plural(char *b, size_t n, int count, const char *one, const char *many, const char *none) {
    if (count <= 0) snprintf(b, n, "%s", none);
    else snprintf(b, n, "%d %s", count, count == 1 ? one : many);
}

/* marks, not symptoms: unmarked ones may have happened */
static void fmt_marks(char *b, size_t n, int count) { plural(b, n, count, "merkintä", "merkintää", "ei merkintöjä"); }

/* ---------- dip transitions ----------
 * A closing sheet stays on screen ("dying") until the dip to black reaches its darkest
 * point; a new sheet is built hidden and revealed at that point. */
#define DYING_MAX 4
static lv_obj_t *dying[DYING_MAX];
static int n_dying;

static void dip_swap(void *unused) {
    (void)unused;
    for (int i = 0; i < n_dying; i++)
        if (dying[i]) lv_obj_delete(dying[i]);
    n_dying = 0;
    if (sheet) lv_obj_remove_flag(sheet, LV_OBJ_FLAG_HIDDEN);
}

/* Vertical centring: after a sheet is built, its content as a whole is moved so its
 * bounding box sits in the middle of the glass. Builders place items relative to each
 * other; this fixes the group's position, so every sheet is centred the same way.
 * Runs as an async call: after the builder returns, before the sheet is first shown
 * (sheets stay hidden until the dip reaches black). */
/* Sheets with a button pair keep the pair on one fixed row, so the buttons sit in the
 * same place in every such view; the text above is bottom-aligned a fixed gap over it. */
#define PAIR_Y 56      /* centre of the button row, from the middle of the glass */
#define PAIR_GAP 26    /* text bottom to button top (as in the design prototype) */
static lv_obj_t *pair_l, *pair_r;   /* pair_r alone: a single button on the same row */
#define SHEET_FIXED LV_OBJ_FLAG_USER_1   /* sheet_center leaves this child where it is */

static void sheet_center(void *target) {
    if (!sheet || target != sheet) return;   /* closed or replaced meanwhile */
    lv_obj_update_layout(sheet);
    int32_t top = INT32_MAX, bot = INT32_MIN;
    uint32_t n = lv_obj_get_child_count(sheet);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_get_child(sheet, i);
        if (lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN) || lv_obj_has_flag(c, SHEET_FIXED) || c == pair_l || c == pair_r) continue;
        lv_area_t a;
        lv_obj_get_coords(c, &a);
        if (a.y1 < top) top = a.y1;
        if (a.y2 > bot) bot = a.y2;
    }
    if (top > bot) return;
    lv_area_t sa;
    lv_obj_get_coords(sheet, &sa);
    int32_t dy;
    if (pair_r) {
        if (pair_l) lv_obj_set_y(pair_l, PAIR_Y);
        lv_obj_set_y(pair_r, PAIR_Y);
        dy = (sa.y1 + SCR / 2 + PAIR_Y - lv_obj_get_height(pair_r) / 2 - PAIR_GAP) - (bot + 1);
    } else {
        dy = (sa.y1 + SCR / 2) - (top + bot + 1) / 2;
    }
    if (!dy) return;
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_get_child(sheet, i);
        if (c == pair_l || c == pair_r || lv_obj_has_flag(c, SHEET_FIXED)) continue;
        lv_obj_set_y(c, lv_obj_get_y_aligned(c) + dy);
    }
}

static lv_obj_t *sheet_new(sheet_kind_t k) {
    ui_sheet_close();
    if (!host) return NULL;
    sheet = ui_box(host);
    lv_obj_add_flag(sheet, LV_OBJ_FLAG_HIDDEN);   /* revealed by the dip */
    pair_l = pair_r = NULL;
    lv_async_call(sheet_center, sheet);
    ui_dip(dip_swap, NULL);
    lv_obj_set_size(sheet, SCR, SCR);
    lv_obj_set_style_bg_color(sheet, T.bg, 0);
    lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
    if (ui_scene_full()) {   /* the full scene behind the sheet, as bright as the one below */
        lv_obj_set_style_bg_image_src(sheet, ui_scene_full(), 0);
        lv_obj_set_style_bg_image_opa(sheet, ui_scene_opa(), 0);
    }
    lv_obj_add_flag(sheet, LV_OBJ_FLAG_CLICKABLE);   /* eats touches meant for the tiles below */
    kind = k;
    w_label = w_label2 = NULL;
    return sheet;
}

/* ---------- toast ---------- */

/* A notice: large text in the middle of the screen over an 80 % black mask.
 * Mask and text fade together by animating bg_opa and text_opa (plain blends,
 * no layer buffer). In 150 ms, visible 1.5 s, out 300 ms. */
#define TOAST_MASK_OPA 204

static void toast_set(void *o, int32_t v) {
    lv_obj_set_style_bg_opa(o, (lv_opa_t)(v * TOAST_MASK_OPA / 255), 0);
    lv_obj_set_style_text_opa(toast_lbl, (lv_opa_t)v, 0);
}
/* separate callbacks so the fade-in and the delayed fade-out can both be queued */
static void toast_in_cb(void *o, int32_t v) { toast_set(o, v); }
static void toast_out_cb(void *o, int32_t v) { toast_set(o, v); }
static void toast_done_cb(lv_anim_t *a) { lv_obj_add_flag(a->var, LV_OBJ_FLAG_HIDDEN); }

static char toast_later[96];

static void toast_mid(void *unused) {
    (void)unused;
    ui_toast(toast_later);
}

void ui_toast(const char *text) {
    if (!toast_box) return;
    if (ui_dip_closing()) {
        /* a sheet is closing: show the notice when the screen is dark, so it comes up
         * with the view below instead of showing, dimming and showing again */
        if (text != toast_later) snprintf(toast_later, sizeof toast_later, "%s", text);
        ui_dip(toast_mid, NULL);
        return;
    }
    ui_set_text(toast_lbl, text);
    bool shown = !lv_obj_has_flag(toast_box, LV_OBJ_FLAG_HIDDEN);
    lv_anim_delete(toast_box, toast_in_cb);
    lv_anim_delete(toast_box, toast_out_cb);
    lv_obj_remove_flag(toast_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(toast_box);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, toast_box);
    if (!shown) {
        toast_set(toast_box, 0);
        lv_anim_set_exec_cb(&a, toast_in_cb);
        lv_anim_set_values(&a, 0, 255);
        lv_anim_set_duration(&a, 150);
        lv_anim_start(&a);
    } else {
        toast_set(toast_box, 255);   /* a new notice while one shows: just swap the text */
    }
    lv_anim_init(&a);
    lv_anim_set_var(&a, toast_box);
    lv_anim_set_exec_cb(&a, toast_out_cb);
    lv_anim_set_values(&a, 255, 0);
    lv_anim_set_delay(&a, 1650);
    lv_anim_set_duration(&a, 300);
    lv_anim_set_early_apply(&a, false);
    lv_anim_set_completed_cb(&a, toast_done_cb);
    lv_anim_start(&a);
}

/* ---------- build / open / close ---------- */

void ui_sheets_build(void) {
    /* lv_layer_top() was just cleaned: everything we pointed to is gone */
    sheet = NULL;
    sheet_timer = NULL;   /* deleted by ui_sheet_close() before the clean */
    n_dying = 0;          /* the clean deleted them too */
    kind = SHEET_NONE;
    w_label = w_label2 = NULL;

    host = ui_box(lv_layer_top());
    lv_obj_set_size(host, SCR, SCR);
    lv_obj_remove_flag(host, LV_OBJ_FLAG_CLICKABLE);   /* empty host lets touches through */

    toast_box = ui_box(lv_layer_top());
    lv_obj_set_size(toast_box, SCR, SCR);
    lv_obj_set_style_bg_color(toast_box, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(toast_box, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(toast_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(toast_box, LV_OBJ_FLAG_HIDDEN);
    toast_lbl = ui_label(toast_box, F32, T.text, "");
    lv_obj_set_width(toast_lbl, 320);   /* wraps long notices inside the round glass */
    lv_obj_set_style_text_align(toast_lbl, LV_TEXT_ALIGN_CENTER, 0);
    /* LVGL centres the line box; lower-case text sits ~3 px low in it at F32, so lift it
     * to the eye's centre (measured in the simulator) */
    lv_obj_align(toast_lbl, LV_ALIGN_CENTER, 0, -3);
    lv_label_set_long_mode(toast_lbl, LV_LABEL_LONG_MODE_WRAP);
}

bool ui_sheet_open(void) { return sheet != NULL; }

void ui_sheet_close(void) {
    if (sheet_timer) {
        lv_timer_delete(sheet_timer);
        sheet_timer = NULL;
    }
    if (sheet) {
        lv_obj_t *s = sheet;
        sheet = NULL;
        w_label = w_label2 = NULL;
        if (n_dying < DYING_MAX) {
            /* keep it visible (but inert) until the screen is black, then delete */
            lv_obj_remove_flag(s, LV_OBJ_FLAG_CLICKABLE);
            dying[n_dying++] = s;
            ui_dip(dip_swap, NULL);
        } else {
            lv_obj_delete(s);
        }
    }
    kind = SHEET_NONE;
}

/* Buttons on the fixed row. Only one of a pair is coloured: the accent for "go", red
 * for stopping and deleting. The way out is always neutral. */
typedef enum { B_NEUTRAL, B_ACCENT, B_DANGER } btn_style_t;

static lv_obj_t *row_button(const char *txt, btn_style_t st, int x, lv_event_cb_t cb) {
    lv_color_t bg = st == B_ACCENT ? T.accent : st == B_DANGER ? T.danger : T.panel_hi;
    lv_color_t fg = st == B_ACCENT ? T.on_accent : st == B_DANGER ? T.on_danger : T.text;
    lv_obj_t *b = ui_button(sheet, txt, 150, 76, bg, fg);
    lv_obj_set_style_text_font(lv_obj_get_child(b, 0), F24, 0);
    at(b, x, PAIR_Y);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

static void pair_buttons(const char *l, btn_style_t st, lv_event_cb_t lcb, const char *r, lv_event_cb_t rcb) {
    pair_l = row_button(l, st, -83, lcb);
    pair_r = row_button(r, B_NEUTRAL, 83, rcb);
}

/* ---------- stop ---------- */

static void stop_update(void) {
    if (!w_label) return;
    rec_summary_t s = app_summary();
    char d[32], sy[32];
    ui_fmt_duration(d, sizeof d, s.secs);
    fmt_marks(sy, sizeof sy, s.symptoms);
    ui_set_textf(w_label, "%s · %s", d, sy);
}

static void stop_timer_cb(lv_timer_t *t) {
    if (!recorder_active()) {   /* stopped elsewhere (storage full): summary follows */
        ui_sheet_close();
        return;
    }
    stop_update();
}

static void stop_done(void *user) {
    ui_sheet_close();
    app_record_stop("user");   /* ui.c picks up the stop event and opens the summary */
}

static void stop_yes_event(lv_event_t *e) { stop_done(NULL); }

void ui_sheet_stop(void) {
    if (!recorder_active()) {
        ui_toast("Tallennus ei ole käynnissä");
        return;
    }
    if (!sheet_new(SHEET_STOP)) return;
    text_at(F32, T.text, "Lopeta tallennus?", -62);
    w_label = text_at(F20, T.dim, "", -22);
    stop_update();

    /* Reaching this sheet already takes a deliberate hold on the status line,
     * so a tap on Kyllä is enough. */
    pair_buttons("Kyllä", B_DANGER, stop_yes_event, "Ei", close_event);
    sheet_timer = lv_timer_create(stop_timer_cb, 1000, NULL);
}

/* ---------- symptom ---------- */

/* The 5 s running out, or a tap outside Peru: the mark stays. The animation can still
 * finish while the sheet fades out after Peru, hence the check. */
static void symptom_keep(void) {
    if (kind != SHEET_SYMPTOM) return;
    ui_sheet_close();
    ui_toast("Merkintä tallennettu");
}
static void symptom_timeout_cb(lv_anim_t *a) { symptom_keep(); }
static void symptom_tap_event(lv_event_t *e) { symptom_keep(); }
static void ring_value_cb(void *o, int32_t v) { lv_arc_set_value(o, v); }

static void symptom_undo_event(lv_event_t *e) {
    bool ok = app_undo_symptom();
    ui_sheet_close();
    ui_toast(ok ? "Merkintä peruttu" : "Ei voi enää perua");
}

void ui_sheet_symptom(int ordinal) {
    if (!sheet_new(SHEET_SYMPTOM)) return;

    (void)ordinal;
    lv_obj_add_event_cb(sheet, symptom_tap_event, LV_EVENT_CLICKED, NULL);

    /* the time of the mark is what the user may want to note */
    char clk[16] = "";
    uint64_t now = plat_wall_ns();
    if (now && plat_clock_valid()) ui_fmt_clock(clk, sizeof clk, now);   /* a guessed time is no use here */
    if (clk[0]) {
        text_at(F24, T.dim, "Oire", -96);
        text_at(N64, T.text, clk, -44);
    } else {
        text_at(F32, T.text, "Oire merkitty", -44);
    }
    pair_r = row_button("Peru", B_NEUTRAL, 0, symptom_undo_event);

    /* time left to undo: a thin ring on the rim runs out in 5 s */
    lv_obj_t *r = lv_arc_create(sheet);
    lv_obj_remove_style_all(r);
    lv_obj_add_flag(r, SHEET_FIXED);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(r, 452, 452);
    lv_obj_center(r);
    lv_arc_set_rotation(r, 270);
    lv_arc_set_bg_angles(r, 0, 360);
    lv_arc_set_mode(r, LV_ARC_MODE_REVERSE);   /* anchored at 12 o'clock, the tail runs clockwise into it */
    lv_arc_set_range(r, 0, 1000);
    lv_obj_set_style_arc_width(r, 6, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(r, T.symptom, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(r, true, LV_PART_INDICATOR);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, r);
    lv_anim_set_exec_cb(&a, ring_value_cb);
    lv_anim_set_values(&a, 1000, 0);
    lv_anim_set_duration(&a, 5000);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, symptom_timeout_cb);
    lv_anim_start(&a);
}

/* ---------- summary ---------- */

void ui_sheet_summary(const rec_summary_t *s) {
    if (!s || !sheet_new(SHEET_SUMMARY)) return;
    char b[64], d[32];

    if (s->storage_full) wrap_at(F24, T.warn, "Muisti täynnä, tallennus päättyi", 280, -96);
    else text_at(F24, T.dim, "Tallennettu", -84);

    ui_fmt_duration(d, sizeof d, s->secs);
    text_at(N64, T.text, d, -30);

    fmt_marks(d, sizeof d, s->symptoms);
    if (s->hr_mean > 0) snprintf(b, sizeof b, "Keskisyke %d · %s", s->hr_mean, d);
    else snprintf(b, sizeof b, "Ei sykettä · %s", d);
    text_at(F20, T.dim, b, 24);

    if (s->gaps > 0) {   /* good news stays silent */
        ui_fmt_duration(d, sizeof d, s->gap_secs);
        snprintf(b, sizeof b, "%d %s · %s", s->gaps, s->gaps == 1 ? "katko" : "katkoa", d);
        text_at(F20, T.warn, b, 54);
    }

    button_at("OK", 150, 134, T.panel_hi, T.text, close_event);
}

/* ---------- warnings before a manual start ---------- */

static void warn_start_event(lv_event_t *e) {
    ui_sheet_close();
    if (!app_record_start(true)) ui_toast("Tallennus ei alkanut");
}

void ui_sheet_warnings(const char *lines) {
    if (!sheet_new(SHEET_WARNINGS)) return;
    text_at(F24, T.text, "Ennen aloitusta", -106);

    lv_obj_t *list = ui_box(sheet);
    lv_obj_set_size(list, 330, LV_SIZE_CONTENT);   /* hugs the lines, so the gap to the buttons is real */
    lv_obj_set_style_max_height(list, 170, 0);
    at(list, 0, -30);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(list, 8, 0);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);   /* in case the lines do not fit */
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    char buf[512];
    snprintf(buf, sizeof buf, "%s", lines ? lines : "");
    char *p = buf;
    while (p && *p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = 0;
        if (*p) {
            lv_obj_t *row = ui_box(list);
            lv_obj_set_size(row, 330, LV_SIZE_CONTENT);
            lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
            lv_obj_set_style_pad_column(row, 10, 0);
            ui_label(row, F20, T.warn, LV_SYMBOL_WARNING);
            lv_obj_t *l = ui_label(row, F20, T.text, p);
            lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_width(l, 286);
        }
        p = nl ? nl + 1 : NULL;
    }

    pair_buttons("Aloita", B_ACCENT, warn_start_event, "Peru", close_event);
}

/* ---------- session details ---------- */

static const session_info_t *session_find(const char *id, int *count) {
    int n = session_list(sess_buf, SESS_MAX);
    if (count) *count = n;
    for (int i = 0; i < n; i++)
        if (!strcmp(sess_buf[i].id, id)) return &sess_buf[i];
    return NULL;
}

/* the id is the local start time: "2026-12-07_231012" */
static void fmt_session_date(char *b, size_t n, const char *id) {
    struct tm tm = {0};
    if (sscanf(id, "%4d-%2d-%2d_%2d%2d%2d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min,
               &tm.tm_sec) != 6) {
        snprintf(b, n, "%s", id);
        return;
    }
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    tm.tm_isdst = -1;
    ui_fmt_day(b, n, mktime(&tm));
}

/* Deleting the files and re-reading the list take a moment on the flash: answer the
 * tap at once (sheet closes, row goes, notice shows) and do the work once the notice
 * has faded in. Only a failure changes the notice. */
static char del_id[24];

static void delete_work_cb(lv_timer_t *t) {
    session_delete_result_t r = session_delete(del_id);
    if (r == SESSION_DELETE_RECORDING) ui_toast("Lopeta tallennus ensin");
    else if (r != SESSION_DELETE_OK) ui_toast("Poisto epäonnistui");
    ui_list_refresh(true);
}

static void session_delete_now(void) {
    snprintf(del_id, sizeof del_id, "%s", sess_id);
    ui_sheet_close();
    if (recorder_active() && !strcmp(recorder_session_id(), del_id)) {
        ui_toast("Lopeta tallennus ensin");
        return;
    }
    ui_list_hide(del_id);
    ui_toast("Tallenne poistettu");   /* shown when the dip is dark */
    /* the work blocks the UI for a moment: do it once the dip (110 + 180 ms) and the
     * notice's fade-in are over, so neither stutters */
    lv_timer_t *t = lv_timer_create(delete_work_cb, 420, NULL);
    lv_timer_set_repeat_count(t, 1);
}

static void delete_yes_event(lv_event_t *e) { session_delete_now(); }

static void delete_no_event(lv_event_t *e) {
    char id[24];
    snprintf(id, sizeof id, "%s", sess_id);
    ui_sheet_session(id);   /* back to the details */
}

/* "Oletko varma?" with Kyllä / Peru (Peru goes back to the details) */
static void delete_confirm_event(lv_event_t *e);

void ui_sheet_delete_confirm(void) {
    /* just the question: the details sheet right before it showed what is deleted */
    if (!sheet_new(SHEET_SESSION)) return;
    text_at(F32, T.text, "Oletko varma?", -30);
    pair_buttons("Kyllä", B_DANGER, delete_yes_event, "Peru", delete_no_event);
}

static void delete_confirm_event(lv_event_t *e) { ui_sheet_delete_confirm(); }

static void session_stop_event(lv_event_t *e) { ui_sheet_stop(); }


void ui_sheet_session(const char *id) {
    if (!id) return;
    const session_info_t *s = session_find(id, NULL);
    if (!s) {
        ui_toast("Tallennetta ei löytynyt");
        return;
    }
    session_info_t x = *s;
    if (!sheet_new(SHEET_SESSION)) return;
    snprintf(sess_id, sizeof sess_id, "%s", x.id);

    /* Three lines at most: when, how long / how many marks, and one line that only
     * appears when the recording is not yet in OpenHolter (good news stays silent). */
    char b[96], d[32], m[32];
    fmt_session_date(b, sizeof b, x.id);
    text_at(F24, T.dim, b, -96);
    ui_fmt_duration(d, sizeof d, x.secs > 0 ? (uint32_t)x.secs : 0);
    fmt_marks(m, sizeof m, x.symptoms);
    snprintf(b, sizeof b, "%s · %s", d, m);
    text_at(F24, T.text, b, -58);   /* F24: "12 t 5 min · 12 merkintää" still fits */

    if (x.live) {
        text_at(F20, T.rec, "Tallennus käynnissä", -18);
        pair_buttons("Lopeta", B_DANGER, session_stop_event, "Takaisin", close_event);
        return;
    }

    /* gaps are left to OpenHolter's analysis: nothing to do about them here. Only the
     * transfer state matters on the watch: it says whether deleting loses data. */
    if (!x.transferred) text_at(F20, T.warn, x.demo ? "Demo · ei siirretty" : "Ei siirretty", -18);
    else if (x.demo) text_at(F20, T.dim, "Demo", -18);

    pair_buttons("Poista", B_DANGER, delete_confirm_event, "Takaisin", close_event);
}

bool ui_debug_delete_newest(bool confirm) {
    int n = session_list(sess_buf, SESS_MAX);
    const char *id = NULL;
    char idc[24];
    for (int i = 0; i < n; i++) {
        if (!sess_buf[i].live) {
            snprintf(idc, sizeof idc, "%s", sess_buf[i].id);
            id = idc;
            break;
        }
    }
    if (!id) return false;
    ui_sheet_session(id);
    if (kind != SHEET_SESSION) return false;
    if (confirm) session_delete_now();
    return true;
}

/* ---------- picker ---------- */

static void picker_show(void) {
    if (w_label && pk_value) ui_set_textf(w_label, "%d", *pk_value);
}

static void picker_step_event(lv_event_t *e) {
    if (!pk_value) return;
    int dir = (int)(intptr_t)lv_event_get_user_data(e);
    int v = *pk_value + dir * pk_step;
    if (v < pk_min) v = pk_min;
    if (v > pk_max) v = pk_max;
    *pk_value = v;
    picker_show();
}

static void picker_done_event(lv_event_t *e) {
    void (*cb)(void) = pk_on_change;
    settings_save();
    ui_sheet_close();
    pk_value = NULL;
    if (cb) cb();
}

static lv_obj_t *round_button(const char *sym, int x, int y, int dir) {
    lv_obj_t *b = ui_button(sheet, sym, 72, 72, T.panel_hi, T.text);
    lv_obj_set_style_text_font(lv_obj_get_child(b, 0), F32, 0);
    at(b, x, y);
    lv_obj_add_event_cb(b, picker_step_event, LV_EVENT_PRESSED, (void *)(intptr_t)dir);
    lv_obj_add_event_cb(b, picker_step_event, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)dir);
    return b;
}

void ui_sheet_picker(const char *title, int *value, int min, int max, int step, const char *unit,
                     void (*on_change)(void)) {
    if (!value || !sheet_new(SHEET_PICKER)) return;
    pk_value = value;
    pk_min = min;
    pk_max = max;
    pk_step = step > 0 ? step : 1;
    pk_on_change = on_change;
    if (*value < min) *value = min;
    if (*value > max) *value = max;

    text_at(F24, T.dim, title ? title : "", -130);
    w_label = text_at(N64, T.text, "", -24);
    picker_show();
    if (unit && *unit) text_at(F24, T.dim, unit, 30);

    round_button(LV_SYMBOL_MINUS, -138, -18, -1);
    round_button(LV_SYMBOL_PLUS, 138, -18, +1);

    button_at("Valmis", 160, 128, T.panel_hi, T.text, picker_done_event);
}

/* ---------- USB ---------- */

static void usb_update(void) {
    if (!w_label2) return;
    bool rec = recorder_active();
    if (rec == lv_obj_has_flag(w_label2, LV_OBJ_FLAG_HIDDEN)) {
        if (rec) lv_obj_remove_flag(w_label2, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(w_label2, LV_OBJ_FLAG_HIDDEN);
    }
}

static void usb_timer_cb(lv_timer_t *t) { usb_update(); }

/* ---------- battery empty: say so for 5 s, then switch off ---------- */

static void power_off_cb(lv_timer_t *t) { plat_power_off(); }

/* next boot: the device was likely in a pocket when it switched off */
static void died_close_cb(lv_timer_t *t) {
    if (kind == SHEET_BATTERY_NOTE) ui_sheet_close();
}

void ui_sheet_battery_note(void) {
    if (!g_settings.battery_died || !sheet_new(SHEET_BATTERY_NOTE)) return;
    g_settings.battery_died = false;
    settings_save();
    wrap_at(F24, T.text, "Edellinen tallennus päättyi, koska akku loppui.", 320, -40);
    session_info_t last;   /* only if it is there, closed */
    if (session_list(&last, 1) > 0 && !last.live) text_at(F20, T.dim, "Se löytyy Tallenteista.", 40);
    lv_obj_add_event_cb(sheet, close_event, LV_EVENT_CLICKED, NULL);   /* a tap anywhere */
    sheet_timer = lv_timer_create(died_close_cb, 10000, NULL);
}

void ui_sheet_battery_empty(bool had_recording, bool saved) {
    if (kind == SHEET_BATTERY || !sheet_new(SHEET_BATTERY)) return;
    if (had_recording && !g_settings.battery_died) {   /* say it again at the next boot */
        g_settings.battery_died = true;
        settings_save();
    }
    text_at(F32, T.text, "Akku loppui", -24);
    if (saved) text_at(F20, T.dim, "Tallenne säilyy", 24);
    sheet_timer = lv_timer_create(power_off_cb, 5000, NULL);
}

/* ---------- switch off (settings) ---------- */

/* Own timers, not sheet_timer: the board must go off even if another sheet (USB) opens. */
static void off_failed_cb(lv_timer_t *t) {   /* still running: the PMIC did not cut the power */
    app_power_off_failed();
    if (kind == SHEET_POWER_OFF) ui_sheet_close();
    ui_toast("Sammutus ei onnistunut");
}

static void off_now_cb(lv_timer_t *t) {
    lv_timer_set_repeat_count(lv_timer_create(off_failed_cb, 1500, NULL), 1);
    plat_power_off();
}

static void off_yes_event(lv_event_t *e) {
    if (!plat_storage_available()) {   /* the computer may be writing to the disk */
        ui_sheet_close();
        ui_toast("Poista ensin levy tietokoneelta");
        return;
    }
    if (!sheet_new(SHEET_POWER_OFF)) return;
    bool saved = app_power_off_prepare();
    text_at(F32, T.text, "Sammutetaan", -50);
    if (saved) text_at(F20, T.dim, "Tallenne säilyy", -6);
    lv_timer_set_repeat_count(lv_timer_create(off_now_cb, 2000, NULL), 1);
}

void ui_sheet_power_off(void) {
    if (!sheet_new(SHEET_POWER_OFF)) return;
    text_at(F32, T.text, "Sammuta laite?", -62);
    if (recorder_active()) text_at(F20, T.warn, "Tallennus päättyy", -22);
    pair_buttons("Kyllä", B_DANGER, off_yes_event, "Ei", close_event);
}

void ui_debug_power_off(void) { off_yes_event(NULL); }

void ui_sheet_usb(bool connected) {
    if (!connected) {
        if (kind == SHEET_USB) ui_sheet_close();
        return;
    }
    if (!sheet_new(SHEET_USB)) return;
    text_at(F32, T.text, LV_SYMBOL_USB, -158);
    text_at(F24, T.text, "Kytketty tietokoneeseen", -116);
    wrap_at(F20, T.dim, "Vedä tallenteen kansio laitteen levyltä OpenHolterin Tallenteet-sivulle tai valitse siellä Tuo tallenne.", 320, -36);
    /* data safety: mass storage must not share the FAT with the recorder */
    w_label2 = wrap_at(F20, T.warn, "Tallennus käynnissä. Levy avautuu, kun tallennus päättyy.", 300, 68);
    usb_update();
    button_at("OK", 140, 166, T.panel_hi, T.text, close_event);
    sheet_timer = lv_timer_create(usb_timer_cb, 1000, NULL);
}

/* ---------- set time ("Aseta aika") ----------
 * Two rollers, hours : minutes, the date as a line under them. A tap on the date swaps
 * the rollers to day . month (the line then shows the time; a tap goes back). The year
 * stays the prefilled one. One button, OK: the time has to be given, there is no way out.
 * Positions are from the middle of the glass, as in the design prototype; nothing is
 * moved by sheet_center (all SHEET_FIXED). */
#define TM_TITLE_Y (-177)
#define TM_ROLL_Y (-44)
#define TM_DATE_Y 50
#define TM_OK_Y 128
#define TM_PITCH 58      /* neighbour centre to selected centre (32 px above / below 64 px, 10 px apart) */
#define TM_ROLL_W 110
#define TM_ROLL_X 74     /* roller centre from the middle; the separator sits in between */

static lv_obj_t *tm_r1, *tm_r2, *tm_sep, *tm_line, *tm_owner;
static bool tm_date_mode;
static int tm_year, tm_mon, tm_day, tm_hour, tm_min;   /* tm_mon 1..12 */

static const char *const WDAY[7] = {"Su", "Ma", "Ti", "Ke", "To", "Pe", "La"};

static int days_in_month(int y, int m) {
    static const int d[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return d[(m - 1) % 12];
}

/* "00\n01\n...": from..to, two digits or plain */
static void roller_opts(lv_obj_t *r, int from, int to, bool two, int sel) {
    char b[3 * 60 + 8], *p = b;
    for (int v = from; v <= to; v++) p += snprintf(p, sizeof b - (size_t)(p - b), two ? "%02d%s" : "%d%s", v, v < to ? "\n" : "");
    lv_roller_set_options(r, b, LV_ROLLER_MODE_INFINITE);
    lv_roller_set_selected(r, (uint32_t)(sel - from), LV_ANIM_OFF);
}

static void time_line_update(void) {
    if (!tm_line) return;
    if (tm_date_mode) {
        ui_set_textf(tm_line, "%d.%02d", tm_hour, tm_min);
        return;
    }
    struct tm t = {0};
    t.tm_year = tm_year - 1900;
    t.tm_mon = tm_mon - 1;
    t.tm_mday = tm_day;
    t.tm_hour = 12;
    t.tm_isdst = -1;
    mktime(&t);   /* fills tm_wday */
    ui_set_textf(tm_line, "%s %d.%d.", WDAY[t.tm_wday % 7], tm_day, tm_mon);
}

static void time_show_mode(void) {
    if (tm_date_mode) {
        roller_opts(tm_r1, 1, days_in_month(tm_year, tm_mon), false, tm_day);
        roller_opts(tm_r2, 1, 12, false, tm_mon);
        ui_set_text(tm_sep, ".");
    } else {
        roller_opts(tm_r1, 0, 23, true, tm_hour);
        roller_opts(tm_r2, 0, 59, true, tm_min);
        ui_set_text(tm_sep, ":");
    }
    time_line_update();
}

static void time_roller_event(lv_event_t *e) {
    lv_obj_t *r = lv_event_get_target(e);
    int v = (int)lv_roller_get_selected(r);
    if (!tm_date_mode) {
        if (r == tm_r1) tm_hour = v;
        else tm_min = v;
    } else if (r == tm_r1) {
        tm_day = v + 1;
    } else {
        tm_mon = v + 1;
        int dm = days_in_month(tm_year, tm_mon);
        if (tm_day > dm) tm_day = dm;
        roller_opts(tm_r1, 1, dm, false, tm_day);   /* 31 days only where there are 31 */
    }
    time_line_update();
}

static void time_line_event(lv_event_t *e) {
    tm_date_mode = !tm_date_mode;
    time_show_mode();
}

static void time_ok_event(lv_event_t *e) {
    struct tm t = {0};
    t.tm_year = tm_year - 1900;
    t.tm_mon = tm_mon - 1;
    t.tm_mday = tm_day;
    t.tm_hour = tm_hour;
    t.tm_min = tm_min;
    t.tm_isdst = -1;
    time_t u = mktime(&t);
    tm_r1 = tm_r2 = tm_sep = tm_line = NULL;
    ui_sheet_close();
    if (u != (time_t)-1) plat_clock_set((int64_t)u);
    ui_device_refresh();
}

static void time_sheet_deleted(lv_event_t *e) {
    if (lv_event_get_target(e) != tm_owner) return;   /* an older one, closed before this opened */
    tm_r1 = tm_r2 = tm_sep = tm_line = tm_owner = NULL;
}

static lv_obj_t *fixed(lv_obj_t *o) {
    lv_obj_add_flag(o, SHEET_FIXED);
    return o;
}

static lv_obj_t *time_roller(int x) {
    lv_obj_t *r = lv_roller_create(sheet);
    lv_obj_remove_style_all(r);
    fixed(r);
    /* neighbours: 32 px dim; the selected value: 64 px in the text colour (the roller
     * draws LV_PART_SELECTED with its own font over the middle band) */
    lv_obj_set_style_text_font(r, F32, 0);
    lv_obj_set_style_text_color(r, T.dim, 0);
    lv_obj_set_style_text_opa(r, LV_OPA_60, 0);
    lv_obj_set_style_text_align(r, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(r, TM_PITCH - lv_font_get_line_height(F32), 0);
    lv_obj_set_style_text_font(r, N64, LV_PART_SELECTED);
    lv_obj_set_style_text_color(r, T.text, LV_PART_SELECTED);
    lv_obj_set_style_text_opa(r, LV_OPA_COVER, LV_PART_SELECTED);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, LV_PART_SELECTED);
    lv_obj_set_style_anim_duration(r, 200, 0);
    lv_obj_set_width(r, TM_ROLL_W);
    lv_obj_set_height(r, 3 * TM_PITCH);
    at(r, x, TM_ROLL_Y);
    lv_obj_add_event_cb(r, time_roller_event, LV_EVENT_VALUE_CHANGED, NULL);
    return r;
}

void ui_sheet_time(void) {
    if (kind == SHEET_TIME && sheet) return;
    if (!sheet_new(SHEET_TIME)) return;
    tm_owner = sheet;
    lv_obj_add_event_cb(sheet, time_sheet_deleted, LV_EVENT_DELETE, NULL);

    /* prefill: the clock, or the last known time the platform keeps as its guess */
    time_t now = (time_t)(plat_wall_ns() / 1000000000ULL);
    struct tm lt;
    localtime_r(&now, &lt);
    tm_year = lt.tm_year + 1900;
    tm_mon = lt.tm_mon + 1;
    tm_day = lt.tm_mday;
    tm_hour = lt.tm_hour;
    tm_min = lt.tm_min;
    tm_date_mode = false;

    fixed(text_at(F24, T.dim, "Aseta aika", TM_TITLE_Y));
    tm_r1 = time_roller(-TM_ROLL_X);
    tm_r2 = time_roller(TM_ROLL_X);
    tm_sep = fixed(text_at(N64, T.dim, ":", TM_ROLL_Y));

    /* the date line; its touch area is a full 64 px band */
    lv_obj_t *hit = fixed(ui_box(sheet));
    lv_obj_set_size(hit, 200, 64);
    at(hit, 0, TM_DATE_Y);
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(hit, time_line_event, LV_EVENT_CLICKED, NULL);
    tm_line = ui_label(hit, F20, T.dim, "");
    lv_obj_center(tm_line);

    lv_obj_t *ok = fixed(button_at("OK", 120, TM_OK_Y, T.accent, T.on_accent, time_ok_event));
    lv_obj_set_style_text_font(lv_obj_get_child(ok, 0), F24, 0);

    time_show_mode();
}

/* simulator: "time-date" shows the day / month rollers, "time-ok" presses OK at once */
void ui_debug_time(bool date, bool ok) {
    ui_sheet_time();
    if (kind != SHEET_TIME) return;
    if (date) {
        tm_date_mode = true;
        time_show_mode();
    }
    if (ok) time_ok_event(NULL);
}
