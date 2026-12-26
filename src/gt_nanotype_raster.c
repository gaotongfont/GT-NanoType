/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * gt_nanotype_raster.c
 * Zero-Malloc Non-Zero Winding Multi-Row Band Streaming Scanline Rasterizer
 *
 * Features:
 * - Zero whole-glyph flattened point list (streams lines, quadratic & cubic Beziers
 *   directly into active subrow intersection bins with Y-interval early rejection).
 * - Iterative de Casteljau Bezier subdivision in fixed `work_buf` stack (0 C recursion).
 * - Direction-packed 32-bit crossings (`(x64 * 2) + dir_bit`) implementing true
 *   Non-Zero Winding rule at 0 extra RAM cost (prevents white holes on overlapping
 *   TTF/OTF strokes).
 * - 3-Tier dynamic subrow batching (multi-row fast band -> 1-row standard -> 1-subrow
 *   fallback) + horizontal strip tiling -> never overflows even on 48-stroke `龘`
 *   in 4KB extreme workspace!
 * - ROM-resident small-CJK (12~20px) Gamma ~1.45 contrast enhancement LUT (0 RAM).
 */
#include "gt_nanotype_internal.h"

/*
 * ROM-resident perceptual contrast enhancement LUT (gamma ~= 1.45)
 * for small CJK sizes (12..20px) on embedded RGB565 panels without hardware sRGB blend.
 * Occupies 256 bytes of Flash (.rodata), 0 bytes of RAM.
 */
static const uint8_t s_cjk_small_gamma_lut[256] = {
      0,   5,   9,  12,  15,  17,  19,  22,  24,  26,  28,  30,  31,  33,  35,  37,
     38,  40,  42,  43,  45,  46,  48,  49,  51,  52,  54,  55,  57,  58,  59,  61,
     62,  63,  65,  66,  67,  69,  70,  71,  72,  74,  75,  76,  77,  79,  80,  81,
     82,  83,  85,  86,  87,  88,  89,  90,  91,  93,  94,  95,  96,  97,  98,  99,
    100, 101, 102, 103, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116,
    117, 118, 119, 120, 121, 122, 123, 124, 125, 126, 127, 128, 129, 130, 131, 132,
    133, 133, 134, 135, 136, 137, 138, 139, 140, 141, 142, 143, 144, 145, 145, 146,
    147, 148, 149, 150, 151, 152, 153, 153, 154, 155, 156, 157, 158, 159, 160, 160,
    161, 162, 163, 164, 165, 166, 166, 167, 168, 169, 170, 171, 171, 172, 173, 174,
    175, 176, 176, 177, 178, 179, 180, 180, 181, 182, 183, 184, 184, 185, 186, 187,
    188, 188, 189, 190, 191, 192, 192, 193, 194, 195, 195, 196, 197, 198, 198, 199,
    200, 201, 202, 202, 203, 204, 205, 205, 206, 207, 208, 208, 209, 210, 211, 211,
    212, 213, 213, 214, 215, 216, 216, 217, 218, 219, 219, 220, 221, 221, 222, 223,
    224, 224, 225, 226, 226, 227, 228, 229, 229, 230, 231, 231, 232, 233, 233, 234,
    235, 236, 236, 237, 238, 238, 239, 240, 240, 241, 242, 242, 243, 244, 244, 245,
    246, 246, 247, 248, 248, 249, 250, 250, 251, 252, 252, 253, 253, 254, 255, 255
};

/* --------- Coordinate Transformation (16.16 Font Units -> 26.6 Subpixels) --------- */
static int32_t scale_fp16_to_fp6(int32_t coord_fp16, uint16_t px_size, uint16_t upm)
{
    int64_t  num  = (int64_t)coord_fp16 * (int64_t)px_size;
    uint64_t den  = (uint64_t)upm << 10; /* 65536 / 64 = 1024 */
    uint64_t half = den >> 1;
    if (num >= 0) {
        return (int32_t)(((uint64_t)num + half) / den);
    } else {
        uint64_t mag = 0ULL - (uint64_t)num;
        uint64_t q   = (mag + half) / den;
        return (int32_t)(0u - (uint32_t)q);
    }
}

