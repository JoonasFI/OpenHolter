#include "app.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "oh_tokens.h"
#include "platform.h"
#include "pmd.h"
#include "settings.h"

app_state_t g_app;

#define AUTO_START_CONTACT_S 10   /* like OpenHolter: 10 s of steady skin contact */
#define DEFAULT_BYTES_PER_S 465.0 /* compressed ECG+ACC+HR, measured in the simulator; used until 2 min recorded */
#define GAP_MIN_S 5               /* shorter dropouts are not counted as gaps */
#define STORAGE_RESERVE (512u * 1024u)   /* stop before the filesystem is completely full */
#define UNDO_WINDOW_NS (5ULL * 1000000000ULL)
#define NS 1000000000ULL

static struct {
    /* session statistics */
    rec_summary_t sum;
    uint64_t hr_sum, hr_n;
    bool gap_open;
    uint64_t gap_start;
    uint64_t sym_wall[APP_MAX_SYMPTOMS];
    int n_sym;
    bool stop_pending;
    rec_summary_t stop_sum;
    bool battery_empty;          /* latched: the board is about to switch itself off */
    bool switching_off;          /* the user is switching the board off: no new recording */
    bool battery_had_rec;        /* a recording was running when it ran out */
    bool battery_saved;          /* ... and its files were closed */
    bool demo;
    /* auto-record */
    bool auto_cancelled;     /* until contact is lost */
    /* timeline */
    uint8_t tl[APP_TL_SLOTS];
    int32_t tl_day[APP_TL_SLOTS];   /* absolute local slot of each entry */
    /* mode */
    app_mode_t mode, cand;
    uint64_t cand_since;
    int peak_idle;
} S;

static uint64_t now_ns(void) { return plat_mono_ns(); }

void app_init(void) {
    memset(&g_app, 0, sizeof g_app);
    memset(&S, 0, sizeof S);
    g_app.link = LINK_SEARCHING;
    g_app.strap.battery = -1;
    activity_reset();
}

/* At boot: go on with a recording that a reset or power cut interrupted. */
bool app_resume(void) {
    extern const char *recorder_resume_note;
    if (!plat_storage_available()) {
        recorder_resume_note = "storage away";
        return false;
    }
    bool ok = recorder_resume();
    recorder_close_stale();
    if (!ok) return false;
    memset(&S.sum, 0, sizeof S.sum);
    snprintf(S.sum.id, sizeof S.sum.id, "%s", recorder_session_id());
    S.hr_sum = S.hr_n = 0;
    S.gap_open = false;
    S.n_sym = 0;
    return true;
}

void app_link_up(const rec_device_t *strap) {
    g_app.strap = *strap;
    g_app.link = LINK_STREAMING;
    g_app.link_since_ns = now_ns();
    if (recorder_active()) recorder_connection_started(strap);
}

void app_link_down(const char *reason) {
    g_app.link = LINK_SEARCHING;
    g_app.link_since_ns = now_ns();
    g_app.contact = false;
    g_app.contact_since_ns = 0;
    g_app.bpm = 0;
    S.auto_cancelled = false;
    if (recorder_active()) recorder_connection_ended(reason);
}

bool app_demo(void) { return S.demo; }

bool app_demo_set(bool on) {
    if (on == S.demo) return true;
    if (recorder_active()) return false;   /* never two straps in one recording */
    S.demo = on;
    if (!on) {   /* forget the demo strap's name and battery */
        memset(&g_app.strap, 0, sizeof g_app.strap);
        g_app.strap.battery = -1;
    }
    plat_ble_select(on ? "demo" : g_settings.strap_address);
    return true;
}

void app_on_notify(int kind, const uint8_t *data, size_t len) {
    uint64_t wall = plat_wall_ns(), mono = now_ns();
    if (recorder_active()) recorder_write(kind == 1 ? REC_TAG_PMD : REC_TAG_HR, data, len, wall, mono);

    if (kind == 1) {
        static pmd_frame_t f;
        if (!pmd_parse_frame(data, len, &f)) return;
        if (f.measurement == PMD_ECG) {
            uint32_t c = g_app.ecg_count;
            for (int i = 0; i < f.n; i++) g_app.ecg[(c + i) & (APP_ECG_RING - 1)] = f.ecg[i];
            g_app.ecg_count = c + f.n;
        } else if (f.measurement == PMD_ACC && f.n > 0) {
            memcpy(g_app.acc_mg, f.acc[f.n - 1], sizeof g_app.acc_mg);
            activity_feed((const int32_t(*)[3])f.acc, f.n);
        }
    } else {
        hr_measurement_t hr;
        if (!hr_parse(data, len, &hr)) return;
        bool contact = hr.contact != 0;
        if (contact && !g_app.contact) g_app.contact_since_ns = mono;
        if (!contact) {
            g_app.contact_since_ns = 0;
            S.auto_cancelled = false;
        }
        g_app.contact = contact;
        g_app.bpm = contact ? hr.bpm : 0;
        for (int i = 0; i < hr.n_rr; i++) {
            uint32_t c = g_app.rr_count;
            g_app.rr_ms[c % APP_RR_RING] = hr.rr_ms[i];
            g_app.rr_t_ns[c % APP_RR_RING] = mono;
            g_app.rr_count = c + 1;
            g_app.beats_total++;
        }
    }
}

