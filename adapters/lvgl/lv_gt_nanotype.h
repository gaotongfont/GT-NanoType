/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * lv_gt_nanotype.h
 * Zero-Intrusion, Zero-Malloc LVGL (`lv_font_t`) Drop-In Adapter for GT-NanoType
 * (and any Genitop `gt_font_face_t` backend, including Commercial GT-AtomType!)
 *
 * Replaces `lv_tiny_ttf` in 1 minute while adding:
 * - Zero `malloc` / zero heap fragmentation
 * - Full OTF (`CFF ` / CID-keyed `SourceHanSansCN-Regular.otf`) + TTF + TTC support
 * - 4KB~8KB deterministic static RAM footprint
 */
#ifndef LV_GT_NANOTYPE_H
#define LV_GT_NANOTYPE_H

#include "gt_nanotype.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(GT_NANO_HAS_LVGL)
#include "lvgl.h"
#else
/*
 * Lightweight LVGL v8/v9 compatible standalone stub structures
 * for self-contained compilation and automated unit testing without external LVGL SDK.
 */
typedef int32_t lv_coord_t;

typedef struct _lv_font_t lv_font_t;

typedef struct {
    const lv_font_t *resolved_font;
    uint16_t adv_w;   /* Pixel advance (or 28.4 fixed-point if adv_is_fp4 enabled) */
    uint16_t box_w;   /* Bitmap width in pixels */
    uint16_t box_h;   /* Bitmap height in pixels */
    int16_t  ofs_x;   /* Left bearing in pixels */
    int16_t  ofs_y;   /* Bottom bearing from baseline (bearing_y - box_h) */
    uint8_t  bpp;     /* Bits per pixel: 1, 4, or 8 */
    uint8_t  is_placeholder;
} lv_font_glyph_dsc_t;

struct _lv_font_t {
    bool (*get_glyph_dsc)(const lv_font_t *font,
                          lv_font_glyph_dsc_t *dsc_out,
                          uint32_t unicode_letter,
                          uint32_t unicode_letter_next);
    const uint8_t *(*get_glyph_bitmap)(const lv_font_t *font,
                                       uint32_t unicode_letter);
    lv_coord_t line_height;
    lv_coord_t base_line; /* Distance from bottom of line to baseline */
    uint8_t    subpx;
    int8_t     underline_position;
    int8_t     underline_thickness;
    void      *dsc;
    const lv_font_t *fallback;
    void      *user_data;
};
#endif /* GT_NANO_HAS_LVGL */

/* Zero-malloc LVGL binding descriptor (caller allocates statically) */
typedef struct {
    lv_font_t         lv_font;           /* Ready-to-use `lv_font_t` handle (`&adapter->lv_font`) */
    gt_font_face_t    face;              /* Polymorphic Genitop HAL face (GT-NanoType or GT-AtomType) */
    uint16_t          px_size;           /* Target pixel size (e.g. 16, 24, 32, 48) */
    uint8_t           bpp;               /* 8 (default), 4, or 1 */
    uint8_t           adv_is_fp4;        /* 0: integer px `adv_w` (LVGL v9 / simple); 1: `adv_w * 16` (LVGL v8) */
    uint8_t          *glyph_bmp_buf;     /* Caller-owned static buffer for 1 rendered glyph bitmap */
    uint32_t          glyph_bmp_buf_cap; /* Capacity of `glyph_bmp_buf` in bytes */
    uint32_t          cached_bmp_unicode;/* Last rendered codepoint currently in `glyph_bmp_buf` */
    uint8_t           cached_bmp_valid;
} lv_gt_nano_font_t;

/*
 * Bind an already-initialized `gt_font_face_t` (GT-NanoType or commercial GT-AtomType)
 * into an LVGL `lv_font_t` with zero dynamic memory allocation.
 */
GT_FONT_API int lv_gt_nano_bind_face(lv_gt_nano_font_t *adapter,
                                     const gt_font_face_t *face,
                                     uint16_t px_size,
                                     uint8_t bpp,
                                     uint8_t *static_glyph_bmp_buf,
                                     uint32_t static_glyph_bmp_cap);

/*
 * One-call convenience initializer (1-minute `lv_tiny_ttf` replacement):
 * Initializes GT-NanoType in `cfg->work_buf` AND populates `adapter->lv_font`.
 */
GT_FONT_API int lv_gt_nano_init(lv_gt_nano_font_t *adapter,
                                const gt_nano_config_t *cfg,
                                uint16_t px_size,
                                uint8_t bpp,
                                uint8_t *static_glyph_bmp_buf,
                                uint32_t static_glyph_bmp_cap,
                                gt_nano_ctx_t **out_ctx);

#ifdef __cplusplus
}
#endif

#endif /* LV_GT_NANOTYPE_H */
