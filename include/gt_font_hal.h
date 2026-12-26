/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * gt_font_hal.h
 * Genitop Unified Vector Font Frontend HAL (Open-Source GT-NanoType & Commercial GT-AtomType)
 *
 * Deterministic Zero-Malloc Embedded Font Architecture (Pure C99, Cortex-M0 Safe)
 */
#ifndef GT_FONT_HAL_H
#define GT_FONT_HAL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GT_FONT_HAL_ABI_VERSION 0x00010000u

#if defined(_WIN32) && defined(GT_NANO_BUILD_DLL)
#define GT_FONT_API __declspec(dllexport)
#elif defined(_WIN32) && defined(GT_NANO_USE_DLL)
#define GT_FONT_API __declspec(dllimport)
#else
#define GT_FONT_API
#endif

/* Unified error codes across Genitop vector font drivers */
enum {
    GT_FONT_OK                  = 0,
    GT_FONT_ERR_ARG             = -1,
    GT_FONT_ERR_IO              = -2,
    GT_FONT_ERR_FORMAT          = -3,
    GT_FONT_ERR_UNSUPPORTED     = -4,
    GT_FONT_ERR_WORKBUF_SMALL   = -5,
    GT_FONT_ERR_NOT_FOUND       = -6,
    GT_FONT_ERR_STACK_OVERFLOW  = -7,
    GT_FONT_ERR_BUFFER_SMALL    = -8,
    GT_FONT_ERR_CALLBACK_ABORT  = -9
};

/* Log severity levels */
enum {
    GT_LOG_INFO  = 0,
    GT_LOG_HINT  = 1, /* Flash BOM optimization & capacity diagnostic hint */
    GT_LOG_WARN  = 2,
    GT_LOG_ERROR = 3
};

/* Output pixel formats (compatible with LVGL bpp=8 / bpp=4 / bpp=1) */
typedef enum {
    GT_PIXEL_FMT_GRAY8 = 8, /* 1 byte/pixel: 0..255 coverage */
    GT_PIXEL_FMT_GRAY4 = 4, /* 2 pixels/byte: high nibble first (x=even in [7:4], x=odd in [3:0]) */
    GT_PIXEL_FMT_MONO1 = 1  /* 8 pixels/byte: MSB first (0x80 >> (x & 7)) */
} gt_pixel_format_t;

/*
 * Abstract random-access read callback for SPI NOR Flash / LittleFS / FatFS / XIP.
 * Returns 0 on success (exact `len` bytes read into `dst`), non-zero on error.
 */
typedef int (*gt_io_read_fn_t)(void *io_user, uint32_t offset, void *dst, uint32_t len);

/* Optional diagnostic / Flash footprint advisory log callback */
typedef void (*gt_log_fn_t)(void *log_user, int level, const char *message);

/*
 * Streaming scanline output callback.
 * `y`:           0-based row index inside the glyph bounding box [0 .. bbox_h - 1]
 * `x0`:          0-based start pixel offset inside the row (0 unless horizontally tiled)
 * `width`:       number of pixels in this callback segment
 * `fmt`:         GT_PIXEL_FMT_GRAY8 / GRAY4 / MONO1
 * `packed_line`: packed pixel bytes for [x0 .. x0 + width - 1]
 * Return 0 to continue, non-zero to abort rendering early.
 */
typedef int (*gt_scanline_cb_t)(void *cb_user,
                                uint16_t y,
                                uint16_t x0,
                                uint16_t width,
                                gt_pixel_format_t fmt,
                                const uint8_t *packed_line);

/* Per-glyph scaled metrics (FreeType unhinted bearing & tight bounding box convention) */
typedef struct {
    uint32_t glyph_id;
    uint16_t px_size;
    int16_t  advance_x;     /* Rounded integer pixel advance */
    int32_t  advance_x_fp6; /* 26.6 fixed-point subpixel advance */
    int16_t  bearing_x;     /* bitmap_left: horizontal pixels from pen origin to left bbox edge */
    int16_t  bearing_y;     /* bitmap_top:  vertical pixels from baseline (+Y up) to top bbox edge */
    uint16_t bbox_w;        /* Tight raster bitmap width in pixels */
    uint16_t bbox_h;        /* Tight raster bitmap height in pixels */
} gt_glyph_metrics_t;

