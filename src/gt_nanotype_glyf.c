/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * gt_nanotype_glyf.c
 * TrueType `loca` + `glyf` Streaming Outline Parser (Simple + Nested Affine Composite)
 *
 * Key embedded innovations:
 * 1. Three concurrent lightweight stream cursors (`flag_pos`, `x_pos`, `y_pos`)
 *    over the I/O Page Cache -> 0 bytes of temporary vertex array in RAM!
 * 2. Preserves half-unit (16.16) implicit quadratic midpoints for low-UPM fonts
 *    such as `simhei.ttf` (UPM=256).
 * 3. Iterative fixed-depth composite transform stack inside `work_buf` (0 C recursion).
 * 4. Hardened for ARMv6-M Cortex-M0 alignment & 0 signed-left-shift UB (`gt_shl32`).
 */
#include "gt_nanotype_internal.h"

/* TrueType simple glyph point flags */
#define TTF_ON_CURVE_POINT   0x01u
#define TTF_X_SHORT_VECTOR   0x02u
#define TTF_Y_SHORT_VECTOR   0x04u
#define TTF_REPEAT_FLAG      0x08u
#define TTF_X_IS_SAME_OR_POS 0x10u
#define TTF_Y_IS_SAME_OR_POS 0x20u

/* TrueType composite glyph component flags */
#define TTF_COMP_ARGS_WORDS     0x0001u
#define TTF_COMP_ARGS_XY_VALUES 0x0002u
#define TTF_COMP_HAVE_SCALE     0x0008u
#define TTF_COMP_MORE           0x0020u
#define TTF_COMP_HAVE_XY_SCALE  0x0040u
#define TTF_COMP_HAVE_2X2       0x0080u

int gt_nano_glyf_get_span(gt_nano_ctx_t *ctx, uint32_t gid,
                          uint32_t *out_off, uint32_t *out_len)
{
    uint32_t off0, off1;
    int rc;

    if (gid >= ctx->num_glyphs) return GT_FONT_ERR_NOT_FOUND;

    if (ctx->loca_is_32) {
        if ((gid + 2u) * 4u > ctx->tbl_loca_len) return GT_FONT_ERR_FORMAT;
        rc = gt_nano_read_be32(ctx, ctx->tbl_loca_off + gid * 4u, &off0);
        if (rc != GT_FONT_OK) return rc;
        rc = gt_nano_read_be32(ctx, ctx->tbl_loca_off + (gid + 1u) * 4u, &off1);
        if (rc != GT_FONT_OK) return rc;
    } else {
        uint16_t s0, s1;
        if ((gid + 2u) * 2u > ctx->tbl_loca_len) return GT_FONT_ERR_FORMAT;
        rc = gt_nano_read_be16(ctx, ctx->tbl_loca_off + gid * 2u, &s0);
        if (rc != GT_FONT_OK) return rc;
        rc = gt_nano_read_be16(ctx, ctx->tbl_loca_off + (gid + 1u) * 2u, &s1);
        if (rc != GT_FONT_OK) return rc;
        off0 = (uint32_t)s0 * 2u;
        off1 = (uint32_t)s1 * 2u;
    }

    if (off1 < off0 || off1 > ctx->tbl_glyf_len) return GT_FONT_ERR_FORMAT;
    *out_off = (off1 > off0) ? (ctx->tbl_glyf_off + off0) : 0u;
    *out_len = off1 - off0;
    return GT_FONT_OK;
}