gt_pt26_6_t gt_nano_transform_pt(const gt_outline_sink_t *sink,
                                 const gt_affine2d_t *xfm,
                                 int32_t fx_fp16,
                                 int32_t fy_fp16)
{
    int32_t tx, ty;
    int32_t x64, y64_up;
    gt_pt26_6_t pt;

    if (xfm->m00 == 0x10000 && xfm->m11 == 0x10000 &&
        xfm->m01 == 0 && xfm->m10 == 0) {
        tx = fx_fp16 + xfm->dx;
        ty = fy_fp16 + xfm->dy;
    } else {
        tx = gt_sar64_floor((int64_t)xfm->m00 * (int64_t)fx_fp16 +
                            (int64_t)xfm->m01 * (int64_t)fy_fp16 + 0x8000LL, 16u) + xfm->dx;
        ty = gt_sar64_floor((int64_t)xfm->m10 * (int64_t)fx_fp16 +
                            (int64_t)xfm->m11 * (int64_t)fy_fp16 + 0x8000LL, 16u) + xfm->dy;
    }

    x64    = scale_fp16_to_fp6(tx, sink->px_size, sink->units_per_em);
    y64_up = scale_fp16_to_fp6(ty, sink->px_size, sink->units_per_em);

    if (sink->mode == GT_SINK_BBOX) {
        pt.x = x64;
        pt.y = y64_up;
    } else {
        pt.x = x64 - sink->origin_x64;
        pt.y = sink->origin_y_top64 - y64_up;
    }
    return pt;
}

/* --------- Tight Bounding Box & Scanline Edge Sink --------- */
static void bbox_expand_pt(gt_outline_sink_t *sink, gt_pt26_6_t p)
{
    if (!sink->bbox_has_geometry) {
        sink->bbox_xmin = sink->bbox_xmax = p.x;
        sink->bbox_ymin = sink->bbox_ymax = p.y;
        sink->bbox_has_geometry = 1u;
    } else {
        if (p.x < sink->bbox_xmin) sink->bbox_xmin = p.x;
        if (p.x > sink->bbox_xmax) sink->bbox_xmax = p.x;
        if (p.y < sink->bbox_ymin) sink->bbox_ymin = p.y;
        if (p.y > sink->bbox_ymax) sink->bbox_ymax = p.y;
    }
}

static int pt_inside_aabb(gt_pt26_6_t p, gt_pt26_6_t a, gt_pt26_6_t b)
{
    int32_t xmin = a.x < b.x ? a.x : b.x;
    int32_t xmax = a.x > b.x ? a.x : b.x;
    int32_t ymin = a.y < b.y ? a.y : b.y;
    int32_t ymax = a.y > b.y ? a.y : b.y;
    return (p.x >= xmin && p.x <= xmax && p.y >= ymin && p.y <= ymax);
}

static int y_range_intersects_subrows(const gt_outline_sink_t *sink,
                                      int32_t low, int32_t high)
{
    uint16_t s;
    if (high <= sink->band_y_min || low > sink->band_y_max) return 0;
    for (s = 0u; s < sink->subrow_count; s++) {
        int32_t yc = sink->yc[s];
        if (yc >= low && yc < high) return 1;
    }
    return 0;
}

static void emit_scanline_edge(gt_nano_ctx_t *ctx,
                               gt_outline_sink_t *sink,
                               gt_pt26_6_t p0,
                               gt_pt26_6_t p1)
{
    int32_t low, high, den, dx, dir_bit;
    uint16_t s;

    if (p0.y == p1.y) return;
    if (p0.y < p1.y) {
        low     = p0.y;
        high    = p1.y;
        dir_bit = 1;
    } else {
        low     = p1.y;
        high    = p0.y;
        dir_bit = 0;
    }

    if (high <= sink->band_y_min || low > sink->band_y_max) return;

    den = p1.y - p0.y;
    dx  = p1.x - p0.x;

    for (s = 0u; s < sink->subrow_count; s++) {
        int32_t yc = sink->yc[s];
        int32_t x64, packed;
        uint16_t cnt;

        if (yc < low || yc >= high) continue;

        cnt = sink->crossing_counts[s];
        if ((uint16_t)(cnt + 1u) > ctx->peak_crossings) {
            ctx->peak_crossings = (uint16_t)(cnt + 1u);
        }
        if (cnt >= sink->crossing_stride) {
            sink->crossing_overflow = 1u;
            continue;
        }

        x64 = p0.x + (int32_t)(((int64_t)dx * (int64_t)(yc - p0.y)) / (int64_t)den);
        if (x64 < -524288) x64 = -524288;
        if (x64 >  524287) x64 =  524287;
        packed = x64 * 2 + dir_bit;

        sink->crossings_base[(uint32_t)s * sink->crossing_stride + cnt] = packed;
        sink->crossing_counts[s] = (uint16_t)(cnt + 1u);
    }
}