/* Line-level vertical typography metrics for a given pixel height */
typedef struct {
    uint16_t px_size;
    int16_t  ascender;      /* Pixels above baseline (+Y) */
    int16_t  descender;     /* Pixels below baseline (negative or 0) */
    int16_t  line_gap;      /* Recommended extra inter-line spacing */
    int16_t  line_height;   /* ascender - descender + line_gap */
} gt_line_metrics_t;

/*
 * Unified Backend Driver VTable.
 * Switching from open-source `gt_nanotype_driver` (raw TTF/OTF) to commercial
 * Genitop `GT-AtomType` (~425 KB GB2312 / ~1 MB GBK uncompressed) requires ZERO
 * UI rendering code changes.
 */
typedef struct gt_font_driver_s {
    const char *engine_name;
    uint32_t    abi_version;

    int (*get_line_metrics)(void *engine_ctx,
                            uint16_t px_size,
                            gt_line_metrics_t *out_line);

    uint32_t (*map_codepoint)(void *engine_ctx,
                              uint32_t unicode);

    int (*get_glyph_metrics)(void *engine_ctx,
                             uint32_t unicode,
                             uint16_t px_size,
                             gt_glyph_metrics_t *out_metrics);

    int (*render_glyph_stream)(void *engine_ctx,
                               uint32_t unicode,
                               uint16_t px_size,
                               gt_pixel_format_t fmt,
                               gt_scanline_cb_t line_cb,
                               void *cb_user,
                               gt_glyph_metrics_t *out_metrics);
} gt_font_driver_t;

/* Polymorphic font face handle bound to any Genitop vector backend */
typedef struct {
    const gt_font_driver_t *drv;
    void                   *engine_ctx;
} gt_font_face_t;

/* Inline frontend wrappers (0 overhead, backend-agnostic) */
static inline int gt_font_get_line_metrics(const gt_font_face_t *face,
                                           uint16_t px_size,
                                           gt_line_metrics_t *out_line)
{
    if (!face || !face->drv || !face->drv->get_line_metrics) return GT_FONT_ERR_ARG;
    return face->drv->get_line_metrics(face->engine_ctx, px_size, out_line);
}

static inline uint32_t gt_font_map_codepoint(const gt_font_face_t *face,
                                             uint32_t unicode)
{
    if (!face || !face->drv || !face->drv->map_codepoint) return 0u;
    return face->drv->map_codepoint(face->engine_ctx, unicode);
}

static inline int gt_font_get_glyph_metrics(const gt_font_face_t *face,
                                            uint32_t unicode,
                                            uint16_t px_size,
                                            gt_glyph_metrics_t *out_metrics)
{
    if (!face || !face->drv || !face->drv->get_glyph_metrics) return GT_FONT_ERR_ARG;
    return face->drv->get_glyph_metrics(face->engine_ctx, unicode, px_size, out_metrics);
}

static inline int gt_font_render_glyph_stream(const gt_font_face_t *face,
                                              uint32_t unicode,
                                              uint16_t px_size,
                                              gt_pixel_format_t fmt,
                                              gt_scanline_cb_t line_cb,
                                              void *cb_user,
                                              gt_glyph_metrics_t *out_metrics)
{
    if (!face || !face->drv || !face->drv->render_glyph_stream) return GT_FONT_ERR_ARG;
    return face->drv->render_glyph_stream(face->engine_ctx, unicode, px_size,
                                          fmt, line_cb, cb_user, out_metrics);
}

/*
 * Convenience helper: renders directly into a caller-supplied flat buffer
 * (`dst_buf`, `dst_stride` in bytes, `dst_cap` total bytes) using the streaming
 * scanline callback internally (0 dynamic allocation).
 */
GT_FONT_API int gt_font_render_glyph_to_buffer(const gt_font_face_t *face,
                                               uint32_t unicode,
                                               uint16_t px_size,
                                               gt_pixel_format_t fmt,
                                               uint8_t *dst_buf,
                                               size_t dst_stride,
                                               size_t dst_cap,
                                               gt_glyph_metrics_t *out_metrics);

#ifdef __cplusplus
}
#endif

#endif /* GT_FONT_HAL_H */
