/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * gt_nanotype_raster.c
 * Zero-Malloc, Zero-64Bit-SoftDiv Non-Zero Winding Streaming Scanline Rasterizer
 * with Single-Pass Compact 26.6 Contour Chain Caching (`P4 -> P3` Relocation).
 *
 * Key embedded innovations:
 * 1. `GT_SINK_BBOX_AND_CACHE`: Pass 0 tight curve bbox scan simultaneously captures
 *    flattened 26.6 segments as compact connected delta chains into idle Partition 4,
 *    then relocates into `[Partition 3 + Partition 4 front]` -> cuts 13..43 `glyf/CFF`
 *    Flash parse & Bezier subdivision passes down to 1 pass (with automatic lossless
 *    streaming fallback if an ultra-large glyph exceeds cache capacity)!
 * 2. Zero 64-bit soft division (`0 __aeabi_ldivmod` on 32-bit ARM Cortex-M):
 *    - 32-bit hardware `SDIV` exact coordinate scaling
 *    - `O(1)` subrow range shift + zero-div vertical edge fast-path + 32-bit `SDIV` step
 *    - Split partial/interior full-pixel Non-Zero Winding span accumulation
 *    - Power-of-two shift coverage normalization in `pack_and_emit_strip`.
 * 3. ROM-resident small-CJK (12..20px) Gamma ~1.45 contrast enhancement LUT (0 B RAM).
 */
#include "gt_nanotype_internal.h"

#define GT_NANO_MIN_ACTIVE_CROSSINGS 64u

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
    /*
     * 32-bit hardware `SDIV` fast path (100% bit-exact):
     * All TTF simple/translated points (including 0.5-funit midpoints) and CFF points
     * have lower 9 bits == 0 (`coord_fp16` is a multiple of 512).
     * Dividing both numerator and denominator (`upm << 10`) by 512 gives:
     *   round((coord_fp16 / 512) * px_size / (2 * upm)).
     * For |funit| <= 4096 (|coord_fp16| <= 268,435,456) and px_size <= 2048:
     *   |num| + upm <= 1,073,758,208 < INT32_MAX.
     */
    if (((uint32_t)coord_fp16 & 511u) == 0u &&
        coord_fp16 >= -268435456 && coord_fp16 <= 268435456 &&
        px_size <= GT_NANO_MAX_PX_SIZE) {
        int32_t c7  = coord_fp16 / 512;
        int32_t num = c7 * (int32_t)px_size;
        int32_t den = (int32_t)upm << 1;
        if (num >= 0) {
            return (num + (int32_t)upm) / den;
        }
        return -(((-num) + (int32_t)upm) / den);
    }

    /* General exact path for 2x2 affine composites (0 libgcc __aeabi_ldivmod) */
    {
        uint32_t den = (uint32_t)upm << 10; /* upm <= 16384 -> den <= 16,777,216 */
        if (coord_fp16 >= 0) {
            uint64_t num = (uint64_t)(uint32_t)coord_fp16 * (uint64_t)px_size +
                           (uint64_t)(den >> 1);
            return (int32_t)gt_u64_div_u32(num, den);
        } else {
            uint64_t abs_c = (uint64_t)(-(int64_t)coord_fp16);
            uint64_t num   = abs_c * (uint64_t)px_size + (uint64_t)(den >> 1);
            return -(int32_t)gt_u64_div_u32(num, den);
        }
    }
}

gt_pt26_6_t gt_nano_transform_pt_identity(const gt_outline_sink_t *sink,
                                          int32_t tx_fp16,
                                          int32_t ty_fp16)
{
    int32_t x64    = scale_fp16_to_fp6(tx_fp16, sink->px_size, sink->units_per_em);
    int32_t y64_up = scale_fp16_to_fp6(ty_fp16, sink->px_size, sink->units_per_em);
    gt_pt26_6_t pt;

    if (sink->mode != GT_SINK_SCANLINE) {
        pt.x = x64;
        pt.y = y64_up;
    } else {
        pt.x = x64 - sink->origin_x64;
        pt.y = sink->origin_y_top64 - y64_up;
    }
    return pt;
}

gt_pt26_6_t gt_nano_transform_pt(const gt_outline_sink_t *sink,
                                 const gt_affine2d_t *xfm,
                                 int32_t fx_fp16,
                                 int32_t fy_fp16)
{
    int32_t tx, ty;

    if (xfm->m00 == 0x10000 && xfm->m11 == 0x10000 &&
        xfm->m01 == 0       && xfm->m10 == 0) {
        tx = fx_fp16 + xfm->dx;
        ty = fy_fp16 + xfm->dy;
    } else {
        tx = gt_sar64_floor((int64_t)xfm->m00 * (int64_t)fx_fp16 +
                            (int64_t)xfm->m01 * (int64_t)fy_fp16 + 0x8000LL, 16u) + xfm->dx;
        ty = gt_sar64_floor((int64_t)xfm->m10 * (int64_t)fx_fp16 +
                            (int64_t)xfm->m11 * (int64_t)fy_fp16 + 0x8000LL, 16u) + xfm->dy;
    }
    return gt_nano_transform_pt_identity(sink, tx, ty);
}

