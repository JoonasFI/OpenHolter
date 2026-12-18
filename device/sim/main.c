/* Desktop simulator for the OpenHolter band.
 *
 *   ./build/holter_sim                 interactive SDL window (466×466, round mask)
 *   ./build/holter_sim --shot out.bmp  headless: run N virtual seconds, write a screenshot
 *
 * Keys in the window:
 *   c skin contact on/off     v extra beat (VES)        e still → walk → run → still
 *   l lying on/off            n night mode auto/on/off  s sun mode on/off
 *   d Bluetooth link on/off   u USB cable on/off        b device battery low/normal
 *   w wake (tap / wrist raise)  k lock now              1/2/3 pages
 */
#include <SDL2/SDL.h>
#ifdef __APPLE__
#include <CoreGraphics/CoreGraphics.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "app.h"
#include "settings.h"
#include "lvgl.h"
#include "platform.h"
#include "synth_h10.h"
#include "ui.h"

/* ---------- platform (virtual clock in headless mode) ---------- */

static bool g_virtual;
static uint64_t g_virtual_ns;
static uint64_t g_wall0_ns, g_mono0_ns;
static const char *g_root = "sessions";

static uint64_t real_mono(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + ts.tv_nsec;
}

uint64_t plat_mono_ns(void) { return g_virtual ? g_virtual_ns : real_mono() - g_mono0_ns; }
static int64_t g_clock_offset_s;    /* plat_clock_set() moves the simulated clock */
uint64_t plat_wall_ns(void) { return g_wall0_ns + plat_mono_ns() + (uint64_t)(g_clock_offset_s * 1000000000LL); }
const char *plat_sessions_root(void) { return g_root; }
/* pretend storage: the board has 32 MB flash, ~28 MB left for data */
uint64_t plat_storage_total_bytes(void) { return 28ULL * 1024 * 1024; }
uint64_t plat_storage_free_bytes(void) {
    uint64_t used = recorder_bytes_written();
    return used > plat_storage_total_bytes() ? 0 : plat_storage_total_bytes() - used;
}

static bool g_usb, g_low_batt, g_screen_on = true, g_sdl;
static int g_brightness = 60;
static lv_obj_t *g_dim;   /* SDL only: shows brightness and screen-off */

const char *plat_clock_source(void) { return "tietokoneen kello"; }

static void dim_update(void) {
    if (!g_dim) return;
    /* 60 % and above look normal on a monitor; below that darken along a curve that
     * reaches black at 0 %, so the device's dimming and fades are visible in the window
     * without making low settings (night 25 %) unreadable */
    float k = g_brightness >= 60 ? 0.0f : 1.0f - g_brightness / 60.0f;
    int opa = !g_screen_on ? 255 : (int)(255 * k * k);
    if (g_screen_on && getenv("OH_SIM_NODIM")) opa = 0;   /* shots of low-brightness views */
    lv_obj_set_style_bg_opa(g_dim, (lv_opa_t)opa, 0);
}
void plat_set_brightness(int pct) {
    g_brightness = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    dim_update();
}
void plat_display_power(bool on) {
    if (on != g_screen_on) printf("display %s\n", on ? "on" : "off");
    g_screen_on = on;
    dim_update();
}
static int g_batt = -2;   /* --batt N; -2 = not given */
int plat_device_battery_pct(void) { return g_batt > -2 ? g_batt : g_low_batt ? 14 : 74; }
static bool g_away;   /* --away: the computer has the disk */
bool plat_storage_available(void) { return !g_away; }
static bool g_clock_valid = true;   /* --clock-unset: as after a power loss */
bool plat_clock_valid(void) { return g_clock_valid; }
void plat_clock_set(int64_t unix_s) {
    g_clock_offset_s += unix_s - (int64_t)(plat_wall_ns() / 1000000000ULL);
    g_clock_valid = true;
    printf("clock set: %lld\n", (long long)unix_s);
}
void plat_power_off(void) {
    printf("power off\n");
    exit(0);
}
bool plat_device_charging(void) { return g_usb; }
bool plat_usb_connected(void) { return g_usb; }
bool plat_usb_power(void) { return g_usb; }

