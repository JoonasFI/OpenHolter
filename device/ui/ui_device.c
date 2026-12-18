/* Settings tile: strap, auto-record and night mode; the rest is behind "Lisää". Also the strap pairing view
 * ("Valitse vyö") on lv_layer_top(). */
#include <stdio.h>
#include <string.h>

#include "platform.h"
#include "recorder.h"
#include "ui_int.h"

#define ROW_W 354   /* text 72 px from the left edge, values end 72 px from the right */
#define ROW_H 70

/* ---------- small helpers ---------- */

static const char *signal_word(int rssi) {
    if (rssi > -70) return "hyv\xC3\xA4";
    if (rssi >= -85) return "kohtalainen";
    return "heikko";
}

/* a row: text on black, a panel only as touch feedback */
static lv_obj_t *panel(lv_obj_t *parent, int w, int h, bool clickable) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, 22, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    if (clickable) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(o, T.panel, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_STATE_PRESSED);
    } else {
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    }
    return o;
}

/* ====================================================================== */
/*  Device tile                                                            */
/* ====================================================================== */

static lv_obj_t *dscr;
static int32_t dsaved_y;

static lv_obj_t *v_strap, *s_strap;
/* settings values */
static lv_obj_t *sw_auto, *sw_sun, *sw_demo, *row_strap, *row_demo;
static lv_obj_t *v_scene;
static lv_obj_t *v_night, *v_bright, *v_timeout, *v_lock;
static lv_obj_t *v_clock, *s_clock, *v_batt;

static void style_switch(lv_obj_t *sw) {
    lv_obj_set_size(sw, 60, 34);
    lv_obj_set_style_bg_color(sw, T.faint, 0);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sw, 0, 0);
    lv_obj_set_style_outline_width(sw, 0, 0);
    lv_obj_set_style_outline_width(sw, 0, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_bg_color(sw, T.faint, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sw, T.accent, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, T.text, LV_PART_KNOB);
    lv_obj_set_style_bg_color(sw, T.on_accent, LV_PART_KNOB | LV_STATE_CHECKED);
    lv_obj_set_style_pad_all(sw, -4, LV_PART_KNOB);
}

static void switch_set(lv_obj_t *sw, bool on) {
    if (!sw) return;
    if (on == lv_obj_has_state(sw, LV_STATE_CHECKED)) return;
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    else lv_obj_remove_state(sw, LV_STATE_CHECKED);
}

/* A settings row: title (+ optional subtitle) on the left, a value or a switch on
 * the right. Returns the row; *value gets the value label (or switch). */
typedef enum { RIGHT_VALUE, RIGHT_SWITCH } right_kind_t;

static lv_obj_t *setting_row(lv_obj_t *parent, const char *title, const char *subtitle, right_kind_t kind,
                             lv_obj_t **value, lv_obj_t **sub_out, lv_event_cb_t cb) {
    lv_obj_t *r = panel(parent, ROW_W, ROW_H, cb != NULL);
    if (cb) lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *t = ui_label(r, F24, T.text, title);
    lv_obj_set_width(t, kind == RIGHT_SWITCH ? ROW_W - 100 : ROW_W - 130);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_t *s = NULL;
    if (subtitle) {
        lv_obj_align(t, LV_ALIGN_TOP_LEFT, 16, 6);
        s = ui_label(r, F20, T.dim, subtitle);
        lv_obj_set_width(s, kind == RIGHT_SWITCH ? ROW_W - 120 : ROW_W - 150);
        lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(s, lv_font_get_line_height(F20));   /* one line: dots instead of wrapping */
        lv_obj_align(s, LV_ALIGN_TOP_LEFT, 16, 36);
    } else {
        lv_obj_align(t, LV_ALIGN_LEFT_MID, 16, 0);
    }
    if (sub_out) *sub_out = s;

    lv_obj_t *v = NULL;
    if (kind == RIGHT_SWITCH) {
        v = lv_switch_create(r);
        style_switch(v);
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, -16, 0);
        /* the whole row toggles: let the row get the click, not the switch */
        lv_obj_remove_flag(v, LV_OBJ_FLAG_CLICKABLE);
    } else {
        v = ui_label(r, F24, T.dim, "");
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, -16, 0);
    }
    if (value) *value = v;
    return r;
}