/* --------- Tight Bounding Box, Contour Delta Cache & Scanline Edge Sink --------- */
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

void gt_nano_sink_finish_cache(gt_outline_sink_t *sink)
{
    if (sink->cache_chain_open && !sink->cache_overflow && sink->cache_buf) {
        uint16_t chain_bytes = (uint16_t)(sink->cache_pos - sink->cache_chain_hdr_pos);
        uint8_t *hdr         = sink->cache_buf + sink->cache_chain_hdr_pos;
        gt_put_le16(hdr + 0, chain_bytes);
        gt_put_le16(hdr + 2, (uint16_t)sink->cache_chain_ymin);
        gt_put_le16(hdr + 4, (uint16_t)sink->cache_chain_ymax);
    }
    sink->cache_chain_open = 0u;
}

static void bbox_and_cache_seg(gt_outline_sink_t *sink,
                               gt_pt26_6_t p0,
                               gt_pt26_6_t p1)
{
    bbox_expand_pt(sink, p0);
    bbox_expand_pt(sink, p1);

    if (sink->mode != GT_SINK_BBOX_AND_CACHE ||
        sink->cache_overflow || !sink->cache_buf) {
        return;
    }

    if (p0.x == p1.x && p0.y == p1.y) {
        return;
    }

    if (p0.x < -32768 || p0.x > 32767 || p0.y < -32768 || p0.y > 32767 ||
        p1.x < -32768 || p1.x > 32767 || p1.y < -32768 || p1.y > 32767) {
        sink->cache_overflow   = 1u;
        sink->cache_chain_open = 0u;
        return;
    }

    if (!sink->cache_chain_open ||
        p0.x != (int32_t)sink->cache_prev_x ||
        p0.y != (int32_t)sink->cache_prev_y) {
        gt_nano_sink_finish_cache(sink);
        if ((uint32_t)sink->cache_pos + 10u > (uint32_t)sink->cache_cap) {
            sink->cache_overflow = 1u;
            return;
        }
        {
            uint8_t *hdr              = sink->cache_buf + sink->cache_pos;
            sink->cache_chain_hdr_pos = sink->cache_pos;
            gt_put_le16(hdr + 6, (uint16_t)(int16_t)p0.x);
            gt_put_le16(hdr + 8, (uint16_t)(int16_t)p0.y);
            sink->cache_chain_ymin = (int16_t)p0.y;
            sink->cache_chain_ymax = (int16_t)p0.y;
            sink->cache_prev_x     = (int16_t)p0.x;
            sink->cache_prev_y     = (int16_t)p0.y;
            sink->cache_pos        = (uint16_t)(sink->cache_pos + 10u);
            sink->cache_chain_open = 1u;
        }
    }

    {
        int32_t  dx  = p1.x - (int32_t)sink->cache_prev_x;
        int32_t  dy  = p1.y - (int32_t)sink->cache_prev_y;
        uint8_t *dst = sink->cache_buf + sink->cache_pos;

        if ((int16_t)p1.y < sink->cache_chain_ymin) sink->cache_chain_ymin = (int16_t)p1.y;
        if ((int16_t)p1.y > sink->cache_chain_ymax) sink->cache_chain_ymax = (int16_t)p1.y;

        if (dx >= -7 && dx <= 7 && dy >= -8 && dy <= 7) {
            if ((uint32_t)sink->cache_pos + 1u > (uint32_t)sink->cache_cap) {
                sink->cache_overflow = 1u;
                return;
            }
            dst[0] = (uint8_t)(((uint32_t)(dx + 8) << 4) | (uint32_t)(dy + 8));
            sink->cache_pos = (uint16_t)(sink->cache_pos + 1u);
        } else if (dx >= -128 && dx <= 127 && dy >= -128 && dy <= 127) {
            if ((uint32_t)sink->cache_pos + 3u > (uint32_t)sink->cache_cap) {
                sink->cache_overflow = 1u;
                return;
            }
            dst[0] = 0x00u;
            dst[1] = (uint8_t)(int8_t)dx;
            dst[2] = (uint8_t)(int8_t)dy;
            sink->cache_pos = (uint16_t)(sink->cache_pos + 3u);
        } else {
            if ((uint32_t)sink->cache_pos + 5u > (uint32_t)sink->cache_cap) {
                sink->cache_overflow = 1u;
                return;
            }
            dst[0] = 0x01u;
            gt_put_le16(dst + 1, (uint16_t)(int16_t)p1.x);
            gt_put_le16(dst + 3, (uint16_t)(int16_t)p1.y);
            sink->cache_pos = (uint16_t)(sink->cache_pos + 5u);
        }
        sink->cache_prev_x = (int16_t)p1.x;
        sink->cache_prev_y = (int16_t)p1.y;
    }
}

