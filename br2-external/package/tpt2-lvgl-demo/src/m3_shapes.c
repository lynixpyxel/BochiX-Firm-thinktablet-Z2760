#include "m3_shapes.h"

#include <math.h>
#include <stdlib.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SMALL_SZ 64
#define LARGE_SZ 168

static lv_image_dsc_t g_small_dsc[M3_SHAPE_COUNT];
static lv_image_dsc_t g_large_dsc[M3_SHAPE_COUNT];

static const char *const g_shape_names[M3_SHAPE_COUNT] = {
    "Circle",
    "Square",
    "Slanted",
    "Arch",
    "Oval",
    "Pill",
    "Triangle",
    "Diamond",
    "Clover 4-Leaf",
    "Flower / Cookie 9",
    "Soft Burst / Star",
    "Sunny / Scallop 12"
};

static const char *const g_shape_mem[M3_SHAPE_COUNT] = {
    "64x64 ARGB ~16 KB",
    "64x64 ARGB ~16 KB",
    "64x64 ARGB ~16 KB",
    "64x64 ARGB ~16 KB",
    "64x64 ARGB ~16 KB",
    "64x64 ARGB ~16 KB",
    "64x64 ARGB ~16 KB",
    "64x64 ARGB ~16 KB",
    "64x64 ARGB ~16 KB",
    "168x168 ARGB ~112 KB",
    "64x64 ARGB ~16 KB",
    "64x64 ARGB ~16 KB"
};

/* Signed-distance / implicit membership test in normalized [-1, 1] x [-1, 1] space */
static bool shape_contains(m3_shape_t shape, float x, float y)
{
    float r = sqrtf(x * x + y * y);
    float a = atan2f(y, x);

    switch (shape) {
    case M3_SHAPE_CIRCLE:
        return r <= 0.84f;

    case M3_SHAPE_SQUARE: {
        /* Rounded squircle-like square (radius 0.24) */
        float qx = fabsf(x) - 0.56f;
        float qy = fabsf(y) - 0.56f;
        float ox = qx > 0.0f ? qx : 0.0f;
        float oy = qy > 0.0f ? qy : 0.0f;
        float inside = (qx > qy ? qx : qy);
        if (inside > 0.0f) inside = 0.0f;
        return (sqrtf(ox * ox + oy * oy) + inside) <= 0.24f;
    }

    case M3_SHAPE_SLANTED: {
        float sx = x + 0.22f * y;
        float qx = fabsf(sx) - 0.54f;
        float qy = fabsf(y) - 0.54f;
        float ox = qx > 0.0f ? qx : 0.0f;
        float oy = qy > 0.0f ? qy : 0.0f;
        float inside = (qx > qy ? qx : qy);
        if (inside > 0.0f) inside = 0.0f;
        return (sqrtf(ox * ox + oy * oy) + inside) <= 0.20f;
    }

    case M3_SHAPE_ARCH: {
        if (y <= 0.0f) {
            return r <= 0.82f;
        }
        float qx = fabsf(x) - 0.54f;
        float qy = y - 0.58f;
        float ox = qx > 0.0f ? qx : 0.0f;
        float oy = qy > 0.0f ? qy : 0.0f;
        float inside = (qx > qy ? qx : qy);
        if (inside > 0.0f) inside = 0.0f;
        return (sqrtf(ox * ox + oy * oy) + inside) <= 0.28f;
    }

    case M3_SHAPE_OVAL:
        return ((x * x) / (0.86f * 0.86f) + (y * y) / (0.68f * 0.68f)) <= 1.0f;

    case M3_SHAPE_PILL: {
        float px = fabsf(x) - 0.34f;
        if (px < 0.0f) px = 0.0f;
        return sqrtf(px * px + y * y) <= 0.52f;
    }

    case M3_SHAPE_TRIANGLE: {
        /* Soft-corner equilateral-like triangle pointing up */
        float ty = y + 0.10f;
        float d1 = -ty - 0.66f;                         /* top / bottom check */
        float d2 = ty - 0.68f;                          /* base */
        float d3 = (0.866f * fabsf(x) - 0.50f * ty) - 0.36f;
        (void)d1;
        float mx = d2 > d3 ? d2 : d3;
        return mx <= 0.06f && ty >= -0.78f;
    }

    case M3_SHAPE_DIAMOND: {
        /* Soft rounded diamond (L1 norm blended with L2) */
        float u = (fabsf(x) + fabsf(y)) * 0.72f + r * 0.28f;
        return u <= 0.84f;
    }

    case M3_SHAPE_CLOVER4: {
        float w = cosf(4.0f * a - (float)M_PI * 0.5f);
        float sgn = w >= 0.0f ? 1.0f : -1.0f;
        float lim = 0.72f + 0.19f * sgn * powf(fabsf(w), 0.85f);
        return r <= lim;
    }

    case M3_SHAPE_COOKIE9: {
        float w = cosf(9.0f * a - (float)M_PI * 0.5f);
        float sgn = w >= 0.0f ? 1.0f : -1.0f;
        float lim = 0.80f + 0.105f * sgn * powf(fabsf(w), 0.90f);
        return r <= lim;
    }

    case M3_SHAPE_SOFT_BURST: {
        float w = cosf(10.0f * a - (float)M_PI * 0.5f);
        float sgn = w >= 0.0f ? 1.0f : -1.0f;
        float lim = 0.76f + 0.165f * sgn * powf(fabsf(w), 1.35f);
        return r <= lim;
    }

    case M3_SHAPE_SUNNY12: {
        float w = cosf(12.0f * a - (float)M_PI * 0.5f);
        float sgn = w >= 0.0f ? 1.0f : -1.0f;
        float lim = 0.82f + 0.088f * sgn * powf(fabsf(w), 0.92f);
        return r <= lim;
    }

    default:
        return r <= 0.84f;
    }
}