/* Pre-scan flags array once to locate exact start offsets of X and Y coordinate streams */
static int locate_xy_streams(gt_nano_ctx_t *ctx,
                             uint32_t flag_start,
                             uint32_t glyph_end,
                             uint16_t total_pts,
                             uint32_t *out_x_start,
                             uint32_t *out_y_start)
{
    uint32_t pos = flag_start;
    uint32_t x_bytes = 0u;
    uint16_t pt = 0u;

    while (pt < total_pts) {
        uint8_t  flg   = 0u;
        uint16_t rep   = 1u;
        uint32_t per_x = 0u;
        int rc;

        if (pos >= glyph_end) return GT_FONT_ERR_FORMAT;
        rc = gt_nano_read_u8(ctx, pos++, &flg);
        if (rc != GT_FONT_OK) return rc;

        if (flg & TTF_REPEAT_FLAG) {
            uint8_t rbyte = 0u;
            if (pos >= glyph_end) return GT_FONT_ERR_FORMAT;
            rc = gt_nano_read_u8(ctx, pos++, &rbyte);
            if (rc != GT_FONT_OK) return rc;
            rep = (uint16_t)rbyte + 1u;
        }
        if ((uint32_t)pt + rep > (uint32_t)total_pts) {
            return GT_FONT_ERR_FORMAT;
        }

        if (flg & TTF_X_SHORT_VECTOR) per_x = 1u;
        else if (!(flg & TTF_X_IS_SAME_OR_POS)) per_x = 2u;

        x_bytes += per_x * rep;
        pt = (uint16_t)(pt + rep);
    }

    if (pos + x_bytes > glyph_end) return GT_FONT_ERR_FORMAT;
    *out_x_start = pos;
    *out_y_start = pos + x_bytes;
    return GT_FONT_OK;
}

typedef struct {
    uint32_t flag_pos;
    uint32_t x_pos;
    uint32_t y_pos;
    uint32_t glyph_end;
    int32_t  cur_x;
    int32_t  cur_y;
    uint8_t  cur_flag;
    uint8_t  rep_rem;
} gt_glyf_pt_stream_t;

static int next_glyf_point(gt_nano_ctx_t *ctx,
                           gt_glyf_pt_stream_t *st,
                           int32_t *out_fx_fp16,
                           int32_t *out_fy_fp16,
                           int *out_on_curve)
{
    uint8_t flg;
    int rc;

    if (st->rep_rem > 0u) {
        st->rep_rem--;
        flg = st->cur_flag;
    } else {
        if (st->flag_pos >= st->glyph_end) return GT_FONT_ERR_FORMAT;
        rc = gt_nano_read_u8(ctx, st->flag_pos++, &flg);
        if (rc != GT_FONT_OK) return rc;
        st->cur_flag = flg;
        if (flg & TTF_REPEAT_FLAG) {
            uint8_t rb = 0u;
            if (st->flag_pos >= st->glyph_end) return GT_FONT_ERR_FORMAT;
            rc = gt_nano_read_u8(ctx, st->flag_pos++, &rb);
            if (rc != GT_FONT_OK) return rc;
            st->rep_rem = rb;
        }
    }

    /* Decode delta X */
    if (flg & TTF_X_SHORT_VECTOR) {
        uint8_t dx = 0u;
        if (st->x_pos >= st->glyph_end) return GT_FONT_ERR_FORMAT;
        rc = gt_nano_read_u8(ctx, st->x_pos++, &dx);
        if (rc != GT_FONT_OK) return rc;
        st->cur_x += (flg & TTF_X_IS_SAME_OR_POS) ? (int32_t)dx : -(int32_t)dx;
    } else if (!(flg & TTF_X_IS_SAME_OR_POS)) {
        uint16_t dx_u = 0u;
        if (st->x_pos + 2u > st->glyph_end) return GT_FONT_ERR_FORMAT;
        rc = gt_nano_read_be16(ctx, st->x_pos, &dx_u);
        if (rc != GT_FONT_OK) return rc;
        st->x_pos += 2u;
        st->cur_x += (int16_t)dx_u;
    }

    /* Decode delta Y */
    if (flg & TTF_Y_SHORT_VECTOR) {
        uint8_t dy = 0u;
        if (st->y_pos >= st->glyph_end) return GT_FONT_ERR_FORMAT;
        rc = gt_nano_read_u8(ctx, st->y_pos++, &dy);
        if (rc != GT_FONT_OK) return rc;
        st->cur_y += (flg & TTF_Y_IS_SAME_OR_POS) ? (int32_t)dy : -(int32_t)dy;
    } else if (!(flg & TTF_Y_IS_SAME_OR_POS)) {
        uint16_t dy_u = 0u;
        if (st->y_pos + 2u > st->glyph_end) return GT_FONT_ERR_FORMAT;
        rc = gt_nano_read_be16(ctx, st->y_pos, &dy_u);
        if (rc != GT_FONT_OK) return rc;
        st->y_pos += 2u;
        st->cur_y += (int16_t)dy_u;
    }

    *out_fx_fp16  = gt_shl32(st->cur_x, 16u);
    *out_fy_fp16  = gt_shl32(st->cur_y, 16u);
    *out_on_curve = (flg & TTF_ON_CURVE_POINT) != 0u;
    return GT_FONT_OK;
}

