#include "settings.h"

#include <stddef.h>
#include <string.h>

#include "platform.h"

#define SETTINGS_MAGIC 0x4F48424Eu  /* "OHBN" */
#define SETTINGS_VERSION 1u

settings_t g_settings;

void settings_defaults(settings_t *s) {
    memset(s, 0, sizeof *s);
    s->magic = SETTINGS_MAGIC;
    s->version = SETTINGS_VERSION;
    s->hr_max = 190;
    s->auto_record = true;
    s->night = NIGHT_AUTO;
    s->night_start_h = 22;
    s->night_end_h = 7;
    s->brightness_pct = 60;
    s->screen_timeout_s = 20;
    s->lock_after_s = 10;
    s->sun_mode = false;
    s->profile = PROFILE_AUTO;
    s->scene = SCENE_DUSK;
}

void settings_load(void) {
    settings_t s;
    memset(&s, 0, sizeof s);
    /* older blobs end before symptom_marks or scene; missing fields get their defaults */
    bool full = plat_settings_load(&s, sizeof s);
    if (!full) s.scene = SCENE_DUSK;   /* overwritten if the blob has it */
    if ((full || plat_settings_load(&s, offsetof(settings_t, battery_died)) || plat_settings_load(&s, offsetof(settings_t, scene)) || plat_settings_load(&s, offsetof(settings_t, symptom_marks))) && s.magic == SETTINGS_MAGIC && s.version == SETTINGS_VERSION &&
        s.hr_max >= 120 && s.hr_max <= 230) {
        s.strap_address[sizeof s.strap_address - 1] = 0;
        s.strap_name[sizeof s.strap_name - 1] = 0;
        if (!strcmp(s.strap_address, "demo")) s.strap_address[0] = s.strap_name[0] = 0;   /* older builds listed it as a strap */
        if (s.scene < SCENE_FLAT || s.scene > SCENE_LAKE) s.scene = SCENE_DUSK;
        g_settings = s;
    } else {
        settings_defaults(&g_settings);
    }
}

void settings_save(void) { plat_settings_save(&g_settings, sizeof g_settings); }