static void rasterize_shape(lv_image_dsc_t *dsc, m3_shape_t shape, int size)
{
    uint8_t *buf = calloc((size_t)size * (size_t)size * 4U, 1);
    if (!buf) {
        return;
    }

    /* 4x4 supersampling for crisp anti-aliased edges */
    const float inv_sz = 2.0f / (float)size;
    for (int py = 0; py < size; py++) {
        for (int px = 0; px < size; px++) {
            int hits = 0;
            for (int sy = 0; sy < 4; sy++) {
                float ny = ((float)py + ((float)sy + 0.5f) * 0.25f) * inv_sz - 1.0f;
                for (int sx = 0; sx < 4; sx++) {
                    float nx = ((float)px + ((float)sx + 0.5f) * 0.25f) * inv_sz - 1.0f;
                    if (shape_contains(shape, nx, ny)) {
                        hits++;
                    }
                }
            }
            if (hits > 0) {
                uint8_t alpha = (uint8_t)((hits * 255 + 8) / 16);
                size_t idx = ((size_t)py * (size_t)size + (size_t)px) * 4U;
                /* Pure white RGB with anti-aliased alpha so LVGL recolor tints cleanly */
                buf[idx + 0] = 0xFF; /* B */
                buf[idx + 1] = 0xFF; /* G */
                buf[idx + 2] = 0xFF; /* R */
                buf[idx + 3] = alpha;/* A */
            }
        }
    }

    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_ARGB8888;
    dsc->header.flags = 0;
    dsc->header.w = (uint32_t)size;
    dsc->header.h = (uint32_t)size;
    dsc->header.stride = (uint32_t)(size * 4);
    dsc->header.reserved_2 = 0;
    dsc->data_size = (uint32_t)size * (uint32_t)size * 4U;
    dsc->data = buf;
}

void m3_shapes_init(void)
{
    for (int i = 0; i < M3_SHAPE_COUNT; i++) {
        rasterize_shape(&g_small_dsc[i], (m3_shape_t)i, SMALL_SZ);
        if (i == M3_SHAPE_COOKIE9 || i == M3_SHAPE_CLOVER4 || i == M3_SHAPE_SOFT_BURST ||
            i == M3_SHAPE_SUNNY12 || i == M3_SHAPE_ARCH || i == M3_SHAPE_DIAMOND) {
            rasterize_shape(&g_large_dsc[i], (m3_shape_t)i, LARGE_SZ);
        }
    }
}