static int emit_simple_glyf(gt_nano_ctx_t *ctx,
                            uint32_t glyph_off,
                            uint32_t glyph_end,
                            uint16_t num_contours,
                            const gt_affine2d_t *xfm,
                            gt_outline_sink_t *sink)
{
    uint32_t end_pts_off = glyph_off + 10u;
    uint16_t last_end_pt = 0u;
    uint16_t total_pts;
    uint16_t insn_len = 0u;
    uint32_t flag_start;
    gt_glyf_pt_stream_t st;
    uint16_t c_idx;
    uint16_t pt_cursor = 0u;
    int rc;

    if (num_contours == 0u) return GT_FONT_OK;
    if (end_pts_off + (uint32_t)num_contours * 2u + 2u > glyph_end) {
        return GT_FONT_ERR_FORMAT;
    }

    rc = gt_nano_read_be16(ctx, end_pts_off + (uint32_t)(num_contours - 1u) * 2u, &last_end_pt);
    if (rc != GT_FONT_OK) return rc;
    if (last_end_pt == 0xFFFFu) return GT_FONT_ERR_FORMAT;
    total_pts = (uint16_t)(last_end_pt + 1u);

    rc = gt_nano_read_be16(ctx, end_pts_off + (uint32_t)num_contours * 2u, &insn_len);
    if (rc != GT_FONT_OK) return rc;

    flag_start = end_pts_off + (uint32_t)num_contours * 2u + 2u + (uint32_t)insn_len;
    if (flag_start > glyph_end) return GT_FONT_ERR_FORMAT;

    memset(&st, 0, sizeof(st));
    st.flag_pos  = flag_start;
    st.glyph_end = glyph_end;

    rc = locate_xy_streams(ctx, flag_start, glyph_end, total_pts, &st.x_pos, &st.y_pos);
    if (rc != GT_FONT_OK) return rc;

    for (c_idx = 0u; c_idx < num_contours; c_idx++) {
        uint16_t end_pt = 0u;
        uint16_t n_pts, i;
        int32_t  p0_x, p0_y;
        int      p0_on;

        int32_t  start_on_x, start_on_y;
        int32_t  cur_on_x, cur_on_y;
        int32_t  first_off_x = 0, first_off_y = 0;
        int32_t  pend_off_x  = 0, pend_off_y  = 0;
        int      first_was_off = 0;
        int      has_pend_off  = 0;

        rc = gt_nano_read_be16(ctx, end_pts_off + (uint32_t)c_idx * 2u, &end_pt);
        if (rc != GT_FONT_OK) return rc;
        if (end_pt < pt_cursor || end_pt >= total_pts) return GT_FONT_ERR_FORMAT;

        n_pts = (uint16_t)(end_pt - pt_cursor + 1u);
        pt_cursor = (uint16_t)(end_pt + 1u);

        /* Consume point 0 of this contour */
        rc = next_glyf_point(ctx, &st, &p0_x, &p0_y, &p0_on);
        if (rc != GT_FONT_OK) return rc;

        if (n_pts == 1u) {
            continue;
        }

        if (p0_on) {
            start_on_x = p0_x; start_on_y = p0_y;
            cur_on_x   = p0_x; cur_on_y   = p0_y;
            i = 1u;
        } else {
            int32_t p1_x, p1_y;
            int     p1_on;
            rc = next_glyf_point(ctx, &st, &p1_x, &p1_y, &p1_on);
            if (rc != GT_FONT_OK) return rc;
            first_was_off = 1;
            first_off_x   = p0_x;
            first_off_y   = p0_y;
            if (p1_on) {
                start_on_x = p1_x; start_on_y = p1_y;
                cur_on_x   = p1_x; cur_on_y   = p1_y;
            } else {
                start_on_x   = gt_sar_floor(p0_x + p1_x, 1u);
                start_on_y   = gt_sar_floor(p0_y + p1_y, 1u);
                cur_on_x     = start_on_x;
                cur_on_y     = start_on_y;
                has_pend_off = 1;
                pend_off_x   = p1_x;
                pend_off_y   = p1_y;
            }
            i = 2u;
        }

        for (; i < n_pts; i++) {
            int32_t px, py;
            int     p_on;
            rc = next_glyf_point(ctx, &st, &px, &py, &p_on);
            if (rc != GT_FONT_OK) return rc;

            if (p_on) {
                if (has_pend_off) {
                    rc = gt_nano_sink_quad(
                        ctx, sink,
                        gt_nano_transform_pt(sink, xfm, cur_on_x, cur_on_y),
                        gt_nano_transform_pt(sink, xfm, pend_off_x, pend_off_y),
                        gt_nano_transform_pt(sink, xfm, px, py));
                    if (rc != GT_FONT_OK) return rc;
                    has_pend_off = 0;
                } else {
                    rc = gt_nano_sink_line(
                        ctx, sink,
                        gt_nano_transform_pt(sink, xfm, cur_on_x, cur_on_y),
                        gt_nano_transform_pt(sink, xfm, px, py));
                    if (rc != GT_FONT_OK) return rc;
                }
                cur_on_x = px;
                cur_on_y = py;
            } else {
                if (has_pend_off) {
                    int32_t mid_x = gt_sar_floor(pend_off_x + px, 1u);
                    int32_t mid_y = gt_sar_floor(pend_off_y + py, 1u);
                    rc = gt_nano_sink_quad(
                        ctx, sink,
                        gt_nano_transform_pt(sink, xfm, cur_on_x, cur_on_y),
                        gt_nano_transform_pt(sink, xfm, pend_off_x, pend_off_y),
                        gt_nano_transform_pt(sink, xfm, mid_x, mid_y));
                    if (rc != GT_FONT_OK) return rc;
                    cur_on_x = mid_x;
                    cur_on_y = mid_y;
                }
                has_pend_off = 1;
                pend_off_x   = px;
                pend_off_y   = py;
            }
        }

        /* Close contour back to start_on */
        if (first_was_off) {
            if (has_pend_off) {
                int32_t mid_x = gt_sar_floor(pend_off_x + first_off_x, 1u);
                int32_t mid_y = gt_sar_floor(pend_off_y + first_off_y, 1u);
                rc = gt_nano_sink_quad(
                    ctx, sink,
                    gt_nano_transform_pt(sink, xfm, cur_on_x, cur_on_y),
                    gt_nano_transform_pt(sink, xfm, pend_off_x, pend_off_y),
                    gt_nano_transform_pt(sink, xfm, mid_x, mid_y));
                if (rc != GT_FONT_OK) return rc;
                cur_on_x = mid_x;
                cur_on_y = mid_y;
            }
            rc = gt_nano_sink_quad(
                ctx, sink,
                gt_nano_transform_pt(sink, xfm, cur_on_x, cur_on_y),
                gt_nano_transform_pt(sink, xfm, first_off_x, first_off_y),
                gt_nano_transform_pt(sink, xfm, start_on_x, start_on_y));
            if (rc != GT_FONT_OK) return rc;
        } else {
            if (has_pend_off) {
                rc = gt_nano_sink_quad(
                    ctx, sink,
                    gt_nano_transform_pt(sink, xfm, cur_on_x, cur_on_y),
                    gt_nano_transform_pt(sink, xfm, pend_off_x, pend_off_y),
                    gt_nano_transform_pt(sink, xfm, start_on_x, start_on_y));
                if (rc != GT_FONT_OK) return rc;
            } else if (cur_on_x != start_on_x || cur_on_y != start_on_y) {
                rc = gt_nano_sink_line(
                    ctx, sink,
                    gt_nano_transform_pt(sink, xfm, cur_on_x, cur_on_y),
                    gt_nano_transform_pt(sink, xfm, start_on_x, start_on_y));
                if (rc != GT_FONT_OK) return rc;
            }
        }
    }

    return GT_FONT_OK;
}

