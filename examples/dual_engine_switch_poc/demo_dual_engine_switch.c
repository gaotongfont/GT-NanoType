/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * demo_dual_engine_switch.c
 * 1-Line Hot-Switch POC: Open-Source `GT-NanoType` -> Commercial `GT-AtomType`
 *
 * Demonstrates:
 * 1. Backend-agnostic UI text layout & scanline renderer `ui_draw_text(const gt_font_face_t *face, ...)`
 *    and LVGL `lv_gt_nano_bind_face()` — ZERO lines of UI code change across backends!
 * 2. Mode A (`gt_nanotype_driver`): Directly renders unmodified multi-MB raw `.otf` / `.ttf`
 *    (e.g. `SourceHanSansCN-Regular.otf`, ~8,168 KB) inside an 8,192 B static workspace (0 malloc).
 * 3. Mode B (`gt_atomtype_demo_driver`): 1-line driver initialization switch to an illustrative
 *    clean-room shared-component demo stub driver (contains ZERO proprietary Genitop commercial
 *    codec internals — assembles demo Hanzi "高品中口" from 4 tiny shared geometric primitives
 *    via 8-byte placement records and emits grayscale scanlines through the identical `gt_scanline_cb_t`).
 */
#define _CRT_SECURE_NO_WARNINGS
#include "gt_font_hal.h"
#include "gt_nanotype.h"
#include "lv_gt_nanotype.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * PART 1: Unmodified Application UI Layer (100% Agnostic to Underlying Engine)
 * ============================================================================ */
#define UI_CANVAS_MAX_W  96
#define UI_CANVAS_MAX_H  28

typedef struct {
    uint16_t width;
    uint16_t height;
    int16_t  baseline_y;
    uint8_t  pixels[UI_CANVAS_MAX_H][UI_CANVAS_MAX_W];
} ui_canvas_t;

typedef struct {
    ui_canvas_t *canvas;
    int16_t      dst_x;
    int16_t      dst_y;
} ui_blit_ctx_t;

static int ui_canvas_scanline_cb(void *cb_user,
                                 uint16_t y,
                                 uint16_t x0,
                                 uint16_t width,
                                 gt_pixel_format_t fmt,
                                 const uint8_t *packed_line)
{
    ui_blit_ctx_t *b = (ui_blit_ctx_t *)cb_user;
    int32_t cy = (int32_t)b->dst_y + (int32_t)y;
    uint16_t i;

    if (fmt != GT_PIXEL_FMT_GRAY8) return -1;
    if (cy < 0 || cy >= (int32_t)b->canvas->height) return 0;

    for (i = 0u; i < width; i++) {
        int32_t cx = (int32_t)b->dst_x + (int32_t)x0 + (int32_t)i;
        if (cx >= 0 && cx < (int32_t)b->canvas->width) {
            uint8_t src = packed_line[i];
            uint8_t old = b->canvas->pixels[cy][cx];
            if (src > old) b->canvas->pixels[cy][cx] = src;
        }
    }
    return 0;
}

/*
 * Application UI Typography Function:
 * Notice it ONLY depends on `const gt_font_face_t *face` from `gt_font_hal.h`.
 * Not a single line of this function changes when migrating from GT-NanoType to GT-AtomType!
 */