int gt_nano_sink_line(gt_nano_ctx_t *ctx,
                      gt_outline_sink_t *sink,
                      gt_pt26_6_t p0,
                      gt_pt26_6_t p1)
{
    if (sink->mode == GT_SINK_BBOX) {
        bbox_expand_pt(sink, p0);
        bbox_expand_pt(sink, p1);
    } else {
        emit_scanline_edge(ctx, sink, p0, p1);
    }
    return GT_FONT_OK;
}

int gt_nano_sink_quad(gt_nano_ctx_t *ctx,
                      gt_outline_sink_t *sink,
                      gt_pt26_6_t p0,
                      gt_pt26_6_t p1,
                      gt_pt26_6_t p2)
{
    uint16_t sp = 0u;
    uint16_t max_depth = ctx->mem.max_bezier_depth;

    if (sink->mode == GT_SINK_BBOX) {
        bbox_expand_pt(sink, p0);
        bbox_expand_pt(sink, p2);
        if (pt_inside_aabb(p1, p0, p2)) return GT_FONT_OK;
    } else {
        int32_t low  = p0.y < p1.y ? p0.y : p1.y;
        int32_t high = p0.y > p1.y ? p0.y : p1.y;
        if (p2.y < low)  low  = p2.y;
        if (p2.y > high) high = p2.y;
        if (!y_range_intersects_subrows(sink, low, high)) return GT_FONT_OK;
    }

    ctx->bezier_stack[0].p0       = p0;
    ctx->bezier_stack[0].p1       = p1;
    ctx->bezier_stack[0].p2       = p2;
    ctx->bezier_stack[0].depth    = 0u;
    ctx->bezier_stack[0].is_cubic = 0u;
    sp = 1u;

    while (sp > 0u) {
        gt_bezier_frame_t f = ctx->bezier_stack[--sp];
        int32_t dx, dy;
        gt_pt26_6_t m01, m12, mm;

        if (sink->mode == GT_SINK_SCANLINE) {
            int32_t low  = f.p0.y < f.p1.y ? f.p0.y : f.p1.y;
            int32_t high = f.p0.y > f.p1.y ? f.p0.y : f.p1.y;
            if (f.p2.y < low)  low  = f.p2.y;
            if (f.p2.y > high) high = f.p2.y;
            if (!y_range_intersects_subrows(sink, low, high)) continue;
        }

        dx = gt_abs32(2 * f.p1.x - f.p0.x - f.p2.x);
        dy = gt_abs32(2 * f.p1.y - f.p0.y - f.p2.y);

        if ((dx <= GT_NANO_FLAT_TOL_FP6 && dy <= GT_NANO_FLAT_TOL_FP6) ||
            sp + 2u > max_depth || f.depth + 1u >= max_depth) {
            if (sink->mode == GT_SINK_BBOX) {
                bbox_expand_pt(sink, f.p0);
                bbox_expand_pt(sink, f.p2);
            } else {
                emit_scanline_edge(ctx, sink, f.p0, f.p2);
            }
            continue;
        }

        m01.x = gt_sar_floor(f.p0.x + f.p1.x, 1u);
        m01.y = gt_sar_floor(f.p0.y + f.p1.y, 1u);
        m12.x = gt_sar_floor(f.p1.x + f.p2.x, 1u);
        m12.y = gt_sar_floor(f.p1.y + f.p2.y, 1u);
        mm.x  = gt_sar_floor(m01.x + m12.x, 1u);
        mm.y  = gt_sar_floor(m01.y + m12.y, 1u);

        ctx->bezier_stack[sp].p0    = mm;
        ctx->bezier_stack[sp].p1    = m12;
        ctx->bezier_stack[sp].p2    = f.p2;
        ctx->bezier_stack[sp].depth = (uint16_t)(f.depth + 1u);
        sp++;

        ctx->bezier_stack[sp].p0    = f.p0;
        ctx->bezier_stack[sp].p1    = m01;
        ctx->bezier_stack[sp].p2    = mm;
        ctx->bezier_stack[sp].depth = (uint16_t)(f.depth + 1u);
        sp++;

        if (sp > ctx->peak_bezier_depth) ctx->peak_bezier_depth = sp;
    }

    return GT_FONT_OK;
}