/* ---------- values ---------- */

static const char *night_name(night_pref_t n) {
    switch (n) {
    case NIGHT_ON: return "P\xC3\xA4\xC3\xA4ll\xC3\xA4";
    case NIGHT_OFF: return "Pois";
    default: return "Auto";
    }
}

static const char *scene_name(scene_pref_t s) {
    switch (s) {
    case SCENE_DUSK: return "Iltarusko";
    case SCENE_LAKE: return "J\xC3\xA4rvi";
    default: return "Tasainen";
    }
}

static void row_dim(lv_obj_t *r, bool dim) {
    lv_opa_t o = dim ? LV_OPA_40 : LV_OPA_COVER;
    for (uint32_t i = 0; r && i < lv_obj_get_child_count(r); i++) {
        lv_obj_t *c = lv_obj_get_child(r, i);
        if (lv_obj_get_style_opa(c, 0) != o) lv_obj_set_style_opa(c, o, 0);
    }
}

static void update_values(void) {
    if (!dscr) return;
    ui_set_text(v_scene, scene_name(g_settings.scene));
    switch_set(sw_auto, g_settings.auto_record);
    switch_set(sw_sun, g_settings.sun_mode);
    switch_set(sw_demo, app_demo());
    /* as in the apps: no strap change in demo, no demo change while recording */
    row_dim(row_strap, app_demo());
    row_dim(row_demo, recorder_active());
    ui_set_text(v_night, night_name(g_settings.night));
    ui_set_textf(v_bright, "%d %%", g_settings.brightness_pct);
    if (g_settings.screen_timeout_s <= 0) ui_set_text(v_timeout, "ei");
    else ui_set_textf(v_timeout, "%d s", g_settings.screen_timeout_s);
    ui_set_textf(v_lock, "%d s", g_settings.lock_after_s);

    uint64_t wall = plat_clock_valid() ? plat_wall_ns() : 0;   /* a guessed time shows as "–" */
    if (wall) {
        char b[16];
        ui_fmt_clock(b, sizeof b, wall);
        ui_set_text(v_clock, b);
    } else {
        ui_set_text(v_clock, "\xE2\x80\x93");
    }
    const char *src = plat_clock_source();
    ui_set_text(s_clock, wall ? (src ? src : "") : "ei asetettu");

    int pct = plat_device_battery_pct();
    bool chg = plat_device_charging();
    bool usb = plat_usb_power();
    if (pct < 0) ui_set_text(v_batt, "\xE2\x80\x93");
    else if ((usb || chg) && pct >= 100) ui_set_text(v_batt, "100 % \xC2\xB7 täynnä");
    else if (chg) ui_set_textf(v_batt, "%d %% \xC2\xB7 latautuu", pct);
    else ui_set_textf(v_batt, "%d %%", pct);
}

/* the strap row: its battery when all is well, otherwise what is wrong */
static void update_strap(void) {
    if (!dscr) return;
    const char *name = app_demo()               ? "Demovyö"
                       : g_settings.strap_name[0] ? g_settings.strap_name
                       : g_app.strap.name[0]    ? g_app.strap.name
                                                : NULL;
    ui_set_text(s_strap, name ? name : "Valitse napauttamalla");
    int batt = g_app.strap.battery;
    lv_color_t c = T.dim;
    if (!name) ui_set_text(v_strap, "");
    else if (g_app.link != LINK_STREAMING) ui_set_text(v_strap, "etsitään");
    else if (!g_app.contact) {
        ui_set_text(v_strap, "ei ihoa");
        c = T.warn;
    } else if (batt >= 0) {
        ui_set_textf(v_strap, "%d %%", batt);
        if (batt <= 15) c = T.warn;
    } else ui_set_text(v_strap, "OK");
    if (!lv_color_eq(lv_obj_get_style_text_color(v_strap, 0), c)) lv_obj_set_style_text_color(v_strap, c, 0);
}

/* ---------- handlers ---------- */

static void changed(void) {
    settings_save();
    update_values();
}