#if !defined(GT_NANO_DISABLE_GLYF) || !defined(GT_NANO_DISABLE_CFF)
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
#endif

static void emit_scanline_edge(gt_nano_ctx_t *ctx,
                               gt_outline_sink_t *sink,
                               gt_pt26_6_t p0,
                               gt_pt26_6_t p1)
{
    int32_t  low, high, den, dx, dir_bit;
    uint16_t s, s_start, s_end;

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

    /* O(1) exact subrow index range `[s_start, s_end)` via uniform subrow step shift */
    if (sink->subrow_step_shift > 0 && sink->subrow_count > 1u) {
        int32_t yc0  = sink->yc[0];
        int32_t step = 1 << sink->subrow_step_shift;
        if (high <= yc0) return;
        if (low <= yc0) {
            s_start = 0u;
        } else {
            int32_t ds = (low - yc0 + step - 1) >> sink->subrow_step_shift;
            if (ds >= (int32_t)sink->subrow_count) return;
            s_start = (uint16_t)ds;
        }
        {
            int32_t de = ((high - 1 - yc0) >> sink->subrow_step_shift) + 1;
            if (de <= (int32_t)s_start) return;
            s_end = (de > (int32_t)sink->subrow_count) ? sink->subrow_count : (uint16_t)de;
        }
    } else {
        s_start = 0u;
        s_end   = sink->subrow_count;
    }

    dx  = p1.x - p0.x;
    den = p1.y - p0.y;
    if (dx == 0) {
        /* Vertical edge fast path: 0 divisions, 0 multiplies */
        int32_t x64 = p0.x;
        int32_t packed;
        if (x64 < -524288) x64 = -524288;
        if (x64 >  524287) x64 =  524287;
        packed = x64 * 2 + dir_bit;

        for (s = s_start; s < s_end; s++) {
            int32_t  yc = sink->yc[s];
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
            sink->crossings_base[(uint32_t)s * sink->crossing_stride + cnt] = packed;
            sink->crossing_counts[s] = (uint16_t)(cnt + 1u);
        }
        return;
    }

    {
        /*
         * 32-bit hardware `SDIV` fast path (100% bit-exact):
         * For yc in [low, high), |yc - p0.y| <= |den| <= 32767,
         * so |dx * (yc - p0.y)| <= 1,073,676,289 < INT32_MAX.
         */
        int use_i32    = (dx >= -32767 && dx <= 32767 && den >= -32767 && den <= 32767);
        uint32_t u_den = use_i32 ? 0u : (uint32_t)(den < 0 ? -(int64_t)den : (int64_t)den);

        for (s = s_start; s < s_end; s++) {
            int32_t  yc = sink->yc[s];
            int32_t  x64, packed;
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

            if (use_i32) {
                x64 = p0.x + ((dx * (yc - p0.y)) / den);
            } else {
                int64_t  prod   = (int64_t)dx * (int64_t)(yc - p0.y);
                uint64_t u_prod = (uint64_t)(prod < 0 ? -prod : prod);
                int32_t  q      = (int32_t)gt_u64_div_u32(u_prod, u_den);
                if ((prod < 0) != (den < 0)) q = -q;
                x64 = p0.x + q;
            }
            if (x64 < -524288) x64 = -524288;
            if (x64 >  524287) x64 =  524287;
            packed = x64 * 2 + dir_bit;

            sink->crossings_base[(uint32_t)s * sink->crossing_stride + cnt] = packed;
            sink->crossing_counts[s] = (uint16_t)(cnt + 1u);
        }
    }
}