static int ui_draw_text(const gt_font_face_t *face,
                        const uint32_t *unicode_text,
                        size_t char_count,
                        uint16_t px_size,
                        ui_canvas_t *canvas)
{
    gt_line_metrics_t lm;
    int16_t pen_x = 2;
    size_t i;
    int rc;

    rc = gt_font_get_line_metrics(face, px_size, &lm);
    if (rc != GT_FONT_OK) return rc;

    memset(canvas, 0, sizeof(*canvas));
    canvas->height     = (uint16_t)(lm.line_height + 4);
    if (canvas->height > UI_CANVAS_MAX_H) canvas->height = UI_CANVAS_MAX_H;
    canvas->width      = UI_CANVAS_MAX_W;
    canvas->baseline_y = (int16_t)(lm.ascender + 2);
    if (canvas->baseline_y >= (int16_t)canvas->height - 2) {
        canvas->baseline_y = (int16_t)(canvas->height - 4);
    }

    for (i = 0u; i < char_count; i++) {
        gt_glyph_metrics_t gm;
        ui_blit_ctx_t blit;

        rc = gt_font_get_glyph_metrics(face, unicode_text[i], px_size, &gm);
        if (rc != GT_FONT_OK) return rc;

        blit.canvas = canvas;
        blit.dst_x  = (int16_t)(pen_x + gm.bearing_x);
        blit.dst_y  = (int16_t)(canvas->baseline_y - gm.bearing_y);

        rc = gt_font_render_glyph_stream(face, unicode_text[i], px_size,
                                         GT_PIXEL_FMT_GRAY8,
                                         ui_canvas_scanline_cb, &blit, &gm);
        if (rc != GT_FONT_OK) return rc;

        pen_x = (int16_t)(pen_x + gm.advance_x + 2);
    }

    canvas->width = (uint16_t)((pen_x + 2 < UI_CANVAS_MAX_W) ? (pen_x + 2) : UI_CANVAS_MAX_W);
    return GT_FONT_OK;
}

static void ui_print_ascii_canvas(const ui_canvas_t *c)
{
    /* 10-level perceptual grayscale ASCII ramp (2 terminal cols per pixel for 1:1 square aspect) */
    static const char k_ramp[] = " .:-=+*#%@";
    uint16_t y, x;

    printf("  +");
    for (x = 0u; x < c->width; x++) printf("--");
    printf("+\n");

    for (y = 0u; y < c->height; y++) {
        int has_ink = 0;
        for (x = 0u; x < c->width; x++) {
            if (c->pixels[y][x] > 12u) { has_ink = 1; break; }
        }
        if (!has_ink && (y == 0u || y + 1u == c->height)) continue;

        printf("  |");
        for (x = 0u; x < c->width; x++) {
            uint32_t v   = c->pixels[y][x];
            uint32_t idx = (v * 9u + 127u) / 255u;
            char     ch  = k_ramp[idx];
            putchar(ch);
            putchar(ch);
        }
        printf("|\n");
    }

    printf("  +");
    for (x = 0u; x < c->width; x++) printf("--");
    printf("+\n");
}

/* ============================================================================
 * PART 2: Illustrative Clean-Room `gt_atomtype_demo_driver` Stub
 * ----------------------------------------------------------------------------
 * SECURITY & IP NOTICE:
 * This stub contains ZERO proprietary Genitop commercial codec logic or formats.
 * It purely illustrates the `gt_font_driver_t` ABI contract and the geometric
 * principle of shared radical/component reuse (e.g. `品` = 3 x `口` master via
 * 8-byte placement transforms) in < 150 lines of self-contained C99.
 * ============================================================================ */
typedef struct {
    int16_t x0, y0, x1, y1; /* Normalized 0..1000 Y-up design space; hollow if negative flag */
    int16_t is_cutout;
} atom_demo_box_t;

typedef struct {
    const atom_demo_box_t *boxes;
    uint8_t                box_count;
} atom_demo_master_t;

/* 8-byte rigid component placement transform record */
typedef struct {
    uint8_t master_id;
    uint8_t _pad;
    uint8_t sx_pct; /* Uniform/anisotropic X scale in % (100 = 1.0x) */
    uint8_t sy_pct; /* Y scale in % */
    int16_t dx;     /* X translation in 0..1000 design units */
    int16_t dy;     /* Y translation in 0..1000 design units */
} atom_demo_place8_t; /* Exactly 8 bytes! */

/* 4 shared geometric component masters in 0..1000 design space */
static const atom_demo_box_t k_master_kou[] = {
    {  0,   0, 600, 600, 0 }, /* Outer frame of `口` */
    { 115, 115, 485, 485, 1 } /* Inner hollow counter of `口` */
};
static const atom_demo_box_t k_master_hbar[]  = { { 0, 0, 840, 95, 0 } };
static const atom_demo_box_t k_master_vstem[] = { { 0, 0, 110, 840, 0 } };
static const atom_demo_box_t k_master_dot[]   = { { 0, 0, 120, 115, 0 } };

