/* Application state shared by the strap link, the recorder and the UI.
 * Everything that arrives from the strap goes through app_on_notify(). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "activity.h"
#include "recorder.h"

#define APP_ECG_RING 2048  /* power of two */
#define APP_RR_RING 256
#define APP_TL_SLOTS 96    /* 24 h timeline in 15 min slots, slot 0 = 00:00–00:15 local */
#define APP_MAX_SYMPTOMS 64

typedef enum { LINK_SEARCHING, LINK_CONNECTING, LINK_STREAMING } link_state_t;

/* What the live screen should look like, chosen by app_tick(). Activity is not told
 * apart (the recording is the same whatever you do), so there are only day and night. */
typedef enum { MODE_REST = 0, MODE_NIGHT } app_mode_t;

typedef enum { TL_NONE = 0, TL_RECORDED = 1, TL_GAP = 2 } tl_state_t;

typedef struct {
    link_state_t link;
    rec_device_t strap;          /* name, address, battery (strap battery %) */
    int rssi;
    uint64_t link_since_ns;      /* mono, when link entered its current state */

    bool contact;
    uint64_t contact_since_ns;   /* mono; 0 when no contact */
    int bpm;                     /* from the strap's HR notification */

    /* ECG in µV; ecg_count is the total number of samples ever received */
    int32_t ecg[APP_ECG_RING];
    volatile uint32_t ecg_count;

    /* RR intervals from the HR notifications, for RR / HRV */
    float rr_ms[APP_RR_RING];
    uint64_t rr_t_ns[APP_RR_RING];
    volatile uint32_t rr_count;

    int32_t acc_mg[3];           /* latest accelerometer sample */
    uint32_t beats_total;
} app_state_t;

extern app_state_t g_app;

/* Statistics of the session being recorded (or the last one after it stopped). */
typedef struct {
    char id[24];
    uint32_t secs;               /* duration */
    int hr_min, hr_max, hr_mean; /* 0 if no data */
    int symptoms;
    int gaps;                    /* number of gaps (no contact or no link) >= 5 s */
    uint32_t gap_secs;           /* total */
    uint32_t zone_secs[6];       /* time per zone 0..5 (0 = below zone 1) */
    bool storage_full;           /* stopped because storage ran out */
    char end_reason[32];
} rec_summary_t;

void app_init(void);
void app_link_up(const rec_device_t *strap);
void app_link_down(const char *reason);
/* kind: 1 = PMD data notification, 2 = Heart Rate Measurement notification */
void app_on_notify(int kind, const uint8_t *data, size_t len);
void app_tick(void);    /* once per second: stats, gaps, timeline, auto-record, mode, storage */

/* Demo strap: an invented ECG for showing the device without a Polar H10. Never saved: off
 * after a restart. It records only when started by hand. false: a recording is running. */
bool app_demo(void);
bool app_demo_set(bool on);

/* Recording */
bool app_record_start(bool manual);
bool app_resume(void);   /* at boot, after settings_load: continue an interrupted recording */
bool app_record_stop(const char *reason);   /* true: a recording ran and was saved */
/* True once after a recording stopped for any reason (user, storage full, ...);
 * fills *out with the final summary. The UI polls this to show the summary sheet. */
bool app_take_stop_event(rec_summary_t *out);
/* Device battery at OH_BATTERY_EMPTY: any recording was stopped and closed; the UI says so
 * and switches the board off. *had_recording: a recording was running;
 * *saved: its files were closed without errors. */
bool app_battery_empty(bool *had_recording, bool *saved);
/* The user switches the board off: closes a running recording and starts no new one.
 * Returns true if a recording was running and its files were closed. app_power_off_failed() allows recording again. */
bool app_power_off_prepare(void);
void app_power_off_failed(void);
rec_summary_t app_summary(void);             /* live summary of the current session */

/* Auto-record: counts down while contact is steady. -1 = no countdown running,
 * otherwise seconds until it starts. Cancel suppresses it until contact is lost. */
int app_autostart_countdown(void);
void app_autostart_cancel(void);

/* Warnings to show before a recording starts, one per line, Finnish.
 * Returns the number of warnings (0 = none): strap battery < 20 %, storage < 8 h,
 * device battery < 20 % and not charging. */
int app_start_warnings(char *buf, size_t n);

/* Symptoms: returns the ordinal of this mark in the session (1, 2, ...) or 0 if not
 * recording. Undo removes the most recent mark if it is at most 5 s old. */
int app_mark_symptom(void);
bool app_undo_symptom(void);
int app_symptom_times(uint64_t *wall_ns, int max);   /* this session, oldest first */

/* Gaps while recording: no skin contact or no link. */
bool app_in_gap(void);
uint32_t app_gap_secs(void);                 /* length of the current gap, 0 if none */

/* 24 h timeline for the rim: state of each 15 min slot today (rolling 24 h). */
tl_state_t app_timeline(int slot);

/* Heart-rate zones (five-zone model, % of g_settings.hr_max). */
int app_hr_pct(int bpm);
int app_zone(int bpm);                       /* 0 = below 50 %, 1..5 */
int app_hr_peak(void);                       /* this session (or since boot if idle) */

/* Mode chosen for the live screen. */
app_mode_t app_mode(void);
const char *app_mode_name_fi(app_mode_t m);  /* "lepo", "yö" */

float app_last_rr_ms(void);                  /* NAN if none */
float app_rmssd_ms(double window_s);         /* NAN if too few beats */
float app_sdnn_ms(double window_s);
double app_hours_left(void);                 /* storage estimate in hours */