/* ---------- zones ---------- */

int app_hr_pct(int bpm) {
    int mx = g_settings.hr_max > 0 ? g_settings.hr_max : 190;
    return bpm > 0 ? (bpm * 100 + mx / 2) / mx : 0;
}

int app_zone(int bpm) {
    int p = app_hr_pct(bpm);
    if (p < 50) return 0;
    if (p >= 90) return 5;
    return 1 + (p - 50) / 10;
}

int app_hr_peak(void) { return recorder_active() ? S.sum.hr_max : S.peak_idle; }

/* ---------- timeline ---------- */

/* Absolute local 15 min slot number: changes at :00/:15/:30/:45 local time. */
static int32_t local_abs_slot(void) {
    time_t t = (time_t)(plat_wall_ns() / NS);
    /* UTC offset from local and UTC broken-down time (newlib has no tm_gmtoff) */
    struct tm l, u;
    localtime_r(&t, &l);
    gmtime_r(&t, &u);
    int days = l.tm_yday - u.tm_yday;
    if (days > 1) days = -1;        /* across New Year */
    else if (days < -1) days = 1;
    long off = days * 86400L + (l.tm_hour - u.tm_hour) * 3600L + (l.tm_min - u.tm_min) * 60L;
    return (int32_t)((t + off) / 900);
}

tl_state_t app_timeline(int slot) {
    if (slot < 0 || slot >= APP_TL_SLOTS) return TL_NONE;
    int32_t now = local_abs_slot();
    int32_t abs = S.tl_day[slot];   /* absolute slot that last wrote this position */
    return now - abs < APP_TL_SLOTS ? (tl_state_t)S.tl[slot] : TL_NONE;
}

static void timeline_mark(tl_state_t st) {
    int32_t abs = local_abs_slot();
    int slot = (int)(abs % APP_TL_SLOTS);
    if (S.tl_day[slot] != abs) {
        S.tl_day[slot] = abs;
        S.tl[slot] = TL_NONE;
    }
    if (st == TL_GAP || S.tl[slot] == TL_NONE) S.tl[slot] = (uint8_t)st;
}

/* ---------- gaps and statistics ---------- */

bool app_in_gap(void) { return recorder_active() && S.gap_open; }

uint32_t app_gap_secs(void) {
    return app_in_gap() ? (uint32_t)((now_ns() - S.gap_start) / NS) : 0;
}

static void close_gap(uint64_t now) {
    if (!S.gap_open) return;
    uint32_t d = (uint32_t)((now - S.gap_start) / NS);
    if (d >= GAP_MIN_S) {
        S.sum.gaps++;
        S.sum.gap_secs += d;
    }
    S.gap_open = false;
}

rec_summary_t app_summary(void) {
    rec_summary_t s = S.sum;
    if (recorder_active()) {
        s.secs = (uint32_t)((now_ns() - recorder_started_mono_ns()) / NS);
        uint32_t g = app_gap_secs();
        if (g >= GAP_MIN_S) {
            s.gaps++;
            s.gap_secs += g;
        }
    }
    s.hr_mean = S.hr_n ? (int)(S.hr_sum / S.hr_n) : 0;
    s.symptoms = S.n_sym;
    return s;
}

static void stats_tick(uint64_t now) {
    if (!recorder_active()) return;
    bool ok = g_app.link == LINK_STREAMING && g_app.contact;
    if (!ok && !S.gap_open) {
        S.gap_open = true;
        S.gap_start = now;
    } else if (ok && S.gap_open) {
        close_gap(now);
    }
    if (ok && g_app.bpm > 0) {
        int b = g_app.bpm;
        if (!S.sum.hr_min || b < S.sum.hr_min) S.sum.hr_min = b;
        if (b > S.sum.hr_max) S.sum.hr_max = b;
        S.hr_sum += b;
        S.hr_n++;
        S.sum.zone_secs[app_zone(b)]++;
    }
    timeline_mark(S.gap_open && now - S.gap_start >= GAP_MIN_S * NS ? TL_GAP : TL_RECORDED);
}

