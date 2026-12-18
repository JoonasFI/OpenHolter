/* Background scene behind the UI: the same "Iltarusko" (dusk) and "Järvi" (lake) images
 * as the web and iPhone apps, in the dark theme's colours on black.
 *
 *  - computed once per choice from the design tokens (oh_tokens.h), not stored as an asset:
 *    blurred colour fields, 4×4 ordered dither, RGB565, 466×466 (434 kB each)
 *  - two versions: full (pages, sheets) and live (dimmer towards the middle, where the
 *    number and the ECG are)
 *  - visible only while the device is unlocked; fades to black when it locks, so nothing
 *    static stays lit for hours (AMOLED wear, battery)
 *  - normal theme only: night and sun stay black
 */
#include <math.h>
#include <string.h>

#include "oh_tokens.h"
#include "ui_int.h"

#define W SCR
#define FADE_OUT_MS 900

static uint16_t *buf_full, *buf_live;
static lv_image_dsc_t dsc_full, dsc_live;
static int built_scene = -1;
static lv_obj_t *img;
static bool awake = true;
static int32_t cur_opa = LV_OPA_COVER;

typedef struct { float r, g, b; } rgb_t;

static rgb_t hexc(uint32_t h) { return (rgb_t){(h >> 16 & 255) / 255.f, (h >> 8 & 255) / 255.f, (h & 255) / 255.f}; }
static void over(rgb_t *d, rgb_t c, float a) {
    if (a <= 0) return;
    if (a > 1) a = 1;
    d->r += (c.r - d->r) * a;
    d->g += (c.g - d->g) * a;
    d->b += (c.b - d->b) * a;
}

/* A uniform ellipse blurred with a Gaussian, approximated by a Gaussian of the same mass.
 * Units are the apps' 1000×1000 scene. */
static float blob(float x, float y, float cx, float cy, float rx, float ry, float sigma) {
    float sx = sqrtf(rx * rx / 4 + sigma * sigma), sy = sqrtf(ry * ry / 4 + sigma * sigma);
    float peak = rx * ry / (2 * sx * sy);
    if (peak > 1) peak = 1;
    float dx = (x - cx) / sx, dy = (y - cy) / sy;
    return peak * expf(-0.5f * (dx * dx + dy * dy));
}

/* A full-width band from y0 to y0 + h, blurred vertically. */
static float band(float y, float y0, float h, float sigma) {
    return 0.5f * (erff((y - y0) / (sigma * 1.41421356f)) - erff((y - y0 - h) / (sigma * 1.41421356f)));
}

static rgb_t scene_px(int scene, float x, float y) {
    const float o = 0.55f;   /* the dark theme's strength in the apps */
    rgb_t d = {0, 0, 0};
    if (scene == SCENE_LAKE) {
        static const struct { float y, h, a; uint32_t c; } B[] = {
            {300, 220, .42f, OH_SCENE_HRV},   {520, 90, .75f, OH_SCENE_POSTURE_HI}, {600, 70, .07f, OH_SCENE_TEXT},
            {650, 200, .40f, OH_SCENE_HEART}, {840, 120, .22f, OH_SCENE_HRV}};
        for (unsigned i = 0; i < sizeof B / sizeof B[0]; i++) over(&d, hexc(B[i].c), B[i].a * o / .55f * band(y, B[i].y, B[i].h, 70));
    } else {   /* dusk: two large colour fields and a faint diagonal light */
        over(&d, hexc(OH_SCENE_HEART), o * blob(x, y, 80, 60, 620, 440, 160));
        over(&d, hexc(OH_SCENE_HRV), o * .9f * blob(x, y, 980, 980, 640, 460, 160));
        over(&d, hexc(OH_SCENE_BREATH), o * .45f * blob(x, y, 960, 200, 300, 240, 160));
        float t = (x / 1000 + 1 - y / 1000) / 2, l = 1 - fabsf(t - .5f) / .15f;
        over(&d, hexc(OH_SCENE_TEXT), .05f * (l > 0 ? l : 0));
    }
    return d;
}