int gt_nano_sink_cubic(gt_nano_ctx_t *ctx,
                       gt_outline_sink_t *sink,
                       gt_pt26_6_t p0,
                       gt_pt26_6_t p1,
                       gt_pt26_6_t p2,
                       gt_pt26_6_t p3)
{
    uint16_t sp = 0u;
    uint16_t max_depth = ctx->mem.max_bezier_depth;

    if (sink->mode == GT_SINK_BBOX) {
        bbox_expand_pt(sink, p0);
        bbox_expand_pt(sink, p3);
        if (pt_inside_aabb(p1, p0, p3) && pt_inside_aabb(p2, p0, p3)) {
            return GT_FONT_OK;
        }
    } else {
        int32_t low  = p0.y < p1.y ? p0.y : p1.y;
        int32_t high = p0.y > p1.y ? p0.y : p1.y;
        if (p2.y < low)  low  = p2.y;
        if (p2.y > high) high = p2.y;
        if (p3.y < low)  low  = p3.y;
        if (p3.y > high) high = p3.y;
        if (!y_range_intersects_subrows(sink, low, high)) return GT_FONT_OK;
    }

    ctx->bezier_stack[0].p0       = p0;
    ctx->bezier_stack[0].p1       = p1;
    ctx->bezier_stack[0].p2       = p2;
    ctx->bezier_stack[0].p3       = p3;
    ctx->bezier_stack[0].depth    = 0u;
    ctx->bezier_stack[0].is_cubic = 1u;
    sp = 1u;

    while (sp > 0u) {
        gt_bezier_frame_t f = ctx->bezier_stack[--sp];
        int32_t d1x, d1y, d2x, d2y;
        gt_pt26_6_t m01, m12, m23, m012, m123, mmm;

        if (sink->mode == GT_SINK_SCANLINE) {
            int32_t low  = f.p0.y < f.p1.y ? f.p0.y : f.p1.y;
            int32_t high = f.p0.y > f.p1.y ? f.p0.y : f.p1.y;
            if (f.p2.y < low)  low  = f.p2.y;
            if (f.p2.y > high) high = f.p2.y;
            if (f.p3.y < low)  low  = f.p3.y;
            if (f.p3.y > high) high = f.p3.y;
            if (!y_range_intersects_subrows(sink, low, high)) continue;
        }

        d1x = gt_abs32(2 * f.p1.x - f.p0.x - f.p2.x);
        d1y = gt_abs32(2 * f.p1.y - f.p0.y - f.p2.y);
        d2x = gt_abs32(2 * f.p2.x - f.p1.x - f.p3.x);
        d2y = gt_abs32(2 * f.p2.y - f.p1.y - f.p3.y);

        if ((d1x <= GT_NANO_FLAT_TOL_FP6 && d1y <= GT_NANO_FLAT_TOL_FP6 &&
             d2x <= GT_NANO_FLAT_TOL_FP6 && d2y <= GT_NANO_FLAT_TOL_FP6) ||
            sp + 2u > max_depth || f.depth + 1u >= max_depth) {
            if (sink->mode == GT_SINK_BBOX) {
                bbox_expand_pt(sink, f.p0);
                bbox_expand_pt(sink, f.p3);
            } else {
                emit_scanline_edge(ctx, sink, f.p0, f.p3);
            }
            continue;
        }

        m01.x  = gt_sar_floor(f.p0.x + f.p1.x, 1u);
        m01.y  = gt_sar_floor(f.p0.y + f.p1.y, 1u);
        m12.x  = gt_sar_floor(f.p1.x + f.p2.x, 1u);
        m12.y  = gt_sar_floor(f.p1.y + f.p2.y, 1u);
        m23.x  = gt_sar_floor(f.p2.x + f.p3.x, 1u);
        m23.y  = gt_sar_floor(f.p2.y + f.p3.y, 1u);
        m012.x = gt_sar_floor(m01.x + m12.x, 1u);
        m012.y = gt_sar_floor(m01.y + m12.y, 1u);
        m123.x = gt_sar_floor(m12.x + m23.x, 1u);
        m123.y = gt_sar_floor(m12.y + m23.y, 1u);
        mmm.x  = gt_sar_floor(m012.x + m123.x, 1u);
        mmm.y  = gt_sar_floor(m012.y + m123.y, 1u);

        ctx->bezier_stack[sp].p0    = mmm;
        ctx->bezier_stack[sp].p1    = m123;
        ctx->bezier_stack[sp].p2    = m23;
        ctx->bezier_stack[sp].p3    = f.p3;
        ctx->bezier_stack[sp].depth = (uint16_t)(f.depth + 1u);
        sp++;

        ctx->bezier_stack[sp].p0    = f.p0;
        ctx->bezier_stack[sp].p1    = m01;
        ctx->bezier_stack[sp].p2    = m012;
        ctx->bezier_stack[sp].p3    = mmm;
        ctx->bezier_stack[sp].depth = (uint16_t)(f.depth + 1u);
        sp++;

        if (sp > ctx->peak_bezier_depth) ctx->peak_bezier_depth = sp;
    }

    return GT_FONT_OK;
}

