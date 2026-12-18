/* Activity and posture from the H10 accelerometer (50 Hz, mG). */
#pragma once
#include <stdint.h>

typedef enum { ACT_UNKNOWN = 0, ACT_STILL, ACT_WALK, ACT_RUN } activity_t;
typedef enum { POSTURE_UNKNOWN = 0, POSTURE_UPRIGHT, POSTURE_LYING } posture_t;

void activity_reset(void);
void activity_feed(const int32_t (*mg)[3], int n);   /* called for every ACC frame */
activity_t activity_now(void);
posture_t posture_now(void);
uint32_t activity_since_s(void);   /* seconds in the current activity */
uint32_t posture_since_s(void);
const char *activity_name_fi(activity_t a);   /* "paikallaan", "kävely", "juoksu", "" */