static void replay_cached_outline_to_sink(gt_nano_ctx_t *ctx,
                                          const uint8_t *cache_ptr,
                                          uint16_t cache_len,
                                          gt_outline_sink_t *sink)
{
    uint16_t off = 0u;
    int32_t  ox  = sink->origin_x64;
    int32_t  oy  = sink->origin_y_top64;

    while ((uint32_t)off + 10u <= (uint32_t)cache_len) {
        const uint8_t *hdr         = cache_ptr + off;
        uint16_t       chain_bytes = gt_le16(hdr + 0);
        int16_t        ymin_up     = (int16_t)gt_le16(hdr + 2);
        int16_t        ymax_up     = (int16_t)gt_le16(hdr + 4);
        int32_t        chain_low   = oy - (int32_t)ymax_up;
        int32_t        chain_high  = oy - (int32_t)ymin_up;
        uint16_t       chain_end   = (uint16_t)(off + chain_bytes);

        if (chain_bytes < 10u || chain_end > cache_len) break;

        /* O(1) contour/chain Y-band skip */
        if (chain_high <= sink->band_y_min || chain_low > sink->band_y_max) {
            off = chain_end;
            continue;
        }

        {
            int32_t     cur_x = (int32_t)(int16_t)gt_le16(hdr + 6);
            int32_t     cur_y = (int32_t)(int16_t)gt_le16(hdr + 8);
            gt_pt26_6_t p_prev;
            uint16_t    pos = (uint16_t)(off + 10u);

            p_prev.x = cur_x - ox;
            p_prev.y = oy - cur_y;

            while (pos < chain_end) {
                uint8_t     b0 = cache_ptr[pos++];
                gt_pt26_6_t p_cur;

                if (b0 >= 0x10u) {
                    cur_x += (int32_t)(b0 >> 4) - 8;
                    cur_y += (int32_t)(b0 & 0x0Fu) - 8;
                } else if (b0 == 0x00u) {
                    cur_x += (int32_t)(int8_t)cache_ptr[pos];
                    cur_y += (int32_t)(int8_t)cache_ptr[pos + 1u];
                    pos    = (uint16_t)(pos + 2u);
                } else {
                    cur_x = (int32_t)(int16_t)gt_le16(cache_ptr + pos);
                    cur_y = (int32_t)(int16_t)gt_le16(cache_ptr + pos + 2u);
                    pos   = (uint16_t)(pos + 4u);
                }

                p_cur.x = cur_x - ox;
                p_cur.y = oy - cur_y;
                if (p_cur.y != p_prev.y) {
                    emit_scanline_edge(ctx, sink, p_prev, p_cur);
                }
                p_prev = p_cur;
            }
        }

        off = chain_end;
    }
}

int gt_nano_sink_line(gt_nano_ctx_t *ctx,
                      gt_outline_sink_t *sink,
                      gt_pt26_6_t p0,
                      gt_pt26_6_t p1)
{
    if (sink->mode != GT_SINK_SCANLINE) {
        bbox_and_cache_seg(sink, p0, p1);
    } else {
        emit_scanline_edge(ctx, sink, p0, p1);
    }
    return GT_FONT_OK;
}

static inline int32_t mid_y_for_sink(const gt_outline_sink_t *sink, int32_t y0, int32_t y1)
{
    /*
     * In `GT_SINK_SCANLINE`, Y is top-down (`oy - y_up`), where `floor(((oy-y0)+(oy-y1))/2)
     * == oy - ceil((y0+y1)/2)`. Using exact `ceil((y0+y1)/2) = -floor((-y0-y1)/2)` when
     * subdividing in Y-up `GT_SINK_BBOX_AND_CACHE` guarantees 100% bit-exact parity
     * between cached replay (8KB) and uncached scanline streaming (3KB/4KB overflow)!
     */
    if (sink->mode == GT_SINK_BBOX_AND_CACHE) {
        return -gt_sar_floor(-(y0 + y1), 1u);
    }
    return gt_sar_floor(y0 + y1, 1u);
}

int gt_nano_sink_quad(gt_nano_ctx_t *ctx,
                      gt_outline_sink_t *sink,
                      gt_pt26_6_t p0,
                      gt_pt26_6_t p1,
                      gt_pt26_6_t p2)
{
#if defined(GT_NANO_DISABLE_GLYF)
    (void)ctx;
    (void)sink;
    (void)p0;
    (void)p1;
    (void)p2;
    return GT_FONT_ERR_UNSUPPORTED;
#else
    uint16_t sp = 0u;
    uint16_t max_depth = ctx->mem.max_bezier_depth;

    if (sink->mode == GT_SINK_BBOX) {
        bbox_expand_pt(sink, p0);
        bbox_expand_pt(sink, p2);
        if (pt_inside_aabb(p1, p0, p2)) return GT_FONT_OK;
    } else if (sink->mode == GT_SINK_SCANLINE) {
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
            if (sink->mode != GT_SINK_SCANLINE) {
                bbox_and_cache_seg(sink, f.p0, f.p2);
            } else {
                emit_scanline_edge(ctx, sink, f.p0, f.p2);
            }
            continue;
        }

        m01.x = gt_sar_floor(f.p0.x + f.p1.x, 1u);
        m01.y = mid_y_for_sink(sink, f.p0.y, f.p1.y);
        m12.x = gt_sar_floor(f.p1.x + f.p2.x, 1u);
        m12.y = mid_y_for_sink(sink, f.p1.y, f.p2.y);
        mm.x  = gt_sar_floor(m01.x + m12.x, 1u);
        mm.y  = mid_y_for_sink(sink, m01.y, m12.y);

        /* Push right half first so left half pops next in path order */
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
#endif
}