static void on_auto(lv_event_t *e) {
    g_settings.auto_record = !g_settings.auto_record;
    changed();
}

static void on_sun(lv_event_t *e) {
    g_settings.sun_mode = !g_settings.sun_mode;
    changed();   /* ui.c notices the theme change and rebuilds */
}

static void on_scene(lv_event_t *e) {
    g_settings.scene = g_settings.scene == SCENE_FLAT ? SCENE_DUSK : g_settings.scene == SCENE_DUSK ? SCENE_LAKE : SCENE_FLAT;
    changed();
    ui_rebuild();   /* dips to black and builds the new background */
}

static void on_night(lv_event_t *e) {
    g_settings.night = g_settings.night == NIGHT_AUTO ? NIGHT_ON : g_settings.night == NIGHT_ON ? NIGHT_OFF : NIGHT_AUTO;
    changed();
}

static void bright_changed(void) {
    plat_set_brightness(g_settings.brightness_pct);
    changed();
}

static void on_bright(lv_event_t *e) { ui_sheet_picker("Kirkkaus", &g_settings.brightness_pct, 10, 100, 10, "%", bright_changed); }
static void on_timeout(lv_event_t *e) {
    ui_sheet_picker("N\xC3\xA4yt\xC3\xB6n aikakatkaisu", &g_settings.screen_timeout_s, 0, 120, 5, "s", changed);
}
static void on_power_off(lv_event_t *e) { ui_sheet_power_off(); }
static void on_lock(lv_event_t *e) { ui_sheet_picker("Lukitus", &g_settings.lock_after_s, 5, 60, 5, "s", changed); }
static void on_pair(lv_event_t *e) {
    if (app_demo()) ui_toast("Vaihda vyö, kun demovyö on pois päältä");
    else ui_pairing_open();
}
static void on_demo(lv_event_t *e) {
    if (!app_demo_set(!app_demo())) ui_toast("Lopeta tallennus ensin");
    ui_device_refresh();
}
static void on_clock(lv_event_t *e) { ui_sheet_time(); }


static void dscr_event(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_SCROLL_END) {
        dsaved_y = lv_obj_get_scroll_y(dscr);
    } else if (c == LV_EVENT_DELETE) {
        dsaved_y = lv_obj_get_scroll_y(dscr);
        dscr = NULL;
        sw_auto = sw_sun = sw_demo = row_strap = row_demo = NULL;
    }
}

/* ---------- build ---------- */