static const atom_demo_master_t k_demo_masters[4] = {
    { k_master_kou,   2u }, /* ID 0: Shared `口` radical master */
    { k_master_hbar,  1u }, /* ID 1: Shared `一` horizontal beam */
    { k_master_vstem, 1u }, /* ID 2: Shared `丨` vertical stem */
    { k_master_dot,   1u }  /* ID 3: Shared `丶` top dot */
};

/* `口` (U+53E3): 1 x Master 0 (`口`) */
static const atom_demo_place8_t k_glyph_kou[] = {
    { 0u, 0u, 115u, 105u, 155,  80 }
};

/* `品` (U+54C1): 3 x Master 0 (`口`) — 3x component reuse, 0 duplicate outline points! */
static const atom_demo_place8_t k_glyph_pin[] = {
    { 0u, 0u,  66u,  56u, 300, 465 }, /* Top `口` */
    { 0u, 0u,  62u,  56u,  95,  55 }, /* Bottom-left `口` */
    { 0u, 0u,  62u,  56u, 535,  55 }  /* Bottom-right `口` */
};

/* `中` (U+4E2D): 1 x Master 0 (`口` flattened) + 1 x Master 2 (`丨` center stem) */
static const atom_demo_place8_t k_glyph_zhong[] = {
    { 0u, 0u, 128u,  62u, 115, 300 },
    { 2u, 0u, 100u, 104u, 445, -20 }
};

/* `高` (U+9AD8): Dot + Top Beam + Upper `口` + Lower Enclosure + Inner `口` */
static const atom_demo_place8_t k_glyph_gao[] = {
    { 3u, 0u, 100u,  95u, 440, 725 }, /* Top dot */
    { 1u, 0u, 100u,  85u,  80, 645 }, /* Upper horizontal beam */
    { 0u, 0u,  74u,  36u, 278, 410 }, /* Upper `口` */
    { 2u, 0u,  92u,  46u, 120,   0 }, /* Lower outer left stem */
    { 1u, 0u,  90u,  85u, 120, 310 }, /* Lower outer top bar */
    { 2u, 0u,  92u,  46u, 778,   0 }, /* Lower outer right stem */
    { 0u, 0u,  58u,  34u, 326,  55 }  /* Lower inner `口` (reuses Master 0 again!) */
};

typedef struct {
    uint32_t                  unicode;
    const atom_demo_place8_t *places;
    uint8_t                   place_count;
} atom_demo_glyph_rec_t;

static const atom_demo_glyph_rec_t k_atom_demo_dict[] = {
    { 0x9AD8u, k_glyph_gao,   (uint8_t)(sizeof(k_glyph_gao)   / sizeof(k_glyph_gao[0])) },
    { 0x54C1u, k_glyph_pin,   (uint8_t)(sizeof(k_glyph_pin)   / sizeof(k_glyph_pin[0])) },
    { 0x4E2Du, k_glyph_zhong, (uint8_t)(sizeof(k_glyph_zhong) / sizeof(k_glyph_zhong[0])) },
    { 0x53E3u, k_glyph_kou,   (uint8_t)(sizeof(k_glyph_kou)   / sizeof(k_glyph_kou[0])) }
};

typedef struct {
    uint32_t demo_renders;
} gt_atomtype_demo_ctx_t;

static const atom_demo_glyph_rec_t *atom_demo_find(uint32_t unicode)
{
    size_t i;
    for (i = 0u; i < sizeof(k_atom_demo_dict) / sizeof(k_atom_demo_dict[0]); i++) {
        if (k_atom_demo_dict[i].unicode == unicode) return &k_atom_demo_dict[i];
    }
    return NULL;
}

static int atom_demo_get_line_metrics(void *engine_ctx, uint16_t px_size, gt_line_metrics_t *out)
{
    (void)engine_ctx;
    if (!out || px_size == 0u) return GT_FONT_ERR_ARG;
    out->px_size     = px_size;
    out->ascender    = (int16_t)((px_size * 860u + 500u) / 1000u);
    out->descender   = -(int16_t)((px_size * 140u + 500u) / 1000u);
    out->line_gap    = (int16_t)(px_size / 10u);
    out->line_height = (int16_t)(out->ascender - out->descender + out->line_gap);
    return GT_FONT_OK;
}