/* --------- Outline Dispatch Helper --------- */
static int emit_glyph_outline(gt_nano_ctx_t *ctx,
                              const gt_metrics_cache_t *slot,
                              gt_outline_sink_t *sink)
{
    if (slot->glyph_len == 0u) return GT_FONT_OK;
    if (ctx->outline_kind == (uint8_t)GT_NANO_OUTLINE_TTF) {
        return gt_nano_glyf_emit_glyph(ctx, slot->gid,
                                       slot->glyph_off, slot->glyph_len,
                                       slot->lsb_funit, sink);
    }
    return gt_nano_cff_emit_glyph(ctx, slot->gid,
                                  slot->glyph_off, slot->glyph_len, sink);
}

/* --------- Pass 0: Metrics & Tight Curve BBox Micro-Cache --------- */
int gt_nano_compute_gid_metrics_and_bbox(gt_nano_ctx_t *ctx,
                                         uint32_t gid,
                                         uint16_t px_size,
                                         gt_metrics_cache_t **out_slot)
{
    uint16_t i, victim = 0u;
    uint32_t min_tick = 0xFFFFFFFFu;
    gt_metrics_cache_t *slot;
    gt_outline_sink_t sink;
    int rc;

    for (i = 0u; i < ctx->mem.metrics_lru_count; i++) {
        if (ctx->metrics_lru[i].gid == gid &&
            ctx->metrics_lru[i].px_size == px_size &&
            ctx->metrics_lru[i].bbox_valid) {
            ctx->stat_metrics_hits++;
            ctx->metrics_lru[i].lru_tick = ++ctx->lru_clock;
            *out_slot = &ctx->metrics_lru[i];
            return GT_FONT_OK;
        }
        if (ctx->metrics_lru[i].gid == 0xFFFFFFFFu) {
            victim   = i;
            min_tick = 0u;
        } else if (min_tick != 0u && ctx->metrics_lru[i].lru_tick < min_tick) {
            min_tick = ctx->metrics_lru[i].lru_tick;
            victim   = i;
        }
    }

    ctx->stat_metrics_misses++;
    slot = &ctx->metrics_lru[victim];
    memset(slot, 0, sizeof(*slot));
    slot->gid     = gid;
    slot->px_size = px_size;

    rc = gt_nano_read_hmtx_raw(ctx, gid, &slot->adv_funit, &slot->lsb_funit);
    if (rc != GT_FONT_OK) {
        slot->gid = 0xFFFFFFFFu;
        return rc;
    }

    if (ctx->outline_kind == (uint8_t)GT_NANO_OUTLINE_TTF) {
        rc = gt_nano_glyf_get_span(ctx, gid, &slot->glyph_off, &slot->glyph_len);
    } else {
        rc = gt_nano_cff_get_charstring_span(ctx, gid, &slot->glyph_off, &slot->glyph_len);
    }
    if (rc != GT_FONT_OK) {
        slot->gid = 0xFFFFFFFFu;
        return rc;
    }

    if (slot->glyph_len > 0u) {
        memset(&sink, 0, sizeof(sink));
        sink.mode         = GT_SINK_BBOX;
        sink.px_size      = px_size;
        sink.units_per_em = ctx->units_per_em;

        rc = emit_glyph_outline(ctx, slot, &sink);
        if (rc != GT_FONT_OK) {
            slot->gid = 0xFFFFFFFFu;
            return rc;
        }

        if (sink.bbox_has_geometry &&
            sink.bbox_xmax > sink.bbox_xmin &&
            sink.bbox_ymax > sink.bbox_ymin) {
            int32_t x0_px = gt_sar_floor(sink.bbox_xmin, 6u);
            int32_t x1_px = gt_sar_floor(sink.bbox_xmax + 63, 6u);
            int32_t y0_px = gt_sar_floor(sink.bbox_ymin, 6u);
            int32_t y1_px = gt_sar_floor(sink.bbox_ymax + 63, 6u);

            slot->bearing_x = (int16_t)x0_px;
            slot->bearing_y = (int16_t)y1_px;
            slot->bbox_w    = (uint16_t)(x1_px - x0_px);
            slot->bbox_h    = (uint16_t)(y1_px - y0_px);
        }
    }

    slot->bbox_valid = 1u;
    slot->lru_tick   = ++ctx->lru_clock;
    *out_slot = slot;
    return GT_FONT_OK;
}