static void render(int scene) {
    static const uint8_t BAYER[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    if (!buf_full) buf_full = lv_malloc(W * W * 2);
    if (!buf_live) buf_live = lv_malloc(W * W * 2);
    if (!buf_full || !buf_live) return;
    for (int py = 0; py < W; py++) {
        for (int px = 0; px < W; px++) {
            rgb_t c = scene_px(scene, (px + .5f) * 1000.f / W, (py + .5f) * 1000.f / W);
            /* live: dimmer towards the middle, smoothly (no visible edge) */
            float dx = px - W / 2.f, dy = py - W / 2.f, u = sqrtf(dx * dx + dy * dy) / 240.f;
            if (u > 1) u = 1;
            float k = .3f + .7f * u * u * (3 - 2 * u);
            float t = BAYER[(py & 3) * 4 + (px & 3)] / 16.f - .47f;
            for (int v = 0; v < 2; v++) {
                float m = v ? k : 1;
                int r = (int)lroundf(c.r * m * 31 + t), g = (int)lroundf(c.g * m * 63 + t), b = (int)lroundf(c.b * m * 31 + t);
                r = r < 0 ? 0 : r > 31 ? 31 : r;
                g = g < 0 ? 0 : g > 63 ? 63 : g;
                b = b < 0 ? 0 : b > 31 ? 31 : b;
                (v ? buf_live : buf_full)[py * W + px] = (uint16_t)(r << 11 | g << 5 | b);
            }
        }
    }
    for (int v = 0; v < 2; v++) {
        lv_image_dsc_t *d = v ? &dsc_live : &dsc_full;
        memset(d, 0, sizeof *d);
        d->header.magic = LV_IMAGE_HEADER_MAGIC;
        d->header.cf = LV_COLOR_FORMAT_RGB565;
        d->header.w = W;
        d->header.h = W;
        d->header.stride = W * 2;
        d->data_size = W * W * 2;
        d->data = (const uint8_t *)(v ? buf_live : buf_full);
    }
    built_scene = scene;
}

static bool active(void) { return T.kind == THEME_NORMAL && g_settings.scene != SCENE_FLAT; }

const lv_image_dsc_t *ui_scene_full(void) { return active() && built_scene == (int)g_settings.scene ? &dsc_full : NULL; }
lv_opa_t ui_scene_opa(void) { return (lv_opa_t)cur_opa; }
/* the image the background shows right now (live or full), NULL if none */
const lv_image_dsc_t *ui_scene_current(void) { return img ? lv_image_get_src(img) : NULL; }

static void opa_cb(void *o, int32_t v) {
    cur_opa = v;
    lv_obj_set_style_image_opa(o, (lv_opa_t)v, 0);
}

void ui_scene_build(lv_obj_t *root) {
    img = NULL;
    if (!active()) return;
    if (built_scene != (int)g_settings.scene) render(g_settings.scene);
    if (built_scene != (int)g_settings.scene) return;   /* out of memory: stay black */
    img = lv_image_create(root);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(img, 0, 0);
    lv_image_set_src(img, ui_current_tile() == 0 ? &dsc_live : &dsc_full);
    cur_opa = awake ? LV_OPA_COVER : LV_OPA_TRANSP;
    lv_obj_set_style_image_opa(img, (lv_opa_t)cur_opa, 0);
}

void ui_scene_set_tile(int tile) {
    if (img) lv_image_set_src(img, tile == 0 ? &dsc_live : &dsc_full);
}

void ui_scene_awake(bool on) {
    if (on == awake) return;
    awake = on;
    if (!img) {
        cur_opa = on ? LV_OPA_COVER : LV_OPA_TRANSP;
        return;
    }
    lv_anim_delete(img, opa_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, img);
    lv_anim_set_exec_cb(&a, opa_cb);
    lv_anim_set_values(&a, cur_opa, on ? LV_OPA_COVER : LV_OPA_TRANSP);
    lv_anim_set_duration(&a, on ? OH_MS_ENTER : FADE_OUT_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}