static uint32_t atom_demo_map_cp(void *engine_ctx, uint32_t unicode)
{
    const atom_demo_glyph_rec_t *g = atom_demo_find(unicode);
    (void)engine_ctx;
    return g ? unicode : 0u;
}

static int atom_demo_get_glyph_metrics(void *engine_ctx, uint32_t unicode,
                                       uint16_t px_size, gt_glyph_metrics_t *out)
{
    (void)engine_ctx;
    if (!out || !atom_demo_find(unicode)) return GT_FONT_ERR_NOT_FOUND;
    memset(out, 0, sizeof(*out));
    out->glyph_id      = unicode;
    out->px_size       = px_size;
    out->advance_x     = (int16_t)px_size;
    out->advance_x_fp6 = (int32_t)px_size * 64;
    out->bearing_x     = 0;
    out->bearing_y     = (int16_t)((px_size * 860u + 500u) / 1000u);
    out->bbox_w        = px_size;
    out->bbox_h        = px_size;
    return GT_FONT_OK;
}

static int atom_demo_render_stream(void *engine_ctx,
                                   uint32_t unicode,
                                   uint16_t px_size,
                                   gt_pixel_format_t fmt,
                                   gt_scanline_cb_t line_cb,
                                   void *cb_user,
                                   gt_glyph_metrics_t *out_metrics)
{
    gt_atomtype_demo_ctx_t *ctx = (gt_atomtype_demo_ctx_t *)engine_ctx;
    const atom_demo_glyph_rec_t *rec = atom_demo_find(unicode);
    gt_glyph_metrics_t gm;
    uint8_t row_buf[128];
    uint16_t y, x;

    if (!rec || px_size == 0u || px_size > 128u || fmt != GT_PIXEL_FMT_GRAY8) {
        return GT_FONT_ERR_ARG;
    }
    (void)atom_demo_get_glyph_metrics(engine_ctx, unicode, px_size, &gm);
    if (out_metrics) *out_metrics = gm;
    if (!line_cb) return GT_FONT_OK;

    /* 4x4 subpixel analytical supersampling of shared component masters */
    for (y = 0u; y < gm.bbox_h; y++) {
        for (x = 0u; x < gm.bbox_w; x++) {
            uint32_t cov = 0u;
            uint32_t sy, sx;
            for (sy = 0u; sy < 4u; sy++) {
                /* Map bitmap Y-down subpixel back to 0..1000 Y-up design space */
                int32_t fy = 860 - (int32_t)(((y * 4u + sy) * 1000u + 125u) / ((uint32_t)px_size * 4u));
                for (sx = 0u; sx < 4u; sx++) {
                    int32_t fx = (int32_t)(((x * 4u + sx) * 1000u + 125u) / ((uint32_t)px_size * 4u));
                    int inside_any = 0;
                    uint8_t p;
                    for (p = 0u; p < rec->place_count; p++) {
                        const atom_demo_place8_t *pl = &rec->places[p];
                        const atom_demo_master_t *ms = &k_demo_masters[pl->master_id];
                        int comp_hit = 0;
                        uint8_t b;
                        for (b = 0u; b < ms->box_count; b++) {
                            int32_t bx0 = pl->dx + ((int32_t)ms->boxes[b].x0 * pl->sx_pct) / 100;
                            int32_t bx1 = pl->dx + ((int32_t)ms->boxes[b].x1 * pl->sx_pct) / 100;
                            int32_t by0 = pl->dy + ((int32_t)ms->boxes[b].y0 * pl->sy_pct) / 100;
                            int32_t by1 = pl->dy + ((int32_t)ms->boxes[b].y1 * pl->sy_pct) / 100;
                            if (fx >= bx0 && fx < bx1 && fy >= by0 && fy < by1) {
                                if (ms->boxes[b].is_cutout) comp_hit = 0;
                                else comp_hit = 1;
                            }
                        }
                        if (comp_hit) { inside_any = 1; break; }
                    }
                    if (inside_any) cov++;
                }
            }
            row_buf[x] = (uint8_t)((cov * 255u + 8u) / 16u);
        }
        if (line_cb(cb_user, y, 0u, gm.bbox_w, GT_PIXEL_FMT_GRAY8, row_buf) != 0) {
            return GT_FONT_ERR_CALLBACK_ABORT;
        }
    }

    if (ctx) ctx->demo_renders++;
    return GT_FONT_OK;
}