/* OH_DUMP=1: list what is visible (labels, buttons) with screen coordinates, to compare
 * the layout with the design prototype */
static void dump_tree(lv_obj_t *o) {
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    if (a.x2 < 0 || a.x1 > 465) return;
    bool lbl = lv_obj_check_type(o, &lv_label_class);
    lv_opa_t bo = lv_obj_get_style_bg_opa(o, 0);
    if (lbl || (bo > 0 && lv_obj_get_child_count(o) > 0 && a.x2 - a.x1 < 400)) {
        lv_color_t tc = lv_obj_get_style_text_color(o, 0), bc = lv_obj_get_style_bg_color(o, 0);
        printf("%-6s %-24.24s x%4d y%4d w%4d h%4d font%3d fg%02X%02X%02X bg%02X%02X%02X/%d\n", lbl ? "label" : "box",
               lbl ? lv_label_get_text(o) : "", (int)a.x1, (int)a.y1, (int)lv_area_get_width(&a), (int)lv_area_get_height(&a),
               (int)lv_font_get_line_height(lv_obj_get_style_text_font(o, 0)), tc.red, tc.green, tc.blue, bc.red, bc.green, bc.blue, bo);
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) dump_tree(lv_obj_get_child(o, (int32_t)i));
}

static char g_settings_path[256] = "holter_settings.bin";
bool plat_settings_load(void *buf, size_t len) {
    FILE *f = fopen(g_settings_path, "rb");
    if (!f) return false;
    bool ok = fread(buf, 1, len, f) == len;
    fclose(f);
    return ok;
}
bool plat_settings_save(const void *buf, size_t len) {
    FILE *f = fopen(g_settings_path, "wb");
    if (!f) return false;
    bool ok = fwrite(buf, 1, len, f) == len;
    fclose(f);
    return ok;
}

/* pretend BLE scan: the simulated strap plus two neighbours */
static bool g_scanning;
void plat_ble_scan(bool on) { g_scanning = on; }
int plat_ble_scan_results(plat_ble_dev_t *out, int max) {
    static const plat_ble_dev_t found[] = {
        {"Polar H10 SIM00001", "simulated", -52},
        {"Polar H10 8A2C41D7", "C4:7A:2C:41:D7:8A", -78},
        {"Polar H10 5B11E0F3", "E8:3B:11:E0:F3:5B", -91},
    };
    if (!g_scanning) return 0;
    /* results appear one by one, like a real scan */
    int n = (int)(plat_mono_ns() / 1500000000ULL % 4);
    if (n > 3) n = 3;
    if (n < 1) n = 1;
    if (n > max) n = max;
    memcpy(out, found, n * sizeof *out);
    return n;
}
static void connect_strap(void);
static bool g_demo;
void plat_ble_select(const char *address) {
    printf("strap selected: %s\n", address);
    g_demo = !strcmp(address, "demo");
    app_link_down("strap changed");
    connect_strap();
}

/* ---------- strap ---------- */

static bool g_link = true;

static void on_notify(h10_notify_t kind, const uint8_t *d, size_t n, void *u) {
    (void)u;
    if (g_link) app_on_notify(kind, d, n);
}

static void connect_strap(void) {
    rec_device_t dev = {.name = "Polar H10 SIM00001", .address = "simulated", .battery = 82};
    if (g_demo) dev = (rec_device_t){.name = "Polar H10 DEMO0001", .address = "demo", .battery = 82};
    g_app.rssi = -52;
    app_link_up(&dev);
}

static void sim_step(void) {
    double t = plat_mono_ns() / 1e9;
    synth_h10_advance(t);
    static double last_tick;
    if (t - last_tick >= 1.0) {
        last_tick = t;
        app_tick();
    }
}

static void sim_timer(lv_timer_t *tm) {
    (void)tm;
    sim_step();
}

