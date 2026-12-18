/* Synthetic Polar H10: emits byte-identical PMD (ECG 130 Hz, ACC 50 Hz) and
 * Heart Rate notifications, so the whole pipeline runs without the strap.
 * The beat model is a C port of OpenHolter's openholter/simulator.py. Test data only. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { H10_NOTIFY_PMD = 1, H10_NOTIFY_HR = 2 } h10_notify_t;
typedef void (*h10_notify_cb)(h10_notify_t kind, const uint8_t *data, size_t len, void *user);

void synth_h10_init(uint32_t seed, uint64_t start_wall_ns, h10_notify_cb cb, void *user);
/* Emit every notification due up to t seconds since init. */
void synth_h10_advance(double t);
void synth_h10_set_contact(bool on);
bool synth_h10_contact(void);
void synth_h10_force_ves(void);
/* exercise: heart rate eases towards rest + extra_bpm (0 = rest) */
void synth_h10_set_exercise(double extra_bpm);
double synth_h10_exercise(void);
/* accelerometer: 0 still, 1 walking, 2 running; lying = supine (gravity on z) */
void synth_h10_set_activity(int a);
int synth_h10_activity(void);
void synth_h10_set_lying(bool on);
bool synth_h10_lying(void);