/* ---------- recording ---------- */

bool app_record_start(bool manual) {
    if (recorder_active()) return true;
    if (S.battery_empty || S.switching_off) return false;
    if (!plat_storage_available()) return false;   /* the computer has the disk */
    if (!recorder_start(&g_app.strap, manual)) return false;
    memset(&S.sum, 0, sizeof S.sum);
    snprintf(S.sum.id, sizeof S.sum.id, "%s", recorder_session_id());
    S.hr_sum = S.hr_n = 0;
    S.gap_open = false;
    S.n_sym = 0;
    if (g_app.link != LINK_STREAMING) recorder_connection_ended("no link at start");
    return true;
}

bool app_record_stop(const char *reason) {
    if (!recorder_active()) return false;
    uint64_t now = now_ns();
    S.sum.secs = (uint32_t)((now - recorder_started_mono_ns()) / NS);
    close_gap(now);
    snprintf(S.sum.end_reason, sizeof S.sum.end_reason, "%s", reason);
    bool ok = recorder_stop(reason);
    S.stop_sum = app_summary();
    S.stop_pending = true;
    /* do not start a new auto-recording on the same contact */
    S.auto_cancelled = true;
    return ok;
}

bool app_power_off_prepare(void) {
    S.switching_off = true;
    bool saved = app_record_stop("user");
    S.stop_pending = false;   /* no summary sheet: the board goes off */
    return saved;
}

void app_power_off_failed(void) { S.switching_off = false; }

bool app_battery_empty(bool *had_recording, bool *saved) {
    if (saved) *saved = S.battery_saved;
    if (had_recording) *had_recording = S.battery_had_rec;
    return S.battery_empty;
}

bool app_take_stop_event(rec_summary_t *out) {
    if (!S.stop_pending) return false;
    S.stop_pending = false;
    if (out) *out = S.stop_sum;
    return true;
}

int app_autostart_countdown(void) {
    if (!g_settings.auto_record || S.demo || recorder_active() || S.auto_cancelled || g_app.link != LINK_STREAMING ||
        !plat_storage_available() ||
        !g_app.contact || !g_app.contact_since_ns)
        return -1;
    int64_t left = AUTO_START_CONTACT_S - (int64_t)((now_ns() - g_app.contact_since_ns) / NS);
    return left < 0 ? 0 : (int)left;
}

void app_autostart_cancel(void) { S.auto_cancelled = true; }

int app_start_warnings(char *buf, size_t n) {
    int k = 0;
    size_t used = 0;
    if (n) buf[0] = 0;
#define ADD(...)                                                                  \
    do {                                                                          \
        if (used < n) used += snprintf(buf + used, n - used, "%s", k ? "\n" : ""); \
        if (used < n) used += snprintf(buf + used, n - used, __VA_ARGS__);         \
        k++;                                                                      \
    } while (0)
    if (g_app.strap.battery >= 0 && g_app.strap.battery < 20)
        ADD("Vyön paristo %d %%, ei ehkä riitä koko päivään", g_app.strap.battery);
    double h = app_hours_left();
    if (h < 8) ADD("Tilaa noin %.0f t", h < 0 ? 0 : h);
    int b = plat_device_battery_pct();
    if (b >= 0 && b < 20 && !plat_device_charging()) ADD("Laitteen akku %d %%", b);
#undef ADD
    return k;
}

/* ---------- symptoms ---------- */

int app_mark_symptom(void) {
    if (!recorder_active() || S.n_sym >= APP_MAX_SYMPTOMS) return 0;
    recorder_event("symptom");
    S.sym_wall[S.n_sym++] = plat_wall_ns();
    return S.n_sym;
}

bool app_undo_symptom(void) {
    if (!recorder_active() || !S.n_sym) return false;
    if (plat_wall_ns() - S.sym_wall[S.n_sym - 1] > UNDO_WINDOW_NS) return false;
    if (!recorder_event_undo_last("symptom")) return false;
    S.n_sym--;
    return true;
}

int app_symptom_times(uint64_t *wall_ns, int max) {
    int n = S.n_sym < max ? S.n_sym : max;
    memcpy(wall_ns, S.sym_wall, n * sizeof *wall_ns);
    return n;
}

/* ---------- mode ---------- */