static int key_watch(void *ud, SDL_Event *e) {
    (void)ud;
    if (e->type != SDL_KEYDOWN || e->key.repeat) return 0;
    switch (e->key.keysym.sym) {
    case SDLK_c: synth_h10_set_contact(!synth_h10_contact()); break;
    case SDLK_v: synth_h10_force_ves(); break;
    case SDLK_e: {
        int a = (synth_h10_activity() + 1) % 3;
        synth_h10_set_activity(a);
        synth_h10_set_exercise(a == 2 ? 110 : a == 1 ? 35 : 0);
        printf("activity: %s\n", a == 2 ? "run" : a == 1 ? "walk" : "still");
        break;
    }
    case SDLK_l: synth_h10_set_lying(!synth_h10_lying()); printf("lying: %d\n", synth_h10_lying()); break;
    case SDLK_n:
        g_settings.night = (g_settings.night + 1) % 3;
        settings_save();
        printf("night: %s\n", g_settings.night == NIGHT_ON ? "on" : g_settings.night == NIGHT_OFF ? "off" : "auto");
        break;
    case SDLK_s: g_settings.sun_mode = !g_settings.sun_mode; settings_save(); break;
    case SDLK_u: g_usb = !g_usb; printf("usb: %d\n", g_usb); break;
    case SDLK_b: g_low_batt = !g_low_batt; break;
    case SDLK_w: ui_wake(); break;
    case SDLK_k: ui_lock_set(true); break;
    case SDLK_d:
        g_link = !g_link;
        if (g_link) connect_strap(); else app_link_down("link lost");
        break;
    case SDLK_1: ui_show_tile(0); break;
    case SDLK_2: ui_show_tile(1); break;
    case SDLK_3: ui_show_tile(2); break;
    default: break;
    }
    return 0;
}

static void close_session(void) {
    if (recorder_active()) recorder_stop("simulator closed");
}