int gt_nano_sink_cubic(gt_nano_ctx_t *ctx,
                       gt_outline_sink_t *sink,
                       gt_pt26_6_t p0,
                       gt_pt26_6_t p1,
                       gt_pt26_6_t p2,
                       gt_pt26_6_t p3)
{
#if defined(GT_NANO_DISABLE_CFF)
    (void)ctx;
    (void)sink;
    (void)p0;
    (void)p1;
    (void)p2;
    (void)p3;
    return GT_FONT_ERR_UNSUPPORTED;
#else
    uint16_t sp = 0u;
    uint16_t max_depth = ctx->mem.max_bezier_depth;

    if (sink->mode == GT_SINK_BBOX) {
        bbox_expand_pt(sink, p0);
        bbox_expand_pt(sink, p3);
        if (pt_inside_aabb(p1, p0, p3) && pt_inside_aabb(p2, p0, p3)) {
            return GT_FONT_OK;
        }
    } else if (sink->mode == GT_SINK_SCANLINE) {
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
            if (sink->mode != GT_SINK_SCANLINE) {
                bbox_and_cache_seg(sink, f.p0, f.p3);
            } else {
                emit_scanline_edge(ctx, sink, f.p0, f.p3);
            }
            continue;
        }

        m01.x  = gt_sar_floor(f.p0.x + f.p1.x, 1u);
        m01.y  = mid_y_for_sink(sink, f.p0.y, f.p1.y);
        m12.x  = gt_sar_floor(f.p1.x + f.p2.x, 1u);
        m12.y  = mid_y_for_sink(sink, f.p1.y, f.p2.y);
        m23.x  = gt_sar_floor(f.p2.x + f.p3.x, 1u);
        m23.y  = mid_y_for_sink(sink, f.p2.y, f.p3.y);
        m012.x = gt_sar_floor(m01.x + m12.x, 1u);
        m012.y = mid_y_for_sink(sink, m01.y, m12.y);
        m123.x = gt_sar_floor(m12.x + m23.x, 1u);
        m123.y = mid_y_for_sink(sink, m12.y, m23.y);
        mmm.x  = gt_sar_floor(m012.x + m123.x, 1u);
        mmm.y  = mid_y_for_sink(sink, m012.y, m123.y);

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
#endif
}

/* --------- Outline Dispatch & Staging Helpers --------- */
static int lookup_glyph_span(gt_nano_ctx_t *ctx,
                             uint32_t gid,
                             uint32_t *out_off,
                             uint32_t *out_len)
{
#if defined(GT_NANO_DISABLE_CFF)
    return gt_nano_glyf_get_span(ctx, gid, out_off, out_len);
#elif defined(GT_NANO_DISABLE_GLYF)
    return gt_nano_cff_get_charstring_span(ctx, gid, out_off, out_len);
#else
    if (ctx->outline_kind == (uint8_t)GT_NANO_OUTLINE_TTF) {
        return gt_nano_glyf_get_span(ctx, gid, out_off, out_len);
    }
    return gt_nano_cff_get_charstring_span(ctx, gid, out_off, out_len);
#endif
}

static int emit_glyph_outline(gt_nano_ctx_t *ctx,
                              const gt_metrics_cache_t *slot,
                              gt_outline_sink_t *sink)
{
    int rc;
    /* Any fresh outline parse reuses Partition 3 stacks -> invalidate P3 contour cache */
    ctx->cached_outline_gid = 0xFFFFFFFFu;
    ctx->cached_outline_len = 0u;

    if (slot->glyph_len == 0u) return GT_FONT_OK;
#if defined(GT_NANO_DISABLE_CFF)
    rc = gt_nano_glyf_emit_glyph(ctx, slot->gid,
                                 slot->glyph_off, slot->glyph_len,
                                 slot->lsb_funit, sink);
#elif defined(GT_NANO_DISABLE_GLYF)
    rc = gt_nano_cff_emit_glyph(ctx, slot->gid,
                                slot->glyph_off, slot->glyph_len, sink);
#else
    if (ctx->outline_kind == (uint8_t)GT_NANO_OUTLINE_TTF) {
        rc = gt_nano_glyf_emit_glyph(ctx, slot->gid,
                                     slot->glyph_off, slot->glyph_len,
                                     slot->lsb_funit, sink);
    } else {
        rc = gt_nano_cff_emit_glyph(ctx, slot->gid,
                                    slot->glyph_off, slot->glyph_len, sink);
    }
#endif
    if (rc == GT_FONT_OK && sink->mode == GT_SINK_BBOX_AND_CACHE) {
        gt_nano_sink_finish_cache(sink);
    }
    return rc;
}