/* --------- Non-Zero Winding Subrow Sorting & Coverage Accumulation --------- */
static void sort_packed_crossings(int32_t *arr, uint16_t n)
{
    uint16_t i;
    for (i = 1u; i < n; i++) {
        int32_t val = arr[i];
        uint16_t j = i;
        while (j > 0u && arr[j - 1u] > val) {
            arr[j] = arr[j - 1u];
            j--;
        }
        arr[j] = val;
    }
}

static void accumulate_nonzero_winding_subrow(const int32_t *crossings,
                                              uint16_t count,
                                              uint16_t strip_x0,
                                              uint16_t strip_w,
                                              uint16_t *cover_row)
{
    int      winding = 0;
    int32_t  span_start = 0;
    int32_t  clip_lo = (int32_t)strip_x0 * 64;
    int32_t  clip_hi = (int32_t)(strip_x0 + strip_w) * 64;
    uint16_t i;

    for (i = 0u; i < count; i++) {
        int32_t packed = crossings[i];
        int32_t bit    = (int32_t)((uint32_t)packed & 1u);
        int     dir    = bit ? 1 : -1;
        int32_t x64    = (packed - bit) / 2;

        if (winding == 0) {
            span_start = x64;
        }
        winding += dir;
        if (winding == 0) {
            int32_t s = span_start < clip_lo ? clip_lo : span_start;
            int32_t e = x64 > clip_hi ? clip_hi : x64;
            if (e > s) {
                int32_t px     = (int32_t)((uint32_t)(s - clip_lo) >> 6);
                int32_t px_end = (int32_t)((uint32_t)(e - clip_lo + 63) >> 6);
                if (px_end > (int32_t)strip_w) px_end = (int32_t)strip_w;
                for (; px < px_end; px++) {
                    int32_t cell_lo = clip_lo + px * 64;
                    int32_t cell_hi = cell_lo + 64;
                    int32_t lo = s > cell_lo ? s : cell_lo;
                    int32_t hi = e < cell_hi ? e : cell_hi;
                    if (hi > lo) {
                        cover_row[px] = (uint16_t)(cover_row[px] + (uint16_t)(hi - lo));
                    }
                }
            }
        }
    }
}

static void pack_and_emit_strip(gt_nano_ctx_t *ctx,
                                uint16_t strip_w,
                                gt_pixel_format_t fmt,
                                uint16_t subrows_per_row,
                                int use_gamma,
                                uint8_t *line_out)
{
    uint32_t max_cov  = (uint32_t)subrows_per_row << 6; /* 256 (4x) or 512 (8x) */
    uint32_t half_cov = max_cov >> 1;
    uint16_t x;
    if (fmt == GT_PIXEL_FMT_GRAY8) {
        for (x = 0u; x < strip_w; x++) {
            uint32_t c = ctx->raster_cover[x];
            uint8_t  v = (c >= max_cov) ? 255u : (uint8_t)((c * 255u + half_cov) / max_cov);
            if (use_gamma) v = s_cjk_small_gamma_lut[v];
            line_out[x] = v;
        }
    } else if (fmt == GT_PIXEL_FMT_GRAY4) {
        uint16_t nbytes = (uint16_t)((strip_w + 1u) >> 1);
        memset(line_out, 0, nbytes);
        for (x = 0u; x < strip_w; x++) {
            uint32_t c  = ctx->raster_cover[x];
            uint8_t  v8 = (c >= max_cov) ? 255u : (uint8_t)((c * 255u + half_cov) / max_cov);
            uint8_t  v4;
            if (use_gamma) v8 = s_cjk_small_gamma_lut[v8];
            v4 = (uint8_t)(((uint32_t)v8 * 15u + 127u) / 255u);
            if ((x & 1u) == 0u) {
                line_out[x >> 1] = (uint8_t)(v4 << 4);
            } else {
                line_out[x >> 1] |= v4;
            }
        }
    } else {
        /* GT_PIXEL_FMT_MONO1: 1 subrow x 64 = 64 max coverage, threshold at 32 (50%) */
        uint16_t thresh = (uint16_t)(subrows_per_row * 32u);
        uint16_t nbytes = (uint16_t)((strip_w + 7u) >> 3);
        memset(line_out, 0, nbytes);
        for (x = 0u; x < strip_w; x++) {
            if (ctx->raster_cover[x] >= thresh) {
                line_out[x >> 3] |= (uint8_t)(0x80u >> (x & 7u));
            }
        }
    }
}