/* black bezel outside the round glass, simulator only */
static void round_mask(void) {
    lv_obj_t *m = lv_obj_create(lv_layer_sys());
    int r = 330;
    lv_obj_set_size(m, 2 * r, 2 * r);
    lv_obj_center(m);
    lv_obj_set_style_radius(m, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(m, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(m, r - 233, 0);
    lv_obj_set_style_border_color(m, lv_color_hex(0x202326), 0);
    lv_obj_remove_flag(m, LV_OBJ_FLAG_CLICKABLE);
}

/* ---------- headless screenshot ---------- */

static _Alignas(64) uint16_t g_fb[466 * 466];

static uint64_t g_px_flushed;
static uint32_t g_frames;

static void headless_flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    (void)px;
    g_px_flushed += (uint64_t)lv_area_get_width(a) * lv_area_get_height(a);
    if (getenv("OH_SIM_TRACE")) printf("flush t=%u %d,%d..%d,%d\n", (unsigned)(g_virtual_ns / 1000000), (int)a->x1, (int)a->y1, (int)a->x2, (int)a->y2);
    if (lv_display_flush_is_last(d)) g_frames++;
    lv_display_flush_ready(d);
}

static void write_bmp(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int w = 466, h = 466, row = w * 3 + ((4 - (w * 3) % 4) % 4);
    uint32_t size = 54 + row * h;
    uint8_t hd[54] = {'B', 'M'};
    memcpy(hd + 2, &size, 4);
    hd[10] = 54; hd[14] = 40;
    memcpy(hd + 18, &w, 4);
    memcpy(hd + 22, &h, 4);
    hd[26] = 1; hd[28] = 24;
    fwrite(hd, 1, 54, f);
    uint8_t *line = calloc(1, row);
    for (int y = h - 1; y >= 0; y--) {
        for (int x = 0; x < w; x++) {
            uint16_t p = g_fb[y * w + x];
            int dx = x - 233, dy = y - 233;
            bool out = dx * dx + dy * dy > 233 * 233;
            line[3 * x + 0] = out ? 0x26 : (uint8_t)((p & 0x1F) << 3);
            line[3 * x + 1] = out ? 0x23 : (uint8_t)(((p >> 5) & 0x3F) << 2);
            line[3 * x + 2] = out ? 0x20 : (uint8_t)(((p >> 11) & 0x1F) << 3);
        }
        fwrite(line, 1, row, f);
    }
    free(line);
    fclose(f);
}

/* The board's 1.75" round AMOLED: 466 px across ~44.45 mm. */
#define PANEL_MM 44.45

/* Zoom that shows the panel at its physical size on this Mac's main display. */
static float real_size_zoom(void) {
#ifdef __APPLE__
    CGDirectDisplayID d = CGMainDisplayID();
    CGSize mm = CGDisplayScreenSize(d);
    size_t pts = CGDisplayPixelsWide(d);
    if (mm.width > 0 && pts > 0) {
        float pt_per_mm = (float)pts / (float)mm.width;
        printf("display: %.0f mm, %zu points wide -> %.2f points/mm\n", mm.width, pts, pt_per_mm);
        return (float)(PANEL_MM * pt_per_mm / 466.0);
    }
#endif
    fprintf(stderr, "--real-size: cannot read the display size here, using --zoom 0.5\n");
    return 0.5f;
}

/* ---------- window ----------
 * Our own SDL window instead of LVGL's SDL driver: it is created HiDPI-aware, so on a
 * Retina Mac the 466 px frame is drawn into the window's real pixels (e.g. 450 px at
 * --real-size) with smooth scaling, instead of being squeezed into 225 px with
 * nearest-neighbour and blown up again by macOS. LVGL renders into g_fb (RGB565). */

static SDL_Window *g_win;
static SDL_Renderer *g_ren;
static SDL_Texture *g_tex;
static float g_zoom = 1.0f;
static int32_t g_mx, g_my;
static bool g_mdown;

static void window_flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    (void)a;
    (void)px;
    if (lv_display_flush_is_last(d)) {
        SDL_UpdateTexture(g_tex, NULL, g_fb, 466 * 2);
        SDL_RenderClear(g_ren);
        SDL_RenderCopy(g_ren, g_tex, NULL, NULL);
        SDL_RenderPresent(g_ren);
    }
    lv_display_flush_ready(d);
}

static void window_pointer(lv_indev_t *i, lv_indev_data_t *data) {
    (void)i;
    data->point.x = g_mx;
    data->point.y = g_my;
    data->state = g_mdown ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void window_open(float zoom) {
    g_zoom = zoom;
    SDL_Init(SDL_INIT_VIDEO);
    int size = (int)(466 * zoom + 0.5f);
    g_win = SDL_CreateWindow("OpenHolter band", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, size, size,
                             SDL_WINDOW_ALLOW_HIGHDPI);
    int dw, dh;
    g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_ACCELERATED);
    SDL_GetRendererOutputSize(g_ren, &dw, &dh);
    /* whole-number scale: keep pixels sharp; otherwise filter smoothly */
    bool integer = dw % 466 == 0;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, integer ? "nearest" : "best");
    g_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, 466, 466);
    printf("window %d points, %d pixels across (%s scaling)\n", size, dw, integer ? "sharp" : "smooth");
    (void)dh;

    lv_tick_set_cb(SDL_GetTicks);
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, g_fb, NULL, sizeof g_fb, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, window_flush);
    lv_indev_t *in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, window_pointer);
    lv_indev_set_scroll_limit(in, 18);   /* a tap that wobbles stays a tap */
}

/* returns false on quit */
static bool window_events(void) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_QUIT: return false;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
            if (e.button.button == SDL_BUTTON_LEFT) g_mdown = e.type == SDL_MOUSEBUTTONDOWN;
            g_mx = (int32_t)(e.button.x / g_zoom);
            g_my = (int32_t)(e.button.y / g_zoom);
            break;
        case SDL_MOUSEMOTION:
            g_mx = (int32_t)(e.motion.x / g_zoom);
            g_my = (int32_t)(e.motion.y / g_zoom);
            break;
        case SDL_KEYDOWN:
            if (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_q) return false;
            key_watch(NULL, &e);
            break;
        default: break;
        }
    }
    if (g_mx < 0) g_mx = 0;
    if (g_my < 0) g_my = 0;
    if (g_mx > 465) g_mx = 465;
    if (g_my > 465) g_my = 465;
    return true;
}