void ui_device_build(lv_obj_t *tile) {
    dscr = lv_obj_create(tile);
    lv_obj_remove_style_all(dscr);
    lv_obj_set_size(dscr, SCR, SCR);
    lv_obj_center(dscr);
    lv_obj_set_scroll_dir(dscr, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(dscr, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(dscr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(dscr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    /* title, then the first row 92 px from the top: the top of the glass is narrow */
    lv_obj_set_style_pad_top(dscr, LIST_TITLE_TOP, 0);
    lv_obj_set_style_pad_bottom(dscr, 60, 0);
    ui_list_title(dscr, "Asetukset");

    row_strap = setting_row(dscr, "Vyö", "", RIGHT_VALUE, &v_strap, &s_strap, on_pair);
    setting_row(dscr, "Laite", NULL, RIGHT_VALUE, &v_batt, NULL, NULL);
    setting_row(dscr, "Autotallennus", NULL, RIGHT_SWITCH, &sw_auto, NULL, on_auto);
    lv_obj_t *night = setting_row(dscr, "Yötila", NULL, RIGHT_VALUE, &v_night, NULL, on_night);
    lv_obj_set_style_margin_top(night, LIST_GROUP_GAP, 0);
    setting_row(dscr, "Aurinkotila", NULL, RIGHT_SWITCH, &sw_sun, NULL, on_sun);
    setting_row(dscr, "Kirkkaus", NULL, RIGHT_VALUE, &v_bright, NULL, on_bright);
    setting_row(dscr, "Näyttö sammuu", NULL, RIGHT_VALUE, &v_timeout, NULL, on_timeout);
    setting_row(dscr, "Lukitus", NULL, RIGHT_VALUE, &v_lock, NULL, on_lock);
    setting_row(dscr, "Tausta", NULL, RIGHT_VALUE, &v_scene, NULL, on_scene);
    setting_row(dscr, "Kello", "", RIGHT_VALUE, &v_clock, &s_clock, on_clock);
    row_demo = setting_row(dscr, "Demovyö", "Simuloitu EKG", RIGHT_SWITCH, &sw_demo, NULL, on_demo);
    lv_obj_t *off = ui_button(dscr, "Sammuta laite", 240, 76, T.panel_hi, T.text);
    lv_obj_set_style_text_font(lv_obj_get_child(off, 0), F24, 0);
    lv_obj_set_style_margin_top(off, LIST_GROUP_GAP, 0);
    lv_obj_add_event_cb(off, on_power_off, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ver = ui_label(dscr, F20, T.dim, "OpenHolter " OH_FW_VERSION);
    lv_obj_set_style_margin_top(ver, 24, 0);

    update_strap();
    update_values();

    lv_obj_add_event_cb(dscr, dscr_event, LV_EVENT_SCROLL_END, NULL);
    lv_obj_add_event_cb(dscr, dscr_event, LV_EVENT_DELETE, NULL);
    ui_scroll_arc(dscr);
    if (dsaved_y > 0) {
        lv_obj_update_layout(dscr);
        lv_obj_scroll_to_y(dscr, dsaved_y, LV_ANIM_OFF);
    }
}

void ui_device_refresh(void) {
    if (!dscr) return;
    update_strap();
    update_values();
}

/* ====================================================================== */
/*  Pairing view ("Valitse vyö")                                          */
/* ====================================================================== */

#define PAIR_MAX 12

typedef struct {
    lv_obj_t *obj, *sig;
    char name[40];
    char address[24];
} pair_row_t;

static lv_obj_t *pov, *plist, *pempty;
static lv_timer_t *ptimer;
static pair_row_t prows[PAIR_MAX];
static int n_prows;
static bool pclosing;

static void pairing_stop(void) {
    if (ptimer) {
        lv_timer_delete(ptimer);
        ptimer = NULL;
    }
    plat_ble_scan(false);
}

static void pov_delete_async(void *unused) {
    if (pov) lv_obj_delete(pov);
}

static void pov_reveal(void *unused) {
    (void)unused;
    if (pov) lv_obj_remove_flag(pov, LV_OBJ_FLAG_HIDDEN);
}

static void pairing_close(void) {
    if (!pov || pclosing) return;
    pclosing = true;
    pairing_stop();
    /* deleted at the darkest point of a dip to black (never inside a child's event).
     * pov_delete_async checks pov, which a theme rebuild may have cleared first. */
    ui_dip(pov_delete_async, NULL);
}

static void pov_deleted(lv_event_t *e) {
    /* also reached when lv_obj_clean(lv_layer_top()) runs during a theme rebuild */
    pairing_stop();
    lv_async_call_cancel(pov_delete_async, NULL);
    pov = plist = pempty = NULL;
    n_prows = 0;
    pclosing = false;
}

static void prow_clicked(lv_event_t *e) {
    pair_row_t *r = lv_event_get_user_data(e);
    if (!r || pclosing) return;
    snprintf(g_settings.strap_name, sizeof g_settings.strap_name, "%s", r->name);
    snprintf(g_settings.strap_address, sizeof g_settings.strap_address, "%s", r->address);
    settings_save();
    plat_ble_select(g_settings.strap_address);
    pairing_close();   /* stops the scan */
    ui_toast("Vy\xC3\xB6 valittu");
    ui_device_refresh();
}

static void on_cancel(lv_event_t *e) { pairing_close(); }

static void prow_sig(pair_row_t *r, const plat_ble_dev_t *d) {
    bool cur = g_settings.strap_address[0] && strcmp(g_settings.strap_address, d->address) == 0;
    if (cur) ui_set_textf(r->sig, LV_SYMBOL_BLUETOOTH " %s \xC2\xB7 nykyinen", signal_word(d->rssi));
    else ui_set_textf(r->sig, LV_SYMBOL_BLUETOOTH " %s", signal_word(d->rssi));
}

static void pairing_update(void) {
    if (!pov) return;
    plat_ble_dev_t devs[PAIR_MAX];
    int n = plat_ble_scan_results(devs, PAIR_MAX);
    if (n < 0) n = 0;
    if (n > PAIR_MAX) n = PAIR_MAX;

    bool same = n == n_prows;
    for (int i = 0; same && i < n; i++)
        if (strcmp(prows[i].address, devs[i].address) != 0) same = false;

    if (!same) {
        lv_obj_clean(plist);
        memset(prows, 0, sizeof prows);
        n_prows = 0;
        for (int i = 0; i < n; i++) {
            pair_row_t *r = &prows[n_prows++];
            snprintf(r->name, sizeof r->name, "%s", devs[i].name[0] ? devs[i].name : devs[i].address);
            snprintf(r->address, sizeof r->address, "%s", devs[i].address);
            r->obj = panel(plist, ROW_W - 20, 76, true);
            lv_obj_add_event_cb(r->obj, prow_clicked, LV_EVENT_CLICKED, r);
            lv_obj_t *nm = ui_label(r->obj, F20, T.text, r->name);
            lv_obj_set_width(nm, ROW_W - 64);
            lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_pos(nm, 16, 12);
            r->sig = ui_label(r->obj, F20, T.dim, "");
            lv_obj_set_pos(r->sig, 16, 44);
        }
    }
    for (int i = 0; i < n_prows; i++) prow_sig(&prows[i], &devs[i]);

    if (n_prows == 0) lv_obj_remove_flag(pempty, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(pempty, LV_OBJ_FLAG_HIDDEN);
}

static void ptimer_cb(lv_timer_t *t) {
    /* don't rebuild rows under the finger */
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED || lv_indev_get_scroll_obj(in)) return;
    pairing_update();
}

void ui_pairing_open(void) {
    if (pov) {
        if (pclosing) return;
        lv_obj_move_foreground(pov);
        return;
    }
    if (ui_sheet_open()) ui_sheet_close();

    pov = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(pov);
    lv_obj_set_size(pov, SCR, SCR);
    lv_obj_set_pos(pov, 0, 0);
    lv_obj_set_style_bg_color(pov, T.bg, 0);
    lv_obj_set_style_bg_opa(pov, LV_OPA_COVER, 0);
    lv_obj_add_flag(pov, LV_OBJ_FLAG_CLICKABLE);   /* swallow taps meant for the tiles */
    lv_obj_remove_flag(pov, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(pov, pov_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_add_flag(pov, LV_OBJ_FLAG_HIDDEN);   /* revealed by the dip */
    ui_dip(pov_reveal, NULL);

    lv_obj_t *title = ui_label(pov, F24, T.text, "Valitse vy\xC3\xB6");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 52);

    /* scrolling list in the wide middle of the glass */
    plist = lv_obj_create(pov);
    lv_obj_remove_style_all(plist);
    lv_obj_set_size(plist, ROW_W, 250);
    lv_obj_align(plist, LV_ALIGN_TOP_MID, 0, 96);
    lv_obj_set_scroll_dir(plist, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(plist, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(plist, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(plist, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(plist, 8, 0);

    pempty = ui_label(pov, F20, T.dim, "Etsit\xC3\xA4\xC3\xA4n\xE2\x80\xA6\nKostuta vy\xC3\xB6 ja pue se");
    lv_obj_set_style_text_align(pempty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(pempty, LV_ALIGN_CENTER, 0, -10);

    lv_obj_t *cancel = ui_button(pov, "Peru", 150, 64, T.panel_hi, T.text);
    lv_obj_align(cancel, LV_ALIGN_BOTTOM_MID, 0, -44);
    lv_obj_add_event_cb(cancel, on_cancel, LV_EVENT_CLICKED, NULL);

    n_prows = 0;
    pclosing = false;
    plat_ble_scan(true);
    pairing_update();
    ptimer = lv_timer_create(ptimer_cb, 1000, NULL);
}

/* simulator: scroll the settings to the end */
void ui_debug_device_end(void) {
    if (!dscr) return;
    lv_obj_update_layout(dscr);
    lv_obj_scroll_to_y(dscr, LV_COORD_MAX, LV_ANIM_OFF);
}