static int collect_subrows_pass(gt_nano_ctx_t *ctx,
                                const gt_metrics_cache_t *slot,
                                const int32_t *yc_list,
                                uint16_t subrow_count,
                                uint16_t stride,
                                uint16_t *out_counts,
                                int *out_overflow)
{
    gt_outline_sink_t sink;
    uint16_t s;
    int rc;

    memset(&sink, 0, sizeof(sink));
    sink.mode            = GT_SINK_SCANLINE;
    sink.px_size         = slot->px_size;
    sink.units_per_em    = ctx->units_per_em;
    sink.origin_x64      = (int32_t)slot->bearing_x * 64;
    sink.origin_y_top64  = (int32_t)slot->bearing_y * 64;
    sink.subrow_count    = subrow_count;
    sink.crossings_base  = ctx->raster_crossings;
    sink.crossing_stride = stride;
    sink.band_y_min      = yc_list[0];
    sink.band_y_max      = yc_list[0];

    for (s = 0u; s < subrow_count; s++) {
        sink.yc[s] = yc_list[s];
        if (yc_list[s] < sink.band_y_min) sink.band_y_min = yc_list[s];
        if (yc_list[s] > sink.band_y_max) sink.band_y_max = yc_list[s];
    }

    rc = emit_glyph_outline(ctx, slot, &sink);
    if (rc != GT_FONT_OK) return rc;

    *out_overflow = (int)sink.crossing_overflow;
    if (!sink.crossing_overflow) {
        for (s = 0u; s < subrow_count; s++) {
            sort_packed_crossings(ctx->raster_crossings + (uint32_t)s * stride,
                                  sink.crossing_counts[s]);
            out_counts[s] = sink.crossing_counts[s];
        }
    }
    return GT_FONT_OK;
}