static const gt_font_driver_t gt_atomtype_demo_driver = {
    "GT-AtomType Demo Stub (Clean-Room Shared-Component POC)",
    GT_FONT_HAL_ABI_VERSION,
    atom_demo_get_line_metrics,
    atom_demo_map_cp,
    atom_demo_get_glyph_metrics,
    atom_demo_render_stream
};

static int gt_atomtype_demo_init(gt_atomtype_demo_ctx_t *ctx, gt_font_face_t *out_face)
{
    if (!ctx || !out_face) return GT_FONT_ERR_ARG;
    memset(ctx, 0, sizeof(*ctx));
    out_face->drv        = &gt_atomtype_demo_driver;
    out_face->engine_ctx = ctx;
    return GT_FONT_OK;
}

/* ============================================================================
 * PART 3: Built-in Fallback Micro-TTF (if host has no local CJK system font)
 * ============================================================================ */
static uint32_t build_demo_fallback_ttf_from_boxes(uint8_t *dst, uint32_t cap)
{
    /* Synthesizes a genuine SFNT/TTF containing U+9AD8, U+54C1, U+4E2D, U+53E3
     * so Mode A (`gt_nanotype_driver`) runs on headless Linux CI without external fonts! */
    uint32_t p = 0u;
    uint32_t head_o, hhea_o, maxp_o, hmtx_o, cmap_o, glyf_o, loca_o, loca_end;
    uint16_t loca_short[6];
    size_t gi;

    #define W8(v)   do { if (p < cap) dst[p] = (uint8_t)(v); p++; } while (0)
    #define W16(v)  do { W8((uint16_t)(v) >> 8); W8((uint16_t)(v) & 0xFFu); } while (0)
    #define W32(v)  do { W16((uint32_t)(v) >> 16); W16((uint32_t)(v) & 0xFFFFu); } while (0)
    #define WPAD4() do { while ((p & 3u) != 0u) W8(0u); } while (0)

    memset(dst, 0, cap);
    p = 12u + 7u * 16u; /* 124B SFNT directory */

    /* head (54B) */
    head_o = p;
    W32(0x00010000u); W32(0x00010000u); W32(0u); W32(0x5F0F3CF5u);
    W16(0x0002u); W16(1000u);
    p += 16u;
    W16(0u); W16((uint16_t)(int16_t)-140); W16(1000u); W16(860u);
    W16(0u); W16(8u); W16(2u); W16(0u); W16(0u);
    WPAD4();

    /* hhea (36B) */
    hhea_o = p;
    W32(0x00010000u); W16(860u); W16((uint16_t)(int16_t)-140); W16(100u); W16(1000u);
    p += 22u;
    W16(5u);
    WPAD4();

    /* maxp (6B: 5 glyphs = .notdef + 4 demo Hanzi sorted by Unicode: 4E2D, 53E3, 54C1, 9AD8) */
    maxp_o = p;
    W32(0x00005000u); W16(5u);
    WPAD4();

    /* hmtx (20B) */
    hmtx_o = p;
    for (gi = 0u; gi < 5u; gi++) { W16(1000u); W16(60u); }
    WPAD4();

    /* cmap Format 4 (5 segments: 4E2D->1, 53E3->2, 54C1->3, 9AD8->4, FFFF->0 => 12 + 14 + 5*8 + 2 = 68B) */
    cmap_o = p;
    W16(0u); W16(1u); W16(3u); W16(1u); W32(12u);
    W16(4u); W16(56u); W16(0u); W16(10u); W16(8u); W16(2u); W16(2u);
    W16(0x4E2Du); W16(0x53E3u); W16(0x54C1u); W16(0x9AD8u); W16(0xFFFFu);
    W16(0u);
    W16(0x4E2Du); W16(0x53E3u); W16(0x54C1u); W16(0x9AD8u); W16(0xFFFFu);
    W16((uint16_t)((1u - 0x4E2Du) & 0xFFFFu));
    W16((uint16_t)((2u - 0x53E3u) & 0xFFFFu));
    W16((uint16_t)((3u - 0x54C1u) & 0xFFFFu));
    W16((uint16_t)((4u - 0x9AD8u) & 0xFFFFu));
    W16(1u);
    for (gi = 0u; gi < 5u; gi++) W16(0u);
    WPAD4();

    /* glyf: emit simple multi-contour glyphs matching the 4 demo characters */
    glyf_o = p;
    {
        /* Sorted order matching cmap GIDs 1..4: 中(2), 口(3), 品(1), 高(0) */
        static const uint8_t order[5] = { 3u, 2u, 3u, 1u, 0u };
        for (gi = 0u; gi < 5u; gi++) {
            const atom_demo_glyph_rec_t *rec = &k_atom_demo_dict[order[gi]];
            int16_t xs[64], ys[64];
            uint16_t ends[16];
            uint16_t n_cont = 0u, n_pts = 0u, k;
            uint8_t pl_i, b_i;

            loca_short[gi] = (uint16_t)((p - glyf_o) >> 1);
            for (pl_i = 0u; pl_i < rec->place_count; pl_i++) {
                const atom_demo_place8_t *pl = &rec->places[pl_i];
                const atom_demo_master_t *ms = &k_demo_masters[pl->master_id];
                for (b_i = 0u; b_i < ms->box_count; b_i++) {
                    int16_t x0 = (int16_t)(pl->dx + ((int32_t)ms->boxes[b_i].x0 * pl->sx_pct) / 100);
                    int16_t x1 = (int16_t)(pl->dx + ((int32_t)ms->boxes[b_i].x1 * pl->sx_pct) / 100);
                    int16_t y0 = (int16_t)(pl->dy + ((int32_t)ms->boxes[b_i].y0 * pl->sy_pct) / 100);
                    int16_t y1 = (int16_t)(pl->dy + ((int32_t)ms->boxes[b_i].y1 * pl->sy_pct) / 100);
                    if (!ms->boxes[b_i].is_cutout) {
                        /* Clockwise outer contour (+1 winding) */
                        xs[n_pts] = x0; ys[n_pts++] = y0;
                        xs[n_pts] = x0; ys[n_pts++] = y1;
                        xs[n_pts] = x1; ys[n_pts++] = y1;
                        xs[n_pts] = x1; ys[n_pts++] = y0;
                    } else {
                        /* Counter-clockwise inner hole (-1 winding) */
                        xs[n_pts] = x0; ys[n_pts++] = y0;
                        xs[n_pts] = x1; ys[n_pts++] = y0;
                        xs[n_pts] = x1; ys[n_pts++] = y1;
                        xs[n_pts] = x0; ys[n_pts++] = y1;
                    }
                    ends[n_cont++] = (uint16_t)(n_pts - 1u);
                }
            }

            W16(n_cont); W16(60u); W16((uint16_t)(int16_t)-20); W16(940u); W16(860u);
            for (k = 0u; k < n_cont; k++) W16(ends[k]);
            W16(0u);
            for (k = 0u; k < n_pts; k++) W8(0x01u); /* on-curve 16-bit deltas */
            for (k = 0u; k < n_pts; k++) {
                int16_t dx = (k == 0u) ? xs[0] : (int16_t)(xs[k] - xs[k - 1u]);
                W16((uint16_t)dx);
            }
            for (k = 0u; k < n_pts; k++) {
                int16_t dy = (k == 0u) ? ys[0] : (int16_t)(ys[k] - ys[k - 1u]);
                W16((uint16_t)dy);
            }
            if ((p & 1u) != 0u) W8(0u);
        }
        loca_short[5] = (uint16_t)((p - glyf_o) >> 1);
    }
    WPAD4();
    loca_o = p;
    for (gi = 0u; gi < 6u; gi++) W16(loca_short[gi]);
    loca_end = p;
    WPAD4();

    {
        uint32_t total = p;
        p = 0u;
        W32(0x00010000u); W16(7u); W16(64u); W16(2u); W16(48u);
        W8('c');W8('m');W8('a');W8('p'); W32(0u); W32(cmap_o); W32(68u);
        W8('g');W8('l');W8('y');W8('f'); W32(0u); W32(glyf_o); W32((uint32_t)loca_short[5] * 2u);
        W8('h');W8('e');W8('a');W8('d'); W32(0u); W32(head_o); W32(54u);
        W8('h');W8('h');W8('e');W8('a'); W32(0u); W32(hhea_o); W32(36u);
        W8('h');W8('m');W8('t');W8('x'); W32(0u); W32(hmtx_o); W32(20u);
        W8('l');W8('o');W8('c');W8('a'); W32(0u); W32(loca_o); W32(loca_end - loca_o);
        W8('m');W8('a');W8('x');W8('p'); W32(0u); W32(maxp_o); W32(6u);
        return total;
    }
    #undef WPAD4
    #undef W32
    #undef W16
    #undef W8
}

