/* Activity from the spread of |acc| over a 2 s window, posture from the low-passed
 * gravity direction. Thresholds are first guesses; check them on the real strap.
 *
 * Posture assumes the axis that carries gravity when the wearer stands is UPRIGHT_AXIS
 * (the simulator puts gravity on z). If the H10 turns out to use another axis, change it. */
#include "activity.h"

#include <math.h>
#include <string.h>

#include "platform.h"

#define WIN 100           /* 2 s at 50 Hz */
#define UPRIGHT_AXIS 0
#define STILL_MAX_MG 35.0 /* std of |acc| */
#define WALK_MAX_MG 260.0
#define HOLD_S 4          /* a new activity must persist this long */

static struct {
    float mag[WIN];
    int n, i;
    float g[3];           /* low-passed gravity */
    bool g_init;
    activity_t act, cand;
    uint64_t act_since, cand_since;
    posture_t pos, pcand;
    uint64_t pos_since, pcand_since;
} A;

void activity_reset(void) { memset(&A, 0, sizeof A); }

static void classify(uint64_t now) {
    if (A.n < WIN) return;
    double m = 0, v = 0;
    for (int k = 0; k < WIN; k++) m += A.mag[k];
    m /= WIN;
    for (int k = 0; k < WIN; k++) v += (A.mag[k] - m) * (A.mag[k] - m);
    double sd = sqrt(v / WIN);
    activity_t a = sd < STILL_MAX_MG ? ACT_STILL : sd < WALK_MAX_MG ? ACT_WALK : ACT_RUN;
    if (a != A.cand) { A.cand = a; A.cand_since = now; }
    if (a != A.act && (A.act == ACT_UNKNOWN || now - A.cand_since >= HOLD_S * 1000000000ULL)) {
        A.act = a;
        A.act_since = now;
    }

    double gn = sqrt(A.g[0] * A.g[0] + A.g[1] * A.g[1] + A.g[2] * A.g[2]);
    if (gn < 300) return;
    double up = fabs(A.g[UPRIGHT_AXIS]) / gn;   /* cos of the tilt from upright */
    posture_t p = up > 0.70 ? POSTURE_UPRIGHT : up < 0.45 ? POSTURE_LYING : A.pos;
    if (p == POSTURE_UNKNOWN) p = up >= 0.58 ? POSTURE_UPRIGHT : POSTURE_LYING;
    if (p != A.pcand) { A.pcand = p; A.pcand_since = now; }
    if (p != A.pos && (A.pos == POSTURE_UNKNOWN || now - A.pcand_since >= 10 * 1000000000ULL)) {
        A.pos = p;
        A.pos_since = now;
    }
}

void activity_feed(const int32_t (*mg)[3], int n) {
    uint64_t now = plat_mono_ns();
    for (int k = 0; k < n; k++) {
        float x = (float)mg[k][0], y = (float)mg[k][1], z = (float)mg[k][2];
        A.mag[A.i] = sqrtf(x * x + y * y + z * z);
        A.i = (A.i + 1) % WIN;
        if (A.n < WIN) A.n++;
        if (!A.g_init) { A.g[0] = x; A.g[1] = y; A.g[2] = z; A.g_init = true; }
        const float a = 0.02f;   /* ~1 s time constant */
        A.g[0] += a * (x - A.g[0]);
        A.g[1] += a * (y - A.g[1]);
        A.g[2] += a * (z - A.g[2]);
    }
    classify(now);
}

activity_t activity_now(void) { return A.act; }
posture_t posture_now(void) { return A.pos; }
uint32_t activity_since_s(void) { return A.act ? (uint32_t)((plat_mono_ns() - A.act_since) / 1000000000ULL) : 0; }
uint32_t posture_since_s(void) { return A.pos ? (uint32_t)((plat_mono_ns() - A.pos_since) / 1000000000ULL) : 0; }

const char *activity_name_fi(activity_t a) {
    switch (a) {
    case ACT_STILL: return "paikallaan";
    case ACT_WALK: return "kävely";
    case ACT_RUN: return "juoksu";
    default: return "";
    }
}