static uint16_t calc_contour_cache_cap(const gt_nano_ctx_t *ctx)
{
    uint32_t stage_cap = ctx->mem.scanline_raster_bytes;
    uint32_t max_reloc = ctx->mem.parse_subr_stack_bytes;
    if (ctx->mem.raster_crossing_cap > GT_NANO_MIN_ACTIVE_CROSSINGS) {
        max_reloc += (uint32_t)(ctx->mem.raster_crossing_cap - GT_NANO_MIN_ACTIVE_CROSSINGS) *
                     (uint32_t)sizeof(int32_t);
    }
    if (stage_cap > max_reloc) stage_cap = max_reloc;
    if (stage_cap > 32760u)    stage_cap = 32760u;
    return (uint16_t)stage_cap;
}

static int run_bbox_and_cache_pass(gt_nano_ctx_t *ctx,
                                   const gt_metrics_cache_t *slot,
                                   gt_outline_sink_t *sink)
{
    uint8_t *p4_stage = (uint8_t *)ctx->raster_crossings;
    uint16_t cap      = calc_contour_cache_cap(ctx);
    int rc;

    memset(sink, 0, sizeof(*sink));
    sink->mode         = GT_SINK_BBOX_AND_CACHE;
    sink->px_size      = slot->px_size;
    sink->units_per_em = ctx->units_per_em;
    sink->cache_buf    = p4_stage;
    sink->cache_cap    = cap;

    rc = emit_glyph_outline(ctx, slot, sink);
    if (rc != GT_FONT_OK) return rc;

    if (!sink->cache_overflow && sink->cache_pos > 0u) {
        memmove(ctx->p3_base, p4_stage, sink->cache_pos);
        ctx->cached_outline_gid = slot->gid;
        ctx->cached_outline_px  = slot->px_size;
        ctx->cached_outline_len = sink->cache_pos;
    }
    return GT_FONT_OK;
}