static bool in_night_window(void) {
    time_t t = (time_t)(plat_wall_ns() / NS);
    struct tm tm;
    localtime_r(&t, &tm);
    int a = g_settings.night_start_h, b = g_settings.night_end_h, h = tm.tm_hour;
    return a <= b ? (h >= a && h < b) : (h >= a || h < b);
}

static app_mode_t mode_target(uint64_t now, uint32_t *hold_s) {
    *hold_s = 0;
    if (g_settings.night == NIGHT_ON) return MODE_NIGHT;
    if (g_settings.night == NIGHT_AUTO && in_night_window() && posture_now() == POSTURE_LYING &&
        posture_since_s() >= 600)
        return MODE_NIGHT;
    return MODE_REST;
}

static void mode_tick(uint64_t now) {
    uint32_t hold;
    app_mode_t t = mode_target(now, &hold);
    if (t != S.cand) {
        S.cand = t;
        S.cand_since = now;
    }
    if (t != S.mode && now - S.cand_since >= (uint64_t)hold * NS) S.mode = t;
}

app_mode_t app_mode(void) { return S.mode; }

const char *app_mode_name_fi(app_mode_t m) {
    switch (m) {
    case MODE_NIGHT: return "yö";
    default: return "lepo";
    }
}

/* ---------- tick ---------- */

void app_tick(void) {
    uint64_t mono = now_ns();
    stats_tick(mono);
    if (g_app.bpm > S.peak_idle && !recorder_active()) S.peak_idle = g_app.bpm;
    mode_tick(mono);

    if (app_autostart_countdown() == 0) app_record_start(false);

    if (recorder_active() && plat_storage_free_bytes() < STORAGE_RESERVE) {
        app_record_stop("storage full");
        S.stop_sum.storage_full = true;
    }
    /* battery empty: the one time the device stops a recording without asking */
    int db = plat_device_battery_pct();
    if (!S.battery_empty && db >= 0 && db <= OH_BATTERY_EMPTY && !plat_device_charging() && !plat_usb_power()) {
        S.battery_empty = true;
        S.battery_had_rec = recorder_active();
        S.battery_saved = app_record_stop("battery empty");
    }
    recorder_poll();
}

/* ---------- RR / HRV ---------- */

float app_last_rr_ms(void) {
    uint32_t c = g_app.rr_count;
    return c ? g_app.rr_ms[(c - 1) % APP_RR_RING] : NAN;
}

/* Beats in the last window_s seconds. */
static int rr_window(double window_s, float *out, int max) {
    uint32_t c = g_app.rr_count;
    if (!c) return 0;
    uint64_t now = now_ns(), w = (uint64_t)(window_s * 1e9);
    int n = 0;
    uint32_t avail = c < APP_RR_RING ? c : APP_RR_RING;
    for (uint32_t k = 0; k < avail && n < max; k++) {
        uint32_t i = (c - avail + k) % APP_RR_RING;
        if (now - g_app.rr_t_ns[i] > w) continue;
        out[n++] = g_app.rr_ms[i];
    }
    return n;
}

float app_rmssd_ms(double window_s) {
    float rr[APP_RR_RING];
    int n = rr_window(window_s, rr, APP_RR_RING);
    double s = 0;
    int m = 0;
    for (int i = 1; i < n; i++) {
        if (rr[i] < 300 || rr[i] > 2000 || rr[i - 1] < 300 || rr[i - 1] > 2000) continue;
        /* skip ectopic jumps (>20 %) so one extra beat does not dominate HRV */
        if (fabsf(rr[i] - rr[i - 1]) > 0.2f * rr[i - 1]) continue;
        double d = rr[i] - rr[i - 1];
        s += d * d;
        m++;
    }
    return m >= 10 ? (float)sqrt(s / m) : NAN;
}

float app_sdnn_ms(double window_s) {
    float rr[APP_RR_RING];
    int n = rr_window(window_s, rr, APP_RR_RING);
    if (n < 10) return NAN;
    double mean = 0, var = 0;
    for (int i = 0; i < n; i++) mean += rr[i];
    mean /= n;
    for (int i = 0; i < n; i++) var += (rr[i] - mean) * (rr[i] - mean);
    return (float)sqrt(var / (n - 1));
}

double app_hours_left(void) {
    uint64_t free_b = plat_storage_free_bytes();
    free_b = free_b > STORAGE_RESERVE ? free_b - STORAGE_RESERVE : 0;
    double rate = DEFAULT_BYTES_PER_S;
    if (recorder_active()) {
        double secs = (now_ns() - recorder_started_mono_ns()) / 1e9;
        if (secs > 120 && recorder_bytes_written() > 0) rate = recorder_bytes_written() / secs;
    }
    return free_b / rate / 3600.0;
}