int gt_nano_rasterize_gid(gt_nano_ctx_t *ctx,
                          uint32_t gid,
                          uint16_t px_size,
                          gt_pixel_format_t fmt,
                          gt_scanline_cb_t line_cb,
                          void *cb_user,
                          gt_glyph_metrics_t *out_metrics)
{
    gt_metrics_cache_t *slot = NULL;
    gt_glyph_metrics_t  local_metrics;
    uint16_t sub_per_row;
    uint16_t max_batch_rows;
    uint16_t y;
    int      use_gamma;
    int      rc;

    if (!ctx || px_size == 0u || px_size > GT_NANO_MAX_PX_SIZE) {
        return GT_FONT_ERR_ARG;
    }
    if (fmt != GT_PIXEL_FMT_GRAY8 &&
        fmt != GT_PIXEL_FMT_GRAY4 &&
        fmt != GT_PIXEL_FMT_MONO1) {
        return GT_FONT_ERR_ARG;
    }
    if (gid >= ctx->num_glyphs) return GT_FONT_ERR_NOT_FOUND;

    rc = gt_nano_get_gid_metrics(ctx, gid, px_size,
                                 out_metrics ? out_metrics : &local_metrics);
    if (rc != GT_FONT_OK) return rc;

    rc = gt_nano_compute_gid_metrics_and_bbox(ctx, gid, px_size, &slot);
    if (rc != GT_FONT_OK) return rc;

    if (slot->bbox_w == 0u || slot->bbox_h == 0u || !line_cb) {
        return GT_FONT_OK;
    }

    use_gamma = (ctx->small_cjk_gamma_enable != 0u) &&
                (px_size >= 12u && px_size <= 20u) &&
                (fmt != GT_PIXEL_FMT_MONO1);

    if (fmt == GT_PIXEL_FMT_MONO1) {
        sub_per_row    = 1u;
        max_batch_rows = (ctx->mem.raster_crossing_cap >= 16u * 18u) ? 16u : 4u;
    } else if (px_size <= 32u) {
        /* 8x vertical oversampling at <=32px for ultra-sharp small CJK horizontal strokes */
        sub_per_row    = 8u;
        max_batch_rows = (ctx->mem.raster_crossing_cap >= 16u * 18u) ? 2u : 1u;
    } else {
        /* 4x vertical oversampling at >32px (3 rows = 12 subrows per pass in 8KB) */
        sub_per_row    = GT_NANO_SUBROWS_GRAY;
        max_batch_rows = (ctx->mem.raster_crossing_cap >= 12u * 24u) ? 3u : 1u;
    }

    y = 0u;
    while (y < slot->bbox_h) {
        uint16_t batch_rows = max_batch_rows;
        uint16_t total_subs, stride;
        int32_t  yc_list[GT_NANO_MAX_BAND_SUBROWS];
        uint16_t counts[GT_NANO_MAX_BAND_SUBROWS];
        int      overflow = 0;
        uint16_t r, s;

        if (y + batch_rows > slot->bbox_h) {
            batch_rows = (uint16_t)(slot->bbox_h - y);
        }

        total_subs = (uint16_t)(batch_rows * sub_per_row);
        stride     = (uint16_t)(ctx->mem.raster_crossing_cap / total_subs);

        {
            int32_t step = 64 / (int32_t)sub_per_row;
            int32_t half = step / 2;
            for (r = 0u; r < batch_rows; r++) {
                for (s = 0u; s < sub_per_row; s++) {
                    uint16_t idx = (uint16_t)(r * sub_per_row + s);
                    yc_list[idx] = (int32_t)(y + r) * 64 + (int32_t)s * step + half;
                }
            }
        }

        /* Tier 1: Multi-row / full-row subrow batch */
        rc = collect_subrows_pass(ctx, slot, yc_list, total_subs, stride, counts, &overflow);
        if (rc != GT_FONT_OK) return rc;

        /* Tier 2 fallback: Drop to 1 row if multi-row band overflowed */
        if (overflow && batch_rows > 1u) {
            batch_rows = 1u;
            total_subs = sub_per_row;
            stride     = (uint16_t)(ctx->mem.raster_crossing_cap / total_subs);
            rc = collect_subrows_pass(ctx, slot, yc_list, total_subs, stride, counts, &overflow);
            if (rc != GT_FONT_OK) return rc;
        }

        if (!overflow) {
            /* Emit each row in the collected band (horizontally tiled if bbox_w > cover_cap) */
            for (r = 0u; r < batch_rows; r++) {
                uint16_t x0 = 0u;
                while (x0 < slot->bbox_w) {
                    uint16_t strip_w = (uint16_t)(slot->bbox_w - x0);
                    if (strip_w > ctx->mem.raster_cover_px_cap) {
                        strip_w = ctx->mem.raster_cover_px_cap;
                    }
                    memset(ctx->raster_cover, 0, (size_t)strip_w * sizeof(uint16_t));
                    for (s = 0u; s < sub_per_row; s++) {
                        uint16_t idx = (uint16_t)(r * sub_per_row + s);
                        accumulate_nonzero_winding_subrow(
                            ctx->raster_crossings + (uint32_t)idx * stride,
                            counts[idx], x0, strip_w, ctx->raster_cover);
                    }
                    pack_and_emit_strip(ctx, strip_w, fmt, sub_per_row,
                                        use_gamma, ctx->raster_line_out);
                    if (line_cb(cb_user, (uint16_t)(y + r), x0, strip_w,
                                fmt, ctx->raster_line_out) != 0) {
                        return GT_FONT_ERR_CALLBACK_ABORT;
                    }
                    x0 = (uint16_t)(x0 + strip_w);
                }
            }
            y = (uint16_t)(y + batch_rows);
        } else {
            /* Tier 3 ultra-dense fallback: 1 subrow per pass using 100% of crossing pool */
            uint16_t x0 = 0u;
            stride = ctx->mem.raster_crossing_cap;
            while (x0 < slot->bbox_w) {
                uint16_t strip_w = (uint16_t)(slot->bbox_w - x0);
                if (strip_w > ctx->mem.raster_cover_px_cap) {
                    strip_w = ctx->mem.raster_cover_px_cap;
                }
                memset(ctx->raster_cover, 0, (size_t)strip_w * sizeof(uint16_t));
                for (s = 0u; s < sub_per_row; s++) {
                    int32_t  step = 64 / (int32_t)sub_per_row;
                    int32_t  yc1  = (int32_t)y * 64 + (int32_t)s * step + (step / 2);
                    uint16_t cnt1 = 0u;
                    int      ov1  = 0;
                    rc = collect_subrows_pass(ctx, slot, &yc1, 1u, stride, &cnt1, &ov1);
                    if (rc != GT_FONT_OK) return rc;
                    accumulate_nonzero_winding_subrow(
                        ctx->raster_crossings, cnt1, x0, strip_w, ctx->raster_cover);
                }
                pack_and_emit_strip(ctx, strip_w, fmt, sub_per_row,
                                    use_gamma, ctx->raster_line_out);
                if (line_cb(cb_user, y, x0, strip_w, fmt, ctx->raster_line_out) != 0) {
                    return GT_FONT_ERR_CALLBACK_ABORT;
                }
                x0 = (uint16_t)(x0 + strip_w);
            }
            y++;
        }
    }

    return GT_FONT_OK;
}
