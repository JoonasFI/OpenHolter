/* User settings, persisted with plat_settings_save(). */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { NIGHT_AUTO = 0, NIGHT_ON, NIGHT_OFF } night_pref_t;
typedef enum { PROFILE_AUTO = 0, PROFILE_HOLTER, PROFILE_TRAINING } profile_pref_t;
/* Background, the same choices as in the apps (an own photo is apps only). */
typedef enum { SCENE_FLAT = 0, SCENE_DUSK, SCENE_LAKE } scene_pref_t;

typedef struct {
    uint32_t magic, version;
    int hr_max;               /* 190 */
    bool auto_record;         /* true */
    night_pref_t night;       /* NIGHT_AUTO */
    int night_start_h;        /* 22 */
    int night_end_h;          /* 7 */
    int brightness_pct;       /* 60 */
    int screen_timeout_s;     /* 20; 0 = never off */
    int lock_after_s;         /* 10 */
    bool sun_mode;            /* false */
    profile_pref_t profile;   /* PROFILE_AUTO */
    char strap_address[24];   /* paired strap, "" = none */
    char strap_name[40];
    int symptom_marks;        /* 0; counts to 5, then the symptom button is a plain "+" */
    scene_pref_t scene;       /* SCENE_DUSK */
    bool battery_died;        /* the last recording ended because the battery ran out; told once at boot */
} settings_t;

extern settings_t g_settings;

void settings_defaults(settings_t *s);
void settings_load(void);     /* defaults if nothing stored or the blob is stale */
void settings_save(void);
