#ifndef M3_SHAPES_H
#define M3_SHAPES_H

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

typedef enum {
    M3_SHAPE_CIRCLE = 0,
    M3_SHAPE_SQUARE,
    M3_SHAPE_SLANTED,
    M3_SHAPE_ARCH,
    M3_SHAPE_OVAL,
    M3_SHAPE_PILL,
    M3_SHAPE_TRIANGLE,
    M3_SHAPE_DIAMOND,
    M3_SHAPE_CLOVER4,
    M3_SHAPE_COOKIE9,
    M3_SHAPE_SOFT_BURST,
    M3_SHAPE_SUNNY12,
    M3_SHAPE_COUNT
} m3_shape_t;

typedef enum {
    MOTION_BOUNCY = 0,
    MOTION_STANDARD = 1,
    MOTION_MINIMAL = 2
} m3_motion_t;

void m3_shapes_init(void);
const lv_image_dsc_t *m3_shape_get_dsc(m3_shape_t shape, bool large);
const char *m3_shape_name(m3_shape_t shape);
const char *m3_shape_mem_note(m3_shape_t shape);

lv_obj_t *m3_shape_create(lv_obj_t *parent, m3_shape_t shape, bool large,
                          int32_t display_px, uint32_t hex_color);
void m3_shape_set(lv_obj_t *img, m3_shape_t shape, bool large, uint32_t hex_color);
void m3_shape_recolor(lv_obj_t *img, uint32_t hex_color);

void m3_anim_bounce_scale(lv_obj_t *img, int32_t base_scale, m3_motion_t motion, uint32_t dur_ms);
void m3_anim_spin_delta(lv_obj_t *img, int32_t from_deg10, int32_t to_deg10, m3_motion_t motion, uint32_t dur_ms);
lv_anim_path_cb_t m3_motion_path(m3_motion_t motion);
uint32_t m3_motion_dur(m3_motion_t motion, uint32_t bouncy_ms);

#endif /* M3_SHAPES_H */