/* --------- Pass 0: Metrics, Tight Curve BBox & P3 Contour Pre-Cache --------- */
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

    rc = lookup_glyph_span(ctx, gid, &slot->glyph_off, &slot->glyph_len);
    if (rc != GT_FONT_OK) {
        slot->gid = 0xFFFFFFFFu;
        return rc;
    }

    if (slot->glyph_len > 0u) {
        rc = run_bbox_and_cache_pass(ctx, slot, &sink);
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
        int32_t  val = arr[i];
        uint16_t j   = i;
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
    int      winding    = 0;
    int32_t  span_start = 0;
    int32_t  clip_lo    = (int32_t)strip_x0 * 64;
    int32_t  clip_hi    = (int32_t)(strip_x0 + strip_w) * 64;
    uint16_t i;

    for (i = 0u; i < count; i++) {
        int32_t packed = crossings[i];
        int32_t bit    = packed & 1;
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
                int32_t s_rel = s - clip_lo;
                int32_t e_rel = e - clip_lo;
                int32_t px0   = s_rel >> 6;
                int32_t px1   = e_rel >> 6;
                if (px0 == px1) {
                    cover_row[px0] = (uint16_t)(cover_row[px0] + (uint16_t)(e_rel - s_rel));
                } else {
                    int32_t px;
                    int32_t right_rem = e_rel & 63;
                    cover_row[px0] = (uint16_t)(cover_row[px0] + (uint16_t)(64 - (s_rel & 63)));
                    for (px = px0 + 1; px < px1; px++) {
                        cover_row[px] = (uint16_t)(cover_row[px] + 64u);
                    }
                    if (right_rem > 0 && px1 < (int32_t)strip_w) {
                        cover_row[px1] = (uint16_t)(cover_row[px1] + (uint16_t)right_rem);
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
    uint32_t max_cov   = (uint32_t)subrows_per_row << 6; /* 256 (4x) or 512 (8x) */
    uint32_t half_cov  = max_cov >> 1;
    uint32_t cov_shift = (subrows_per_row == 8u) ? 9u : ((subrows_per_row == 4u) ? 8u : 6u);
    uint16_t x;

    if (fmt == GT_PIXEL_FMT_GRAY8) {
        for (x = 0u; x < strip_w; x++) {
            uint32_t c = ctx->raster_cover[x];
            uint8_t  v = (c >= max_cov) ? 255u : (uint8_t)((c * 255u + half_cov) >> cov_shift);
            if (use_gamma) v = s_cjk_small_gamma_lut[v];
            line_out[x] = v;
        }
    } else if (fmt == GT_PIXEL_FMT_GRAY4) {
        uint16_t nbytes = (uint16_t)((strip_w + 1u) >> 1);
        memset(line_out, 0, nbytes);
        for (x = 0u; x < strip_w; x++) {
            uint32_t c  = ctx->raster_cover[x];
            uint8_t  v8 = (c >= max_cov) ? 255u : (uint8_t)((c * 255u + half_cov) >> cov_shift);
            uint32_t t;
            uint8_t  v4;
            if (use_gamma) v8 = s_cjk_small_gamma_lut[v8];
            /* Exact division by 255 for all t in [0..65534]: (t + 1 + (t >> 8)) >> 8 */
            t  = (uint32_t)v8 * 15u + 127u;
            v4 = (uint8_t)((t + 1u + (t >> 8)) >> 8);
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
                                const uint8_t *cached_outline,
                                uint16_t cached_outline_len,
                                int32_t *active_crossings,
                                const int32_t *yc_list,
                                uint16_t subrow_count,
                                int8_t step_shift,
                                uint16_t stride,
                                uint16_t *out_counts,
                                int *out_overflow)
{
    gt_outline_sink_t sink;
    uint16_t s;
    int rc;

    memset(&sink, 0, sizeof(sink));
    sink.mode              = GT_SINK_SCANLINE;
    sink.px_size           = slot->px_size;
    sink.units_per_em      = ctx->units_per_em;
    sink.origin_x64        = (int32_t)slot->bearing_x * 64;
    sink.origin_y_top64    = (int32_t)slot->bearing_y * 64;
    sink.subrow_count      = subrow_count;
    sink.subrow_step_shift = step_shift;
    sink.crossings_base    = active_crossings;
    sink.crossing_stride   = stride;
    sink.band_y_min        = yc_list[0];
    sink.band_y_max        = yc_list[0];

    for (s = 0u; s < subrow_count; s++) {
        sink.yc[s] = yc_list[s];
        if (yc_list[s] < sink.band_y_min) sink.band_y_min = yc_list[s];
        if (yc_list[s] > sink.band_y_max) sink.band_y_max = yc_list[s];
    }

    if (cached_outline && cached_outline_len > 0u) {
        replay_cached_outline_to_sink(ctx, cached_outline, cached_outline_len, &sink);
        rc = GT_FONT_OK;
    } else {
        rc = emit_glyph_outline(ctx, slot, &sink);
        if (rc != GT_FONT_OK) return rc;
    }

    *out_overflow = (int)sink.crossing_overflow;
    if (!sink.crossing_overflow) {
        for (s = 0u; s < subrow_count; s++) {
            sort_packed_crossings(active_crossings + (uint32_t)s * stride,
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
    const uint8_t      *cached_outline     = NULL;
    uint16_t            cached_outline_len = 0u;
    int32_t            *active_crossings;
    uint16_t            active_crossing_cap;
    uint16_t            sub_per_row;
    int8_t              step_shift;
    uint16_t            max_batch_rows;
    uint16_t            y;
    int                 use_gamma;
    int                 rc;

    if (!ctx || px_size == 0u || px_size > GT_NANO_MAX_PX_SIZE) {
        return GT_FONT_ERR_ARG;
    }
    if (fmt != GT_PIXEL_FMT_GRAY8 &&
        fmt != GT_PIXEL_FMT_GRAY4 &&
        fmt != GT_PIXEL_FMT_MONO1) {
        return GT_FONT_ERR_ARG;
    }
    if (gid >= ctx->num_glyphs) return GT_FONT_ERR_NOT_FOUND;

    rc = gt_nano_compute_gid_metrics_and_bbox(ctx, gid, px_size, &slot);
    if (rc != GT_FONT_OK) return rc;

    gt_nano_fill_slot_metrics(ctx, slot, out_metrics);
    if (slot->bbox_w == 0u || slot->bbox_h == 0u || !line_cb) {
        return GT_FONT_OK;
    }

    /* Reuse already-cached P3 outline if valid, otherwise run 1 cache pass now */
    if (ctx->cached_outline_gid != gid ||
        ctx->cached_outline_px != px_size ||
        ctx->cached_outline_len == 0u) {
        gt_outline_sink_t csink;
        rc = run_bbox_and_cache_pass(ctx, slot, &csink);
        if (rc != GT_FONT_OK) return rc;
    }

    active_crossings    = ctx->raster_crossings;
    active_crossing_cap = ctx->mem.raster_crossing_cap;

    if (ctx->cached_outline_gid == gid &&
        ctx->cached_outline_px == px_size &&
        ctx->cached_outline_len > 0u) {
        cached_outline     = ctx->p3_base;
        cached_outline_len = ctx->cached_outline_len;
        if ((uint32_t)cached_outline_len > ctx->mem.parse_subr_stack_bytes) {
            uint32_t spill_b = ((uint32_t)cached_outline_len -
                                ctx->mem.parse_subr_stack_bytes + 3u) & ~3u;
            uint16_t spill_n = (uint16_t)(spill_b >> 2);
            active_crossings    = ctx->raster_crossings + spill_n;
            active_crossing_cap = (uint16_t)(ctx->mem.raster_crossing_cap - spill_n);
        }
    }

    use_gamma = (ctx->small_cjk_gamma_enable != 0u) &&
                (px_size >= 12u && px_size <= 20u) &&
                (fmt != GT_PIXEL_FMT_MONO1);

    if (fmt == GT_PIXEL_FMT_MONO1) {
        sub_per_row    = 1u;
        step_shift     = 6; /* step = 64 */
        max_batch_rows = (active_crossing_cap >= 16u * 14u) ? 16u : 4u;
    } else if (px_size <= 32u) {
        /* 8x vertical oversampling at <=32px for ultra-sharp small CJK horizontal strokes */
        sub_per_row    = 8u;
        step_shift     = 3; /* step = 8 */
        max_batch_rows = (active_crossing_cap >= 16u * 14u) ? 2u : 1u;
    } else {
        /* 4x vertical oversampling at >32px (up to 4 rows = 16 subrows per pass) */
        sub_per_row    = GT_NANO_SUBROWS_GRAY;
        step_shift     = 4; /* step = 16 */
        max_batch_rows = (active_crossing_cap >= 16u * 16u) ? 4u
                       : ((active_crossing_cap >= 12u * 16u) ? 3u : 1u);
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
        stride     = (uint16_t)(active_crossing_cap / total_subs);

        {
            int32_t step = 1 << step_shift;
            int32_t half = step >> 1;
            for (r = 0u; r < batch_rows; r++) {
                for (s = 0u; s < sub_per_row; s++) {
                    uint16_t idx = (uint16_t)(r * sub_per_row + s);
                    yc_list[idx] = (int32_t)(y + r) * 64 + (int32_t)s * step + half;
                }
            }
        }

        /* Tier 1: Multi-row / full-row subrow batch */
        rc = collect_subrows_pass(ctx, slot, cached_outline, cached_outline_len,
                                  active_crossings, yc_list, total_subs,
                                  step_shift, stride, counts, &overflow);
        if (rc != GT_FONT_OK) return rc;

        /* Tier 2 fallback: Drop to 1 row if multi-row band overflowed */
        if (overflow && batch_rows > 1u) {
            batch_rows = 1u;
            total_subs = sub_per_row;
            stride     = (uint16_t)(active_crossing_cap / total_subs);
            rc = collect_subrows_pass(ctx, slot, cached_outline, cached_outline_len,
                                      active_crossings, yc_list, total_subs,
                                      step_shift, stride, counts, &overflow);
            if (rc != GT_FONT_OK) return rc;
        }

        for (r = 0u; r < (overflow ? 1u : batch_rows); r++) {
            uint16_t x0 = 0u;
            if (overflow) stride = active_crossing_cap;
            while (x0 < slot->bbox_w) {
                uint16_t strip_w = (uint16_t)(slot->bbox_w - x0);
                if (strip_w > ctx->mem.raster_cover_px_cap) {
                    strip_w = ctx->mem.raster_cover_px_cap;
                }
                memset(ctx->raster_cover, 0, (size_t)strip_w * sizeof(uint16_t));
                for (s = 0u; s < sub_per_row; s++) {
                    if (!overflow) {
                        uint16_t idx = (uint16_t)(r * sub_per_row + s);
                        accumulate_nonzero_winding_subrow(
                            active_crossings + (uint32_t)idx * stride,
                            counts[idx], x0, strip_w, ctx->raster_cover);
                    } else {
                        uint16_t cnt1 = 0u;
                        int      ov1  = 0;
                        rc = collect_subrows_pass(ctx, slot, cached_outline, cached_outline_len,
                                                  active_crossings, &yc_list[s], 1u,
                                                  0, stride, &cnt1, &ov1);
                        if (rc != GT_FONT_OK) return rc;
                        accumulate_nonzero_winding_subrow(
                            active_crossings, cnt1, x0, strip_w, ctx->raster_cover);
                    }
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
        y = (uint16_t)(y + (overflow ? 1u : batch_rows));
    }

    return GT_FONT_OK;
}