static int32_t mul_fp16(int32_t a, int32_t b)
{
    return gt_sar64_floor((int64_t)a * (int64_t)b + 0x8000LL, 16u);
}

static gt_affine2d_t compose_affine(const gt_affine2d_t *parent,
                                    const gt_affine2d_t *child)
{
    gt_affine2d_t out;
    out.m00 = mul_fp16(parent->m00, child->m00) + mul_fp16(parent->m01, child->m10);
    out.m01 = mul_fp16(parent->m00, child->m01) + mul_fp16(parent->m01, child->m11);
    out.m10 = mul_fp16(parent->m10, child->m00) + mul_fp16(parent->m11, child->m10);
    out.m11 = mul_fp16(parent->m10, child->m01) + mul_fp16(parent->m11, child->m11);
    out.dx  = mul_fp16(parent->m00, child->dx)  + mul_fp16(parent->m01, child->dy) + parent->dx;
    out.dy  = mul_fp16(parent->m10, child->dx)  + mul_fp16(parent->m11, child->dy) + parent->dy;
    return out;
}

int gt_nano_glyf_emit_glyph(gt_nano_ctx_t *ctx,
                            uint32_t gid,
                            uint32_t glyph_off,
                            uint32_t glyph_len,
                            int16_t root_lsb_funit,
                            gt_outline_sink_t *sink)
{
    gt_affine2d_t cur_xfm;
    uint32_t      cur_off = glyph_off;
    uint32_t      cur_len = glyph_len;
    uint16_t      sp      = 0u;
    int           rc;

    (void)gid;
    if (cur_len < 10u) return GT_FONT_OK;

    /* TrueType phantom-point origin rule when head.flags bit 1 (LSB at x=0) is unset */
    cur_xfm.m00 = 0x10000; cur_xfm.m01 = 0;
    cur_xfm.m10 = 0;       cur_xfm.m11 = 0x10000;
    cur_xfm.dx  = 0;       cur_xfm.dy  = 0;
    if (!ctx->lsb_at_x0) {
        uint16_t root_xmin_u = 0u;
        rc = gt_nano_read_be16(ctx, glyph_off + 2u, &root_xmin_u);
        if (rc != GT_FONT_OK) return rc;
        cur_xfm.dx = gt_shl32((int32_t)root_lsb_funit - (int32_t)(int16_t)root_xmin_u, 16u);
    }

    for (;;) {
        if (cur_len >= 10u) {
            uint16_t n_cont_u = 0u;
            int16_t  n_cont;
            rc = gt_nano_read_be16(ctx, cur_off, &n_cont_u);
            if (rc != GT_FONT_OK) return rc;
            n_cont = (int16_t)n_cont_u;

            if (n_cont >= 0) {
                rc = emit_simple_glyf(ctx, cur_off, cur_off + cur_len,
                                      (uint16_t)n_cont, &cur_xfm, sink);
                if (rc != GT_FONT_OK) return rc;
            } else {
                /* Push composite glyph iterator frame */
                if (sp >= ctx->mem.max_composite_depth) {
                    return GT_FONT_ERR_STACK_OVERFLOW;
                }
                ctx->comp_stack[sp].comp_cursor = cur_off + 10u;
                ctx->comp_stack[sp].comp_end    = cur_off + cur_len;
                ctx->comp_stack[sp].flags       = TTF_COMP_MORE;
                ctx->comp_stack[sp].parent_xfm  = cur_xfm;
                sp++;
                if (sp > ctx->peak_comp_depth) ctx->peak_comp_depth = sp;
            }
        }

        /* Advance next component from top of iterative composite stack */
        while (sp > 0u && !(ctx->comp_stack[sp - 1u].flags & TTF_COMP_MORE)) {
            sp--;
        }
        if (sp == 0u) break;

        {
            gt_ttf_comp_frame_t *top = &ctx->comp_stack[sp - 1u];
            uint32_t pos = top->comp_cursor;
            uint16_t cflags = 0u, child_gid = 0u;
            int32_t  arg1 = 0, arg2 = 0;
            gt_affine2d_t local_xfm;

            if (pos + 4u > top->comp_end) return GT_FONT_ERR_FORMAT;
            rc = gt_nano_read_be16(ctx, pos, &cflags);
            if (rc != GT_FONT_OK) return rc;
            rc = gt_nano_read_be16(ctx, pos + 2u, &child_gid);
            if (rc != GT_FONT_OK) return rc;
            pos += 4u;

            if (cflags & TTF_COMP_ARGS_WORDS) {
                uint16_t a1, a2;
                if (pos + 4u > top->comp_end) return GT_FONT_ERR_FORMAT;
                rc = gt_nano_read_be16(ctx, pos, &a1);
                if (rc != GT_FONT_OK) return rc;
                rc = gt_nano_read_be16(ctx, pos + 2u, &a2);
                if (rc != GT_FONT_OK) return rc;
                pos += 4u;
                arg1 = (cflags & TTF_COMP_ARGS_XY_VALUES) ? (int32_t)(int16_t)a1 : (int32_t)a1;
                arg2 = (cflags & TTF_COMP_ARGS_XY_VALUES) ? (int32_t)(int16_t)a2 : (int32_t)a2;
            } else {
                uint8_t a1, a2;
                if (pos + 2u > top->comp_end) return GT_FONT_ERR_FORMAT;
                rc = gt_nano_read_u8(ctx, pos, &a1);
                if (rc != GT_FONT_OK) return rc;
                rc = gt_nano_read_u8(ctx, pos + 1u, &a2);
                if (rc != GT_FONT_OK) return rc;
                pos += 2u;
                arg1 = (cflags & TTF_COMP_ARGS_XY_VALUES) ? (int32_t)(int8_t)a1 : (int32_t)a1;
                arg2 = (cflags & TTF_COMP_ARGS_XY_VALUES) ? (int32_t)(int8_t)a2 : (int32_t)a2;
            }

            local_xfm.m00 = 0x10000; local_xfm.m01 = 0;
            local_xfm.m10 = 0;       local_xfm.m11 = 0x10000;
            local_xfm.dx  = (cflags & TTF_COMP_ARGS_XY_VALUES) ? gt_shl32(arg1, 16u) : 0;
            local_xfm.dy  = (cflags & TTF_COMP_ARGS_XY_VALUES) ? gt_shl32(arg2, 16u) : 0;

            if (cflags & TTF_COMP_HAVE_SCALE) {
                uint16_t s = 0u;
                if (pos + 2u > top->comp_end) return GT_FONT_ERR_FORMAT;
                rc = gt_nano_read_be16(ctx, pos, &s);
                if (rc != GT_FONT_OK) return rc;
                pos += 2u;
                local_xfm.m00 = gt_shl32((int32_t)(int16_t)s, 2u); /* F2Dot14 -> 16.16 */
                local_xfm.m11 = local_xfm.m00;
            } else if (cflags & TTF_COMP_HAVE_XY_SCALE) {
                uint16_t sx = 0u, sy = 0u;
                if (pos + 4u > top->comp_end) return GT_FONT_ERR_FORMAT;
                rc = gt_nano_read_be16(ctx, pos, &sx);
                if (rc != GT_FONT_OK) return rc;
                rc = gt_nano_read_be16(ctx, pos + 2u, &sy);
                if (rc != GT_FONT_OK) return rc;
                pos += 4u;
                local_xfm.m00 = gt_shl32((int32_t)(int16_t)sx, 2u);
                local_xfm.m11 = gt_shl32((int32_t)(int16_t)sy, 2u);
            } else if (cflags & TTF_COMP_HAVE_2X2) {
                uint16_t m00 = 0u, m01 = 0u, m10 = 0u, m11 = 0u;
                if (pos + 8u > top->comp_end) return GT_FONT_ERR_FORMAT;
                rc = gt_nano_read_be16(ctx, pos, &m00);
                if (rc != GT_FONT_OK) return rc;
                rc = gt_nano_read_be16(ctx, pos + 2u, &m10);
                if (rc != GT_FONT_OK) return rc;
                rc = gt_nano_read_be16(ctx, pos + 4u, &m01);
                if (rc != GT_FONT_OK) return rc;
                rc = gt_nano_read_be16(ctx, pos + 6u, &m11);
                if (rc != GT_FONT_OK) return rc;
                pos += 8u;
                local_xfm.m00 = gt_shl32((int32_t)(int16_t)m00, 2u);
                local_xfm.m10 = gt_shl32((int32_t)(int16_t)m10, 2u);
                local_xfm.m01 = gt_shl32((int32_t)(int16_t)m01, 2u);
                local_xfm.m11 = gt_shl32((int32_t)(int16_t)m11, 2u);
            }

            top->comp_cursor = pos;
            top->flags       = cflags;

            cur_xfm = compose_affine(&top->parent_xfm, &local_xfm);
            rc = gt_nano_glyf_get_span(ctx, child_gid, &cur_off, &cur_len);
            if (rc != GT_FONT_OK) return rc;
        }
    }

    return GT_FONT_OK;
}
