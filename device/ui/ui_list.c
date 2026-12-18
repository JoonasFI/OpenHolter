/* Recordings tile: a vertically scrolling list of recordings, text on black, no cards.
 * A red dot is the running recording, a yellow one is not yet in OpenHolter.
 * Refresh keeps the scroll position: rows are rebuilt only when the set of ids
 * changes; otherwise their texts are updated in place. */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "platform.h"
#include "recorder.h"
#include "session_store.h"
#include "ui_int.h"

#define LIST_MAX 48
#define ROW_W 340
#define ROW_H 80
#define ROW_PAD 4    /* half the gap: rows touch, but never overlap (a wider area would reach into the next row) */
#define LOW_HOURS 10        /* below this the storage line turns to the warn colour */
#define SPACE_W 150
#define LIST_READ_MS 5000   /* session_list reads flash: at most once per 5 s unless forced */

typedef struct {
    lv_obj_t *obj, *dot, *l1, *l2;
    char id[24];
    int mark;   /* MARK_*, -1 = not styled yet */
} row_t;

enum { MARK_NONE, MARK_LIVE, MARK_LOCAL };

static lv_obj_t *scr, *space_lbl, *space_bar, *space_fill, *rows_box, *empty_lbl, *hint_lbl;
static row_t rows[LIST_MAX];
static int n_rows;

static session_info_t sess[LIST_MAX];
static int n_sess = -1;              /* -1: not read yet */
static uint32_t sess_tick;           /* lv_tick when sess was read */
static bool force_pending;
static int32_t saved_scroll_y;      /* kept across theme rebuilds */

/* ---------- formatting ---------- */

static void fmt_when(char *buf, size_t n, const session_info_t *s) {
    time_t t = (time_t)(s->started_wall_ns / 1000000000ULL);
    if (!t) {
        /* fall back to the id: "2026-12-09_214012" (local time) */
        struct tm tm = {0};
        if (sscanf(s->id, "%4d-%2d-%2d_%2d%2d%2d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour,
                   &tm.tm_min, &tm.tm_sec) == 6) {
            tm.tm_year -= 1900;
            tm.tm_mon -= 1;
            tm.tm_isdst = -1;
            t = mktime(&tm);
        }
    }
    if (t <= 0) snprintf(buf, n, "%s", s->id);
    else ui_fmt_day(buf, n, t);
}

/* Live sessions: current duration (from the recorder if it is this one, else extrapolated). */
static uint32_t live_secs(const session_info_t *s) {
    rec_summary_t r = app_summary();
    if (r.id[0] && strcmp(r.id, s->id) == 0) return r.secs;
    double secs = s->secs + lv_tick_elaps(sess_tick) / 1000.0;
    return secs > 0 ? (uint32_t)secs : 0;
}

static void fmt_line1(char *buf, size_t n, const session_info_t *s) {
    if (s->live) snprintf(buf, n, "Tallentaa");
    else fmt_when(buf, n, s);
}

/* "12 min · 2 merkintää · 1 katko" */
static void fmt_line2(char *buf, size_t n, const session_info_t *s) {
    size_t len = 0;
    buf[0] = 0;
#define ADD(...)                                                              \
    do {                                                                      \
        if (len < n) {                                                        \
            if (len) len += (size_t)snprintf(buf + len, n - len, " \xC2\xB7 "); \
            if (len < n) len += (size_t)snprintf(buf + len, n - len, __VA_ARGS__); \
        }                                                                     \
    } while (0)
    char d[32];
    ui_fmt_duration(d, sizeof d, s->live ? live_secs(s) : s->secs > 0 ? (uint32_t)s->secs : 0);
    ADD("%s", d);
    if (s->demo) ADD("Demo");
    if (s->symptoms > 0) ADD("%d %s", s->symptoms, s->symptoms == 1 ? "merkintä" : "merkintää");
    if (s->gaps > 0) ADD("%d %s", s->gaps, s->gaps == 1 ? "katko" : "katkoa");
#undef ADD
}

/* free space: only when it starts to matter */
/* Storage under the title: a thin bar of the space used, and the recording time
 * left. Warn colour when it gets low. Hidden while the computer has the disk. */