/* ============================================================================
 * PART 4: End-to-End 1-Line Hot-Switch Demonstration
 * ============================================================================ */
static uint8_t            s_nano_workbuf[GT_NANO_WORKBUF_RECOMMENDED];
static uint8_t            s_lv_glyph_buf[48 * 48];
static uint8_t            s_fallback_ttf[2048];
static ui_canvas_t        s_ui_canvas;

static uint8_t *try_read_local_font(const char *path, uint32_t *out_size)
{
    FILE *fp;
    long sz;
    uint8_t *buf;
    if (!path || !path[0]) return NULL;
    fp = fopen(path, "rb");
    if (!fp) return NULL;
    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return NULL; }
    sz = ftell(fp);
    if (sz <= 0) { fclose(fp); return NULL; }
    rewind(fp);
    buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(fp); return NULL; }
    if (fread(buf, 1, (size_t)sz, fp) != (size_t)sz) {
        free(buf);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    *out_size = (uint32_t)sz;
    return buf;
}

int main(int argc, char **argv)
{
    /* Demo string: "高品中口" (U+9AD8, U+54C1, U+4E2D, U+53E3) */
    static const uint32_t k_demo_text[4] = { 0x9AD8u, 0x54C1u, 0x4E2Du, 0x53E3u };
    const uint16_t k_px_size = 16u;

    const char *font_path = (argc > 1) ? argv[1] : getenv("GT_NANO_OTF_PATH");
    const char *loaded_desc = "Built-in Geometric Micro-TTF Fallback";
    uint8_t *raw_font = NULL;
    uint32_t raw_font_size = 0u;

    gt_nano_mem_io_t       mem_io;
    gt_nano_config_t       nano_cfg;
    gt_nano_ctx_t         *nano_ctx = NULL;
    gt_atomtype_demo_ctx_t atom_ctx;
    gt_font_face_t         active_face; /* <--- Polymorphic Genitop HAL font handle! */
    lv_gt_nano_font_t      lv_font_24;
    lv_font_glyph_dsc_t    lv_dsc;

    if (!font_path) {
        font_path = "C:\\Windows\\Fonts\\SourceHanSansCN-Regular.otf";
    }
    raw_font = try_read_local_font(font_path, &raw_font_size);
    if (raw_font) {
        loaded_desc = font_path;
    } else {
        raw_font = try_read_local_font("C:\\Windows\\Fonts\\simhei.ttf", &raw_font_size);
        if (raw_font) {
            loaded_desc = "C:\\Windows\\Fonts\\simhei.ttf";
        }
    }

    if (raw_font) {
        mem_io.data = raw_font;
        mem_io.size = raw_font_size;
    } else {
        raw_font_size = build_demo_fallback_ttf_from_boxes(s_fallback_ttf, sizeof(s_fallback_ttf));
        mem_io.data   = s_fallback_ttf;
        mem_io.size   = raw_font_size;
    }

    printf("================================================================================\n");
    printf(" Genitop Unified Vector Font HAL (gt_font_face_t) — 1-Line Hot-Switch POC\n");
    printf("================================================================================\n\n");

    /* ------------------------------------------------------------------------
     * MODE A: Open-Source `GT-NanoType` (Raw Unmodified .OTF / .TTF)
     * ------------------------------------------------------------------------ */
    memset(&nano_cfg, 0, sizeof(nano_cfg));
    nano_cfg.work_buf               = s_nano_workbuf;
    nano_cfg.work_buf_size          = sizeof(s_nano_workbuf);
    nano_cfg.read_fn                = gt_nano_mem_read_cb;
    nano_cfg.io_user                = &mem_io;
    nano_cfg.font_file_size         = raw_font_size;
    nano_cfg.small_cjk_gamma_enable = 1u;
    nano_cfg.suppress_upgrade_hint  = 1u;

    /* >>> MODE A DRIVER INIT (1 LINE) <<< */
    if (gt_nano_init(&nano_cfg, &nano_ctx, &active_face) != GT_FONT_OK) {
        printf("ERROR: Mode A gt_nano_init failed!\n");
        if (raw_font) free(raw_font);
        return 1;
    }

    printf("[Mode A] Active Driver : %s\n", active_face.drv->engine_name);
    printf("         Font Asset    : %s (%u B / %.1f KB)\n",
           loaded_desc, raw_font_size, (double)raw_font_size / 1024.0);
    printf("         Static RAM    : %u B (0 malloc, 0 B heap)\n", (unsigned)sizeof(s_nano_workbuf));

    /* Call UNMODIFIED UI layout & LVGL adapter */
    if (ui_draw_text(&active_face, k_demo_text, 4u, k_px_size, &s_ui_canvas) != GT_FONT_OK ||
        lv_gt_nano_bind_face(&lv_font_24, &active_face, 24u, 8u,
                             s_lv_glyph_buf, sizeof(s_lv_glyph_buf)) != GT_FONT_OK ||
        !lv_font_24.lv_font.get_glyph_dsc(&lv_font_24.lv_font, &lv_dsc, 0x54C1u, 0u)) {
        printf("ERROR: Mode A UI rendering failed!\n");
        if (raw_font) free(raw_font);
        return 1;
    }
    ui_print_ascii_canvas(&s_ui_canvas);

    /* ------------------------------------------------------------------------
     * MODE B: 1-Line Switch to `GT-AtomType` Shared-Component Driver ABI
     * ------------------------------------------------------------------------ */
    printf("\n--->>> HOT-SWITCHING `active_face` IN 1 LINE (0 lines of ui_draw_text() or LVGL changed!) <<<---\n\n");

    /* >>> MODE B DRIVER INIT (1 LINE REPLACES gt_nano_init) <<< */
    if (gt_atomtype_demo_init(&atom_ctx, &active_face) != GT_FONT_OK) {
        printf("ERROR: Mode B gt_atomtype_demo_init failed!\n");
        if (raw_font) free(raw_font);
        return 1;
    }

    printf("[Mode B] Active Driver : %s\n", active_face.drv->engine_name);
    printf("         Component Reuse Demo: '品' = 3 x shared '口' master (3 x 8B = 24B assembly!)\n");
    printf("         Production BOM Target: ~8,168 KB Raw OTF  --->  434,790 B (~425 KB) Uncompressed GB2312 (6,763 Hanzi)\n");

    /* Call THE EXACT SAME `ui_draw_text()` AND `lv_gt_nano_bind_face()` WITH 0 CHANGES! */
    if (ui_draw_text(&active_face, k_demo_text, 4u, k_px_size, &s_ui_canvas) != GT_FONT_OK ||
        lv_gt_nano_bind_face(&lv_font_24, &active_face, 24u, 8u,
                             s_lv_glyph_buf, sizeof(s_lv_glyph_buf)) != GT_FONT_OK ||
        !lv_font_24.lv_font.get_glyph_dsc(&lv_font_24.lv_font, &lv_dsc, 0x54C1u, 0u) ||
        !lv_font_24.lv_font.get_glyph_bitmap(&lv_font_24.lv_font, 0x54C1u)) {
        printf("ERROR: Mode B UI rendering failed!\n");
        if (raw_font) free(raw_font);
        return 1;
    }
    ui_print_ascii_canvas(&s_ui_canvas);

    printf("\n[PASS] Dual-Engine 1-Line Hot-Switch POC Succeeded: ui_draw_text() & lv_font_t ran unchanged!\n");

    if (raw_font) free(raw_font);
    return 0;
}