static void usage(void) {
    puts("holter_sim [--shot out.bmp --seconds N] [--tile 0|1|2] [--record] [--nocontact] [--nolink]\n"
         "           [--activity still|walk|run] [--lying] [--night] [--sun] [--clock HH:MM]\n"
         "           [--ff SECONDS] [--open stop|symptom|summary|warnings|session|pairing|usb|picker|time|time-date|time-ok|lock|toast|more|poweroff|poweroff-yes|settings-end [--open-for MS]]\n"
         "           [--demo] [--usb] [--away] [--lowbatt] [--batt PCT] [--screen-off [--wake-at S]] [--noauto] [--clock-unset] [--learned] [--battery-died] [--batt-drop S] [--scene flat|dusk|lake] [--bench] [--delete-sheet|--delete-newest]\n"
         "           [--root DIR] [--settings FILE] [--real-size | --zoom Z]\n"
         "--real-size shows the window at the panel's physical size (44.5 mm across).\n"
         "--ff runs the strap and recorder SECONDS of virtual time before the UI starts (for the 24 h rim).");
}

int main(int argc, char **argv) {
    const char *shot = NULL, *open_view = NULL, *clock_hm = NULL;
    double seconds = 14, ff = 0;
    int tile = 0, activity = 0;
    bool record = false, nocontact = false, nolink = false, bench = false, lying = false, night = false,
         sun = false, screen_off = false;
    int wake_at = -1;
    uint64_t open_for = 1500;   /* ms from --open to the screenshot */
    bool battery_died = false;
    int batt_drop = -1;   /* headless: the battery hits 2 % after this many seconds */   /* as if the last recording ran out of battery */
    bool learned = false;  /* the symptom button has lost its text */
    const char *scene = NULL;   /* flat | dusk | lake */
    bool demo = false;
    bool noauto = false;   /* turn auto-record off for this run (not saved) */   /* with --screen-off: wake the screen after this many seconds */
    int delete_mode = 0; /* 1 = show the sheet, 2 = delete */
    float zoom = 1.0f;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atof(argv[++i]);
        else if (!strcmp(argv[i], "--tile") && i + 1 < argc) tile = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--record")) record = true;
        else if (!strcmp(argv[i], "--nocontact")) nocontact = true;
        else if (!strcmp(argv[i], "--nolink")) nolink = true;
        else if (!strcmp(argv[i], "--bench")) bench = true;
        else if (!strcmp(argv[i], "--exercise")) activity = 2;
        else if (!strcmp(argv[i], "--activity") && i + 1 < argc) {
            const char *a = argv[++i];
            activity = !strcmp(a, "run") ? 2 : !strcmp(a, "walk") ? 1 : 0;
        }
        else if (!strcmp(argv[i], "--lying")) lying = true;
        else if (!strcmp(argv[i], "--night")) night = true;
        else if (!strcmp(argv[i], "--sun")) sun = true;
        else if (!strcmp(argv[i], "--clock") && i + 1 < argc) clock_hm = argv[++i];
        else if (!strcmp(argv[i], "--ff") && i + 1 < argc) ff = atof(argv[++i]);
        else if (!strcmp(argv[i], "--open") && i + 1 < argc) open_view = argv[++i];
        else if (!strcmp(argv[i], "--usb")) g_usb = true;
        else if (!strcmp(argv[i], "--demo")) demo = true;
        else if (!strcmp(argv[i], "--away")) g_usb = g_away = true;
        else if (!strcmp(argv[i], "--lowbatt")) g_low_batt = true;
        else if (!strcmp(argv[i], "--batt") && i + 1 < argc) g_batt = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--screen-off")) screen_off = true;
        else if (!strcmp(argv[i], "--noauto")) noauto = true;
        else if (!strcmp(argv[i], "--clock-unset")) g_clock_valid = false;
        else if (!strcmp(argv[i], "--open-for") && i + 1 < argc) open_for = (uint64_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--learned")) learned = true;
        else if (!strcmp(argv[i], "--battery-died")) battery_died = true;
        else if (!strcmp(argv[i], "--batt-drop") && i + 1 < argc) batt_drop = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--scene") && i + 1 < argc) scene = argv[++i];
        else if (!strcmp(argv[i], "--wake-at") && i + 1 < argc) wake_at = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--delete-sheet")) delete_mode = 1;
        else if (!strcmp(argv[i], "--delete-newest")) delete_mode = 2;
        else if (!strcmp(argv[i], "--root") && i + 1 < argc) g_root = argv[++i];
        else if (!strcmp(argv[i], "--settings") && i + 1 < argc) snprintf(g_settings_path, sizeof g_settings_path, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--real-size")) zoom = -1.0f;
        else if (!strcmp(argv[i], "--zoom") && i + 1 < argc) zoom = (float)atof(argv[++i]);
        else { usage(); return 2; }
    }

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    g_wall0_ns = (uint64_t)ts.tv_sec * 1000000000ULL + ts.tv_nsec;
    if (clock_hm) {
        /* start the virtual day at this local time (today), so night windows can be shown */
        int hh = 0, mm = 0;
        sscanf(clock_hm, "%d:%d", &hh, &mm);
        time_t t = (time_t)ts.tv_sec;
        struct tm tm;
        localtime_r(&t, &tm);
        tm.tm_hour = hh;
        tm.tm_min = mm;
        tm.tm_sec = 0;
        g_wall0_ns = (uint64_t)mktime(&tm) * 1000000000ULL - (uint64_t)(ff * 1e9);
    }
    g_mono0_ns = real_mono();
    g_virtual = shot != NULL;
    mkdir(g_root, 0755);

    lv_init();
    app_init();
    settings_load();
    if (shot) {
        /* screenshots never depend on the settings file of interactive runs */
        settings_defaults(&g_settings);
    }
    if (night) g_settings.night = NIGHT_ON;
    if (sun) g_settings.sun_mode = true;
    if (learned) g_settings.symptom_marks = 99;
    if (battery_died) g_settings.battery_died = true;
    if (scene) g_settings.scene = !strcmp(scene, "flat") ? SCENE_FLAT : !strcmp(scene, "lake") ? SCENE_LAKE : SCENE_DUSK;
    if (record || noauto) g_settings.auto_record = false;
    if (app_resume()) printf("recording %s resumed\n", recorder_session_id());
    synth_h10_init(7, g_wall0_ns, on_notify, NULL);
    if (nocontact) synth_h10_set_contact(false);
    synth_h10_set_activity(activity);
    synth_h10_set_exercise(activity == 2 ? 110 : activity == 1 ? 35 : 0);
    synth_h10_set_lying(lying);
    if (nolink) g_link = false; else connect_strap();
    if (demo) app_demo_set(true);

    if (shot) {
        uint64_t ms0 = 0;
        if (ff > 0) {
            /* fast-forward the strap and recorder without the UI */
            if (record) { g_virtual_ns = 2000000000ULL; sim_step(); app_record_start(true); }
            for (uint64_t ms = 0; ms < (uint64_t)(ff * 1000); ms += 50) {
                g_virtual_ns = ms * 1000000ULL;
                sim_step();
            }
            ms0 = (uint64_t)(ff * 1000);
        }
        lv_display_t *d = lv_display_create(466, 466);
        lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
        lv_display_set_buffers(d, g_fb, NULL, sizeof g_fb, LV_DISPLAY_RENDER_MODE_DIRECT);
        lv_display_set_flush_cb(d, headless_flush);
        ui_init();
        ui_show_tile(tile);
        uint64_t end = ms0 + (uint64_t)(seconds * 1000);
        uint64_t render_ns = 0, measure_from = ms0 + (uint64_t)(seconds * 1000) / 2;
        uint64_t px0 = 0;
        uint32_t fr0 = 0;
        bool opened = false;
        for (uint64_t ms = ms0; ms < end; ms += 5) {
            g_virtual_ns = ms * 1000000ULL;
            if (record && ms == ms0 + 2000 && !recorder_active()) app_record_start(true);
            if (open_view && !opened && ms + open_for >= end) {
                opened = true;
                if (!ui_debug_open(open_view)) printf("--open %s: not possible now\n", open_view);
            }
            /* nobody touches a headless run: keep it awake and unlocked unless asked */
            if (!screen_off) lv_display_trigger_activity(NULL);
            if (wake_at >= 0 && ms == ms0 + (uint64_t)wake_at * 1000) ui_wake();
            if (batt_drop >= 0 && ms == ms0 + (uint64_t)batt_drop * 1000) g_batt = 2;
            if (ms == measure_from) {
                px0 = g_px_flushed;
                fr0 = g_frames;
                uint32_t a, b, c2, d2;
                ui_debug_ecg_steps(&a, &b, &c2, &d2, true);
            }
            sim_step();
            lv_tick_inc(5);
            uint64_t t0 = real_mono();
            lv_timer_handler();
            if (ms >= measure_from) render_ns += real_mono() - t0;
        }
        if (bench) {
            double secs = (end - measure_from) / 1000.0;
            printf("frames/s %.1f   pixels redrawn/s %.0f k (%.1f full screens/s)   UI CPU %.1f ms per s (Mac)\n",
                   (g_frames - fr0) / secs, (g_px_flushed - px0) / secs / 1000, (g_px_flushed - px0) / secs / (466.0 * 466),
                   render_ns / 1e6 / secs);
            uint32_t uf, um, ux, us;
            ui_debug_ecg_steps(&uf, &um, &ux, &us, false);
            printf("ECG sweep: moved in %u of %u UI frames, %.1f samples per move, largest jump %u samples\n",
                   um, uf, um ? (double)us / um : 0.0, ux);
        }
        if (delete_mode) {
            bool ok = ui_debug_delete_newest(delete_mode == 2);
            printf("delete %s: %s\n", delete_mode == 2 ? "newest" : "sheet", ok ? "ok" : "no finished recording");
            for (int k = 0; k < 100; k++) { lv_tick_inc(5); lv_timer_handler(); }
        }
        printf("mode %s, display %s, %s\n", app_mode_name_fi(app_mode()), g_screen_on ? "on" : "off", ui_locked() ? "locked" : "unlocked");
        lv_obj_invalidate(lv_screen_active());
        lv_refr_now(d);
        if (!g_screen_on) memset(g_fb, 0, sizeof g_fb);
        write_bmp(shot);
        if (getenv("OH_DUMP")) { dump_tree(lv_screen_active()); dump_tree(lv_layer_top()); }
        if (recorder_active()) recorder_stop("simulator exit");
        return 0;
    }

    if (zoom < 0) zoom = real_size_zoom();
    if (zoom <= 0) zoom = 1.0f;
    window_open(zoom);
    atexit(close_session);
    round_mask();
    g_sdl = true;
    g_dim = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(g_dim);
    lv_obj_set_size(g_dim, 466, 466);
    lv_obj_set_style_bg_color(g_dim, lv_color_black(), 0);
    lv_obj_remove_flag(g_dim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_to_index(g_dim, 0);
    ui_init();
    dim_update();
    lv_timer_create(sim_timer, 5, NULL);
    printf("keys: c contact, v extra beat, e still/walk/run, l lying, n night, s sun, d link, u USB,\n"
           "      b low battery, w wake, k lock, 1/2/3 pages, q quit; sessions in ./%s\n", g_root);
    while (window_events()) {
        uint32_t wait = lv_timer_handler();
        if (wait > 10) wait = 10;
        SDL_Delay(wait);
    }
    return 0;   /* atexit closes the recording */
}