static void update_space(void) {
    uint64_t total = plat_storage_total_bytes(), free_b = plat_storage_free_bytes();
    bool known = plat_storage_available() && total > 0 && free_b <= total;
    if (known == lv_obj_has_flag(space_bar, LV_OBJ_FLAG_HIDDEN)) {
        if (known) {
            lv_obj_remove_flag(space_bar, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(space_lbl, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(space_bar, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(space_lbl, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (!known) return;
    double h = app_hours_left();
    bool low = h < LOW_HOURS;
    int w = (int)((total - free_b) * SPACE_W / total);
    if (w < 6) w = 6;   /* a round dot even when almost empty */
    lv_obj_set_width(space_fill, w);
    lv_obj_set_style_bg_color(space_fill, low ? T.warn : T.text, 0);
    lv_obj_set_style_text_color(space_lbl, low ? T.warn : T.dim, 0);
    if (h < 1) ui_set_text(space_lbl, "Tilaa alle 1 t");
    else ui_set_textf(space_lbl, "Tilaa noin %d t", (int)h);
}

/* ---------- rows ---------- */

static void row_clicked(lv_event_t *e) {
    row_t *r = lv_event_get_user_data(e);
    if (r && r->id[0]) ui_sheet_session(r->id);
}

static void row_fill(row_t *r, const session_info_t *s) {
    char b[160];
    fmt_line1(b, sizeof b, s);
    ui_set_text(r->l1, b);
    int mark = s->live ? MARK_LIVE : s->transferred ? MARK_NONE : MARK_LOCAL;
    if (r->mark != mark) {
        r->mark = mark;
        lv_obj_set_style_bg_color(r->dot, mark == MARK_LIVE ? T.rec : T.warn, 0);
        if (mark != MARK_NONE) lv_obj_remove_flag(r->dot, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(r->dot, LV_OBJ_FLAG_HIDDEN);
    }
    fmt_line2(b, sizeof b, s);
    ui_set_text(r->l2, b);
}

static void row_create(row_t *r, const session_info_t *s) {
    lv_obj_t *o = lv_obj_create(rows_box);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, ROW_W, ROW_H);
    lv_obj_set_style_radius(o, 24, 0);
    lv_obj_set_style_bg_color(o, T.panel, LV_STATE_PRESSED);   /* no card, only touch feedback */
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, row_clicked, LV_EVENT_CLICKED, r);
    /* the whole band is a target, the gaps between rows included */
    lv_obj_set_ext_click_area(o, ROW_PAD);
    r->obj = o;

    r->dot = ui_box(o);
    lv_obj_remove_flag(r->dot, LV_OBJ_FLAG_CLICKABLE);   /* taps go to the row */
    lv_obj_set_size(r->dot, 8, 8);
    lv_obj_set_style_radius(r->dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(r->dot, T.rec, 0);
    lv_obj_set_style_bg_opa(r->dot, LV_OPA_COVER, 0);
    lv_obj_align(r->dot, LV_ALIGN_RIGHT_MID, -16, 0);

    r->l1 = ui_label(o, F24, T.text, "");
    lv_obj_set_pos(r->l1, 16, 12);
    lv_obj_set_width(r->l1, ROW_W - 56);
    lv_label_set_long_mode(r->l1, LV_LABEL_LONG_MODE_DOTS);

    r->l2 = ui_label(o, F20, T.dim, "");
    lv_obj_set_pos(r->l2, 16, 46);
    lv_obj_set_width(r->l2, ROW_W - 56);
    lv_label_set_long_mode(r->l2, LV_LABEL_LONG_MODE_DOTS);

    snprintf(r->id, sizeof r->id, "%s", s->id);
    r->mark = -1;
    row_fill(r, s);
}

static bool same_set(void) {
    int n = n_sess < 0 ? 0 : n_sess;
    if (n != n_rows) return false;
    for (int i = 0; i < n; i++)
        if (strcmp(rows[i].id, sess[i].id) != 0) return false;
    return true;
}

/* "Ladataan…" until the list has been read once, then "Ei vielä tallenteita" if empty */
/* The line at the end of the list: how to get the recordings to a computer. Connected
 * already: only why the disk is not there while recording. */
static void hint_update(void) {
    if (!hint_lbl) return;
    const char *t = !plat_usb_connected() ? "Siirrä tallenteet kytkemällä laite tietokoneeseen USB-kaapelilla."
                    : recorder_active()   ? "Tallennus käynnissä. Levy avautuu, kun tallennus päättyy."
                                          : NULL;
    if (t && plat_storage_available()) {
        ui_set_text(hint_lbl, t);
        lv_obj_remove_flag(hint_lbl, LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(hint_lbl, LV_OBJ_FLAG_HIDDEN);
}

static void empty_update(void) {
    hint_update();
    bool away = !plat_storage_available();
    bool show = away || n_sess < 0 || n_rows == 0;
    if (show)
        ui_set_text(empty_lbl, away ? "Tallenteet ovat tietokoneella levynä. Poista levy ja irrota kaapeli, niin ne palaavat tänne."
                               : n_sess < 0 ? "Ladataan\xE2\x80\xA6"
                                            : "Ei viel\xC3\xA4 tallenteita");
    if (show == lv_obj_has_flag(empty_lbl, LV_OBJ_FLAG_HIDDEN)) {
        if (show) lv_obj_remove_flag(empty_lbl, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(empty_lbl, LV_OBJ_FLAG_HIDDEN);
    }
}

static void rebuild_rows_empty(void) {
    lv_obj_clean(rows_box);
    memset(rows, 0, sizeof rows);
    n_rows = 0;
    n_sess = -1;   /* read again once the disk is back */
    update_space();
}

static void rebuild_rows(void) {
    lv_obj_clean(rows_box);
    memset(rows, 0, sizeof rows);
    n_rows = 0;
    int n = n_sess < 0 ? 0 : n_sess;
    for (int i = 0; i < n; i++) row_create(&rows[n_rows++], &sess[i]);
    empty_update();
}

/* ---------- touch guard ---------- */

static bool user_busy(void) {
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in)) {
        if (lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED) return true;
        if (lv_indev_get_scroll_obj(in)) return true;
    }
    return scr && lv_obj_is_scrolling(scr);
}

/* ---------- public ---------- */

static void scr_event(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_SCROLL_END) {
        saved_scroll_y = lv_obj_get_scroll_y(scr);
    } else if (c == LV_EVENT_DELETE) {
        saved_scroll_y = lv_obj_get_scroll_y(scr);
        scr = space_lbl = space_bar = space_fill = rows_box = empty_lbl = hint_lbl = NULL;
        n_rows = 0;
    }
}

void ui_list_build(lv_obj_t *tile) {
    /* (re)build after a theme change: old objects are gone, cached data stays */
    n_rows = 0;
    memset(rows, 0, sizeof rows);

    scr = lv_obj_create(tile);
    lv_obj_remove_style_all(scr);
    lv_obj_set_size(scr, SCR, SCR);
    lv_obj_center(scr);
    lv_obj_set_scroll_dir(scr, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_SCROLL_MOMENTUM);
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(scr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    /* the glass is narrow at the top and bottom: pad so the first and last rows can
     * be scrolled to the wide middle */
    lv_obj_set_style_pad_top(scr, LIST_TITLE_TOP, 0);
    lv_obj_set_style_pad_bottom(scr, 150, 0);
    lv_obj_set_style_pad_row(scr, 10, 0);

    ui_list_title(scr, "Tallenteet");

    space_bar = ui_box(scr);
    lv_obj_set_size(space_bar, SPACE_W, 6);
    lv_obj_set_style_radius(space_bar, 3, 0);
    lv_obj_set_style_bg_color(space_bar, T.faint, 0);
    lv_obj_set_style_bg_opa(space_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_margin_top(space_bar, 2, 0);
    lv_obj_add_flag(space_bar, LV_OBJ_FLAG_HIDDEN);
    space_fill = ui_box(space_bar);
    lv_obj_set_size(space_fill, 6, 6);
    lv_obj_set_style_radius(space_fill, 3, 0);
    lv_obj_set_style_bg_opa(space_fill, LV_OPA_COVER, 0);
    space_lbl = ui_label(scr, F20, T.dim, "");
    lv_obj_set_style_margin_top(space_lbl, -4, 0);
    lv_obj_add_flag(space_lbl, LV_OBJ_FLAG_HIDDEN);

    rows_box = ui_box(scr);
    lv_obj_set_size(rows_box, ROW_W + 2 * ROW_PAD, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(rows_box, ROW_PAD, 0);
    lv_obj_set_style_pad_ver(rows_box, ROW_PAD / 2, 0);
    lv_obj_remove_flag(rows_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(rows_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(rows_box, 8, 0);

    empty_lbl = ui_label(scr, F20, T.dim, "");
    lv_obj_set_width(empty_lbl, 300);
    lv_obj_set_style_text_align(empty_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_margin_top(empty_lbl, 110, 0);
    lv_obj_set_style_margin_bottom(empty_lbl, 30, 0);
    lv_obj_add_flag(empty_lbl, LV_OBJ_FLAG_HIDDEN);

#if OH_HAS_MSC
    hint_lbl = ui_label(scr, F20, T.dim, "");
    lv_obj_set_width(hint_lbl, 300);
    lv_obj_set_style_text_align(hint_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(hint_lbl, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_margin_top(hint_lbl, 12, 0);
#endif

    /* show what we have (no flash read here); the next refresh reads if needed */
    if (n_sess >= 0) rebuild_rows();
    else empty_update();
    update_space();

    lv_obj_add_event_cb(scr, scr_event, LV_EVENT_ALL, NULL);
    ui_scroll_arc(scr);
    if (saved_scroll_y > 0) {
        lv_obj_update_layout(scr);
        lv_obj_scroll_to_y(scr, saved_scroll_y, LV_ANIM_OFF);
    }
}

void ui_list_hide(const char *id) {
    for (int i = 0; i < n_rows; i++)
        if (rows[i].obj && !strcmp(rows[i].id, id)) lv_obj_add_flag(rows[i].obj, LV_OBJ_FLAG_HIDDEN);
}

void ui_list_refresh(bool force) {
    if (!scr) return;
    if (force) force_pending = true;
    if (user_busy()) return;

    /* while the computer has the disk there is nothing to read here */
    if (!plat_storage_available()) {
        if (n_rows) rebuild_rows_empty();
        empty_update();
        update_space();
        return;
    }
    bool read = force_pending || n_sess < 0 || lv_tick_elaps(sess_tick) >= LIST_READ_MS;
    if (read) {
        n_sess = session_list(sess, LIST_MAX);
        if (n_sess < 0) n_sess = 0;
        sess_tick = lv_tick_get();
        force_pending = false;
    }

    if (!same_set()) {
        rebuild_rows();
    } else {
        for (int i = 0; i < n_rows; i++) row_fill(&rows[i], &sess[i]);
        empty_update();
    }
    update_space();
}
