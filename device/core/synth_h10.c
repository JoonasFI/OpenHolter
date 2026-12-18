#include "synth_h10.h"

#include <math.h>
#include <string.h>

#include "pmd.h"

#define TRUE_FS 130.04      /* the H10 crystal is never exactly 130 Hz */
#define ECG_PER_FRAME 73
#define ACC_FS 50.0
#define ACC_PER_FRAME 36
#define MAX_BEATS 32

typedef struct { double t; char kind; } beat_t;

static struct {
    h10_notify_cb cb;
    void *user;
    uint64_t sensor0;     /* PMD-epoch ns at t = 0 */
    uint64_t rng;
    beat_t beats[MAX_BEATS];
    int n_beats;
    long ecg_i;           /* next ECG sample index */
    int32_t ecg_buf[ECG_PER_FRAME];
    int ecg_n;
    long acc_i;
    int32_t acc_buf[ACC_PER_FRAME][3];
    int acc_n;
    double next_hr_t;
    double last_hr_t;
    bool contact;
    bool force_v;
    double hr_phase;
    int bigeminy_left;
    double ex, ex_target, ex_t;
    int activity;   /* 0 still, 1 walk, 2 run */
    bool lying;
} S;

static double urand(void) {
    S.rng ^= S.rng << 13;
    S.rng ^= S.rng >> 7;
    S.rng ^= S.rng << 17;
    return (S.rng >> 11) * (1.0 / 9007199254740992.0);
}

static double nrand(void) {
    double u = urand() + 1e-12, v = urand();
    return sqrt(-2.0 * log(u)) * cos(2 * M_PI * v);
}

static double gauss(double t, double mu, double w, double a) {
    double d = (t - mu) / w;
    return a * exp(-0.5 * d * d);
}

/* ECG of one beat in µV, t relative to the R peak (s). */
static double beat_wave(double t, char kind, double rr) {
    double qt = 0.28 * sqrt(rr > 0.4 ? rr : 0.4);
    if (kind == 'V')
        return gauss(t, -0.01, 0.032, 1500) + gauss(t, 0.06, 0.03, -650) + gauss(t, qt + 0.05, 0.075, -420);
    return gauss(t, -0.17, 0.024, 110) + gauss(t, -0.028, 0.009, -110) + gauss(t, 0.0, 0.011, 1250) +
           gauss(t, 0.03, 0.011, -320) + gauss(t, qt, 0.055, 290);
}

static double base_rr(double t) {
    /* exercise eases in and out over ~40 s, like a real heart */
    if (t > S.ex_t) {
        S.ex += (S.ex_target - S.ex) * (1 - exp(-(t - S.ex_t) / 40.0));
        S.ex_t = t;
    }
    double hr = 64 + 6 * sin(t / 300 + S.hr_phase) + 2.5 * sin(2 * M_PI * t / 900) + S.ex;
    double rr = 60.0 / hr;
    double rsa = 0.045 * 60 / (60 + S.ex);  /* respiratory sinus arrhythmia fades with effort */
    return rr * (1 + rsa * sin(2 * M_PI * 0.24 * t));
}

static void push_beat(double t, char kind) {
    if (S.n_beats == MAX_BEATS) {
        memmove(S.beats, S.beats + 1, sizeof(beat_t) * (MAX_BEATS - 1));
        S.n_beats--;
    }
    S.beats[S.n_beats++] = (beat_t){t, kind};
}

static void extend(double until) {
    while (S.beats[S.n_beats - 1].t < until) {
        beat_t last = S.beats[S.n_beats - 1];
        double rr = base_rr(last.t);
        if (last.kind == 'V') { /* compensatory pause */
            double prev = S.n_beats > 1 ? S.beats[S.n_beats - 2].t : last.t - rr;
            double a = last.t + rr * 1.15, b = prev + 2 * rr;
            push_beat(a > b ? a : b, 'N');
            continue;
        }
        bool want_v = (S.ex < 20 && urand() < 0.012) || S.force_v;
        if (S.bigeminy_left > 0) want_v = (S.bigeminy_left-- % 2) == 0;
        else if (urand() < 0.0015) S.bigeminy_left = 8;
        S.force_v = false;
        if (want_v) push_beat(last.t + rr * (0.58 + 0.14 * urand()), 'V');
        else push_beat(last.t + rr * (1 + 0.008 * nrand()), 'N');
    }
}

static int32_t ecg_sample(double t) {
    extend(t + 2);
    double x = 0;
    for (int i = 0; i < S.n_beats; i++) {
        double d = t - S.beats[i].t;
        if (d < -0.35 || d > 0.75) continue;
        double rr = i > 0 ? S.beats[i].t - S.beats[i - 1].t : 0.9;
        x += beat_wave(d, S.beats[i].kind, rr);
    }
    x += 70 * sin(2 * M_PI * 0.24 * t + 1.0) + 25 * sin(2 * M_PI * 0.05 * t);
    x += 14 * nrand();
    if (!S.contact) x = 4 * nrand();
    return (int32_t)lround(x);
}