const lv_image_dsc_t *m3_shape_get_dsc(m3_shape_t shape, bool large)
{
    if (shape >= M3_SHAPE_COUNT) {
        shape = M3_SHAPE_CIRCLE;
    }
    if (large && g_large_dsc[shape].data != NULL) {
        return &g_large_dsc[shape];
    }
    return &g_small_dsc[shape];
}

const char *m3_shape_name(m3_shape_t shape)
{
    if (shape >= M3_SHAPE_COUNT) return "Circle";
    return g_shape_names[shape];
}

const char *m3_shape_mem_note(m3_shape_t shape)
{
    if (shape >= M3_SHAPE_COUNT) return "";
    return g_shape_mem[shape];
}

lv_obj_t *m3_shape_create(lv_obj_t *parent, m3_shape_t shape, bool large,
                          int32_t display_px, uint32_t hex_color)
{
    const lv_image_dsc_t *dsc = m3_shape_get_dsc(shape, large);
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, dsc);
    lv_image_set_pivot(img, (int32_t)(dsc->header.w / 2), (int32_t)(dsc->header.h / 2));
    if (display_px > 0 && (int32_t)dsc->header.w != display_px) {
        uint32_t scale = (uint32_t)((display_px * 256) / (int32_t)dsc->header.w);
        lv_image_set_scale(img, scale);
    }
    lv_obj_set_style_image_recolor(img, lv_color_hex(hex_color), 0);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    return img;
}

void m3_shape_set(lv_obj_t *img, m3_shape_t shape, bool large, uint32_t hex_color)
{
    const lv_image_dsc_t *dsc = m3_shape_get_dsc(shape, large);
    lv_image_set_src(img, dsc);
    lv_image_set_pivot(img, (int32_t)(dsc->header.w / 2), (int32_t)(dsc->header.h / 2));
    lv_obj_set_style_image_recolor(img, lv_color_hex(hex_color), 0);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
}

void m3_shape_recolor(lv_obj_t *img, uint32_t hex_color)
{
    lv_obj_set_style_image_recolor(img, lv_color_hex(hex_color), 0);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
}

lv_anim_path_cb_t m3_motion_path(m3_motion_t motion)
{
    if (motion == MOTION_BOUNCY) return lv_anim_path_overshoot;
    if (motion == MOTION_STANDARD) return lv_anim_path_ease_out;
    return lv_anim_path_linear;
}

uint32_t m3_motion_dur(m3_motion_t motion, uint32_t bouncy_ms)
{
    if (motion == MOTION_MINIMAL) return 0;
    if (motion == MOTION_STANDARD) return (bouncy_ms * 65U) / 100U;
    return bouncy_ms;
}

static void exec_img_scale(void *var, int32_t val)
{
    lv_image_set_scale((lv_obj_t *)var, (uint32_t)(val < 32 ? 32 : val));
}

static void exec_img_rot(void *var, int32_t val)
{
    lv_image_set_rotation((lv_obj_t *)var, val);
}

void m3_anim_bounce_scale(lv_obj_t *img, int32_t base_scale, m3_motion_t motion, uint32_t dur_ms)
{
    uint32_t d = m3_motion_dur(motion, dur_ms);
    if (d == 0) {
        lv_image_set_scale(img, (uint32_t)base_scale);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, img);
    lv_anim_set_exec_cb(&a, exec_img_scale);
    lv_anim_set_values(&a, (base_scale * 68) / 100, base_scale);
    lv_anim_set_duration(&a, d);
    lv_anim_set_path_cb(&a, m3_motion_path(motion));
    lv_anim_start(&a);
}

void m3_anim_spin_delta(lv_obj_t *img, int32_t from_deg10, int32_t to_deg10,
                        m3_motion_t motion, uint32_t dur_ms)
{
    uint32_t d = m3_motion_dur(motion, dur_ms);
    if (d == 0) {
        lv_image_set_rotation(img, to_deg10);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, img);
    lv_anim_set_exec_cb(&a, exec_img_rot);
    lv_anim_set_values(&a, from_deg10, to_deg10);
    lv_anim_set_duration(&a, d);
    lv_anim_set_path_cb(&a, m3_motion_path(motion));
    lv_anim_start(&a);
}