static void emit(h10_notify_t k, const uint8_t *d, size_t n) {
    if (S.cb) S.cb(k, d, n, S.user);
}

void synth_h10_init(uint32_t seed, uint64_t start_wall_ns, h10_notify_cb cb, void *user) {
    memset(&S, 0, sizeof S);
    S.cb = cb;
    S.user = user;
    S.rng = 0x9E3779B97F4A7C15ULL ^ seed;
    S.sensor0 = start_wall_ns > PMD_EPOCH_UNIX_NS ? start_wall_ns - PMD_EPOCH_UNIX_NS : 0;
    S.beats[0] = (beat_t){0.4, 'N'};
    S.n_beats = 1;
    S.contact = true;
    S.hr_phase = urand() * 6.28;
    S.next_hr_t = 1.0;
}

void synth_h10_advance(double t) {
    uint8_t buf[512];
    while ((S.ecg_i + 1) / TRUE_FS <= t) {
        double ts = S.ecg_i / TRUE_FS;
        S.ecg_buf[S.ecg_n++] = ecg_sample(ts);
        S.ecg_i++;
        if (S.ecg_n == ECG_PER_FRAME) {
            size_t n = pmd_encode_ecg(buf, S.sensor0 + (uint64_t)(ts * 1e9), S.ecg_buf, S.ecg_n);
            emit(H10_NOTIFY_PMD, buf, n);
            S.ecg_n = 0;
        }
    }
    while ((S.acc_i + 1) / ACC_FS <= t) {
        double ts = S.acc_i / ACC_FS;
        int32_t *a = S.acc_buf[S.acc_n];
        if (S.lying) {
            /* lying supine, strap slightly tilted; chest rise with breathing */
            a[0] = (int32_t)lround(120 + 6 * nrand());
            a[1] = (int32_t)lround(-180 + 6 * nrand());
            a[2] = (int32_t)lround(975 + 12 * sin(2 * M_PI * 0.24 * ts) + 6 * nrand());
        } else {
            /* upright: gravity along the strap's x axis (assumed, check on the real H10);
             * walking ~1.8 steps/s, running ~2.7 steps/s with much larger impacts */
            double f = S.activity == 2 ? 2.7 : 1.8, amp = S.activity == 2 ? 650 : S.activity == 1 ? 180 : 0;
            double step = amp * (0.6 * sin(2 * M_PI * f * ts) + 0.4 * sin(4 * M_PI * f * ts));
            a[0] = (int32_t)lround(-985 - step + 8 * nrand());
            a[1] = (int32_t)lround(60 + 0.3 * step * sin(M_PI * f * ts) + 8 * nrand());
            a[2] = (int32_t)lround(140 + 0.25 * step + 8 * nrand());
        }
        S.acc_n++;
        S.acc_i++;
        if (S.acc_n == ACC_PER_FRAME) {
            size_t n = pmd_encode_acc(buf, S.sensor0 + (uint64_t)(ts * 1e9), (const int32_t(*)[3])S.acc_buf, S.acc_n);
            emit(H10_NOTIFY_PMD, buf, n);
            S.acc_n = 0;
        }
    }
    while (S.next_hr_t <= t) {
        double t1 = S.next_hr_t, t0 = S.last_hr_t;
        extend(t1 + 2);
        float rr[8];
        int n_rr = 0;
        for (int i = 1; i < S.n_beats && n_rr < 8; i++)
            if (S.beats[i].t > t0 && S.beats[i].t <= t1)
                rr[n_rr++] = (float)((S.beats[i].t - S.beats[i - 1].t) * 1000.0);
        int bpm = (int)lround(60.0 / base_rr(t1));
        size_t n = hr_encode(buf, S.contact ? bpm : 0, S.contact ? rr : NULL, S.contact ? n_rr : 0, S.contact);
        emit(H10_NOTIFY_HR, buf, n);
        S.last_hr_t = t1;
        S.next_hr_t += 1.0;
    }
}

void synth_h10_set_contact(bool on) { S.contact = on; }
bool synth_h10_contact(void) { return S.contact; }
void synth_h10_force_ves(void) { S.force_v = true; }
void synth_h10_set_exercise(double extra_bpm) { S.ex_target = extra_bpm; }
double synth_h10_exercise(void) { return S.ex_target; }

void synth_h10_set_activity(int a) { S.activity = a; }
int synth_h10_activity(void) { return S.activity; }
void synth_h10_set_lying(bool on) { S.lying = on; }
bool synth_h10_lying(void) { return S.lying; }
