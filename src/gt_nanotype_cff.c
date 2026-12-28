/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * gt_nanotype_cff.c
 * OpenType `CFF ` v1 (Type 2 CharStrings & CID-keyed CFF) Zero-Malloc Engine.
 *
 * Natively renders mega CJK OpenType fonts such as `SourceHanSansCN-Regular.otf`
 * and `SourceHanSerifCN-Regular.otf` (FDArray + FDSelect + GlobalSubrs + LocalSubrs)
 * directly over the SPI Flash Page Cache with:
 * - Intra-page direct slice bytecode fetch (eliminates per-byte cache lookups)
 * - Cached previous transformed 26.6 vertex (eliminates duplicate endpoint scaling)
 * - Zero 64-bit soft division (`0 __aeabi_ldivmod`)
 * - Zero-overhead stubs when `-DGT_NANO_DISABLE_CFF` is defined.
 */
#include "gt_nanotype_internal.h"

#if defined(GT_NANO_DISABLE_CFF)

int gt_nano_cff_init(gt_nano_ctx_t *ctx)
{
    (void)ctx;
    return GT_FONT_ERR_UNSUPPORTED;
}

int gt_nano_cff_get_charstring_span(gt_nano_ctx_t *ctx, uint32_t gid,
                                    uint32_t *out_off, uint32_t *out_len)
{
    (void)ctx;
    (void)gid;
    (void)out_off;
    (void)out_len;
    return GT_FONT_ERR_UNSUPPORTED;
}

int gt_nano_cff_emit_glyph(gt_nano_ctx_t *ctx,
                           uint32_t gid,
                           uint32_t cs_off,
                           uint32_t cs_len,
                           gt_outline_sink_t *sink)
{
    (void)ctx;
    (void)gid;
    (void)cs_off;
    (void)cs_len;
    (void)sink;
    return GT_FONT_ERR_UNSUPPORTED;
}

#else /* !GT_NANO_DISABLE_CFF */

static int16_t cff_calc_bias(uint32_t subr_count)
{
    if (subr_count < 1240u)  return 107;
    if (subr_count < 33900u) return 1131;
    return 32768;
}

static uint32_t decode_cff_off(const uint8_t *b, uint8_t off_size)
{
    switch (off_size) {
    case 1: return (uint32_t)b[0];
    case 2: return gt_be16(b);
    case 3: return gt_be24(b);
    case 4: return gt_be32(b);
    default: return 0u;
    }
}

static int parse_cff_index(gt_nano_ctx_t *ctx,
                           uint32_t index_pos,
                           uint32_t cff_end,
                           gt_cff_index_t *out_idx)
{
    uint16_t count = 0u;
    uint8_t  off_size = 0u;
    uint8_t  last_b[4];
    uint32_t off_arr_pos, data_base, last_off;
    int rc;

    memset(out_idx, 0, sizeof(*out_idx));
    if (index_pos + 2u > cff_end) return GT_FONT_ERR_FORMAT;

    rc = gt_nano_read_be16(ctx, index_pos, &count);
    if (rc != GT_FONT_OK) return rc;
    out_idx->count = count;

    if (count == 0u) {
        out_idx->next_pos = index_pos + 2u;
        return GT_FONT_OK;
    }

    if (index_pos + 3u > cff_end) return GT_FONT_ERR_FORMAT;
    rc = gt_nano_read_u8(ctx, index_pos + 2u, &off_size);
    if (rc != GT_FONT_OK) return rc;
    if (off_size < 1u || off_size > 4u) return GT_FONT_ERR_FORMAT;

    off_arr_pos = index_pos + 3u;
    if (off_arr_pos + ((uint32_t)count + 1u) * (uint32_t)off_size > cff_end) {
        return GT_FONT_ERR_FORMAT;
    }

    rc = gt_nano_read_bytes(ctx,
                            off_arr_pos + (uint32_t)count * (uint32_t)off_size,
                            last_b, off_size);
    if (rc != GT_FONT_OK) return rc;
    last_off = decode_cff_off(last_b, off_size);
    if (last_off < 1u) return GT_FONT_ERR_FORMAT;

    data_base = off_arr_pos + ((uint32_t)count + 1u) * (uint32_t)off_size - 1u;
    if (data_base + last_off > cff_end) return GT_FONT_ERR_FORMAT;

    out_idx->off_size      = off_size;
    out_idx->off_array_pos = off_arr_pos;
    out_idx->data_base_pos = data_base;
    out_idx->next_pos      = data_base + last_off;
    return GT_FONT_OK;
}

static int get_cff_index_item(gt_nano_ctx_t *ctx,
                              const gt_cff_index_t *idx,
                              uint32_t item_i,
                              uint32_t *out_off,
                              uint32_t *out_len)
{
    uint8_t  b[8];
    uint32_t o0, o1;
    int rc;

    if (item_i >= idx->count || idx->off_size < 1u || idx->off_size > 4u) {
        return GT_FONT_ERR_NOT_FOUND;
    }
    rc = gt_nano_read_bytes(ctx,
                            idx->off_array_pos + item_i * (uint32_t)idx->off_size,
                            b, (uint32_t)idx->off_size * 2u);
    if (rc != GT_FONT_OK) return rc;

    o0 = decode_cff_off(b, idx->off_size);
    o1 = decode_cff_off(b + idx->off_size, idx->off_size);
    if (o0 < 1u || o1 < o0) return GT_FONT_ERR_FORMAT;

    *out_off = idx->data_base_pos + o0;
    *out_len = o1 - o0;
    return GT_FONT_OK;
}

typedef struct {
    uint8_t  is_cid;
    int32_t  charstrings_rel;
    int32_t  fdarray_rel;
    int32_t  fdselect_rel;
    int32_t  priv_size;
    int32_t  priv_rel;
    int32_t  subrs_rel_priv;
    int32_t  default_width_x; /* 16.16 */
    int32_t  nominal_width_x; /* 16.16 */
} gt_cff_dict_info_t;

static int parse_cff_dict(gt_nano_ctx_t *ctx,
                          uint32_t dict_off,
                          uint32_t dict_len,
                          gt_cff_dict_info_t *info)
{
    uint32_t pos = dict_off;
    uint32_t end = dict_off + dict_len;
    int32_t  args[16];
    uint8_t  argc = 0u;
    int      rc;

    memset(info, 0, sizeof(*info));
    info->charstrings_rel = -1;
    info->fdarray_rel     = -1;
    info->fdselect_rel    = -1;
    info->priv_rel        = -1;
    info->subrs_rel_priv  = -1;

    while (pos < end) {
        uint8_t b0 = 0u;
        rc = gt_nano_fast_u8(ctx, pos++, &b0);
        if (rc != GT_FONT_OK) return rc;

        if (b0 <= 21u) {
            uint16_t op = b0;
            if (b0 == 12u) {
                uint8_t b1 = 0u;
                if (pos >= end) return GT_FONT_ERR_FORMAT;
                rc = gt_nano_fast_u8(ctx, pos++, &b1);
                if (rc != GT_FONT_OK) return rc;
                op = (uint16_t)(1200u + b1);
            }

            switch (op) {
            case 17u: /* CharStrings */
                if (argc >= 1u) info->charstrings_rel = args[0];
                break;
            case 18u: /* Private (size, offset) */
                if (argc >= 2u) {
                    info->priv_size = args[0];
                    info->priv_rel  = args[1];
                }
                break;
            case 19u: /* Subrs (relative to Private DICT start) */
                if (argc >= 1u) info->subrs_rel_priv = args[0];
                break;
            case 20u: /* defaultWidthX */
                if (argc >= 1u) info->default_width_x = gt_shl32(args[0], 16u);
                break;
            case 21u: /* nominalWidthX */
                if (argc >= 1u) info->nominal_width_x = gt_shl32(args[0], 16u);
                break;
            case 1230u: /* ROS -> CIDFont */
                info->is_cid = 1u;
                break;
            case 1236u: /* FDArray */
                if (argc >= 1u) info->fdarray_rel = args[0];
                break;
            case 1237u: /* FDSelect */
                if (argc >= 1u) info->fdselect_rel = args[0];
                break;
            default:
                break;
            }
            argc = 0u;
        } else if (b0 == 28u) {
            uint8_t b[2];
            if (pos + 2u > end) return GT_FONT_ERR_FORMAT;
            rc = gt_nano_read_bytes(ctx, pos, b, 2u);
            if (rc != GT_FONT_OK) return rc;
            pos += 2u;
            if (argc < 16u) args[argc++] = (int32_t)gt_bes16(b);
        } else if (b0 == 29u) {
            uint8_t b[4];
            if (pos + 4u > end) return GT_FONT_ERR_FORMAT;
            rc = gt_nano_read_bytes(ctx, pos, b, 4u);
            if (rc != GT_FONT_OK) return rc;
            pos += 4u;
            if (argc < 16u) args[argc++] = gt_bes32(b);
        } else if (b0 == 30u) {
            /* BCD float operand: skip nibbles until 0xF terminator */
            for (;;) {
                uint8_t nb = 0u;
                if (pos >= end) return GT_FONT_ERR_FORMAT;
                rc = gt_nano_fast_u8(ctx, pos++, &nb);
                if (rc != GT_FONT_OK) return rc;
                if ((nb & 0xF0u) == 0xF0u || (nb & 0x0Fu) == 0x0Fu) break;
            }
            if (argc < 16u) args[argc++] = 0;
        } else if (b0 >= 32u && b0 <= 246u) {
            if (argc < 16u) args[argc++] = (int32_t)b0 - 139;
        } else if (b0 >= 247u && b0 <= 250u) {
            uint8_t b1 = 0u;
            if (pos >= end) return GT_FONT_ERR_FORMAT;
            rc = gt_nano_fast_u8(ctx, pos++, &b1);
            if (rc != GT_FONT_OK) return rc;
            if (argc < 16u) args[argc++] = ((int32_t)b0 - 247) * 256 + (int32_t)b1 + 108;
        } else if (b0 >= 251u && b0 <= 254u) {
            uint8_t b1 = 0u;
            if (pos >= end) return GT_FONT_ERR_FORMAT;
            rc = gt_nano_fast_u8(ctx, pos++, &b1);
            if (rc != GT_FONT_OK) return rc;
            if (argc < 16u) args[argc++] = -((int32_t)b0 - 251) * 256 - (int32_t)b1 - 108;
        }
    }

    return GT_FONT_OK;
}

static int populate_fd_entry(gt_nano_ctx_t *ctx,
                             int32_t priv_rel,
                             int32_t priv_size,
                             uint8_t fd_index,
                             gt_cff_fd_cache_t *out_fd)
{
    uint32_t cff_end = ctx->tbl_cff_off + ctx->tbl_cff_len;
    gt_cff_dict_info_t pinfo;
    int rc;

    memset(out_fd, 0, sizeof(*out_fd));
    out_fd->fd_index = fd_index;

    if (priv_rel <= 0 || priv_size <= 0) {
        return GT_FONT_OK;
    }
    if ((uint32_t)priv_rel + (uint32_t)priv_size > ctx->tbl_cff_len) {
        return GT_FONT_ERR_FORMAT;
    }

    rc = parse_cff_dict(ctx, ctx->tbl_cff_off + (uint32_t)priv_rel,
                        (uint32_t)priv_size, &pinfo);
    if (rc != GT_FONT_OK) return rc;

    out_fd->default_width_x = pinfo.default_width_x;
    out_fd->nominal_width_x = pinfo.nominal_width_x;

    if (pinfo.subrs_rel_priv > 0) {
        uint32_t lsubr_pos = ctx->tbl_cff_off + (uint32_t)priv_rel +
                             (uint32_t)pinfo.subrs_rel_priv;
        gt_cff_index_t lidx;
        rc = parse_cff_index(ctx, lsubr_pos, cff_end, &lidx);
        if (rc != GT_FONT_OK) return rc;
        out_fd->lsubr_count    = (uint16_t)lidx.count;
        out_fd->lsubr_off_size = lidx.off_size;
        out_fd->lsubr_off_base = lidx.off_array_pos;
        out_fd->lsubr_data_off = lidx.data_base_pos;
        out_fd->lsubr_bias     = cff_calc_bias(lidx.count);
    }
    return GT_FONT_OK;
}

int gt_nano_cff_init(gt_nano_ctx_t *ctx)
{
    uint8_t  hdr[4];
    uint32_t cff_base = ctx->tbl_cff_off;
    uint32_t cff_end  = cff_base + ctx->tbl_cff_len;
    gt_cff_index_t name_idx, top_idx, str_idx;
    uint32_t top_dict_off = 0u, top_dict_len = 0u;
    gt_cff_dict_info_t top_info;
    int rc;

    if (ctx->tbl_cff_len < 16u) return GT_FONT_ERR_FORMAT;
    rc = gt_nano_read_bytes(ctx, cff_base, hdr, 4u);
    if (rc != GT_FONT_OK) return rc;

    /* CFF v1 major == 1 */
    if (hdr[0] != 1u || hdr[2] < 4u) return GT_FONT_ERR_UNSUPPORTED;

    /* 1. Name INDEX */
    rc = parse_cff_index(ctx, cff_base + hdr[2], cff_end, &name_idx);
    if (rc != GT_FONT_OK) return rc;

    /* 2. Top DICT INDEX */
    rc = parse_cff_index(ctx, name_idx.next_pos, cff_end, &top_idx);
    if (rc != GT_FONT_OK || top_idx.count == 0u) return GT_FONT_ERR_FORMAT;

    /* 3. String INDEX */
    rc = parse_cff_index(ctx, top_idx.next_pos, cff_end, &str_idx);
    if (rc != GT_FONT_OK) return rc;

    /* 4. Global Subrs INDEX */
    rc = parse_cff_index(ctx, str_idx.next_pos, cff_end, &ctx->cff_gsubrs);
    if (rc != GT_FONT_OK) return rc;
    ctx->cff_gsubr_bias = cff_calc_bias(ctx->cff_gsubrs.count);

    /* 5. Parse Top DICT[0] */
    rc = get_cff_index_item(ctx, &top_idx, 0u, &top_dict_off, &top_dict_len);
    if (rc != GT_FONT_OK) return rc;

    rc = parse_cff_dict(ctx, top_dict_off, top_dict_len, &top_info);
    if (rc != GT_FONT_OK) return rc;
    if (top_info.charstrings_rel <= 0 ||
        (uint32_t)top_info.charstrings_rel >= ctx->tbl_cff_len) {
        return GT_FONT_ERR_FORMAT;
    }

    /* 6. CharStrings INDEX */
    rc = parse_cff_index(ctx, cff_base + (uint32_t)top_info.charstrings_rel,
                         cff_end, &ctx->cff_charstrings);
    if (rc != GT_FONT_OK) return rc;

    ctx->is_cid_cff = top_info.is_cid;
    if (top_info.is_cid) {
        if (top_info.fdarray_rel <= 0 || top_info.fdselect_rel <= 0 ||
            (uint32_t)top_info.fdarray_rel >= ctx->tbl_cff_len ||
            (uint32_t)top_info.fdselect_rel >= ctx->tbl_cff_len) {
            return GT_FONT_ERR_FORMAT;
        }
        rc = parse_cff_index(ctx, cff_base + (uint32_t)top_info.fdarray_rel,
                             cff_end, &ctx->cff_fdarray);
        if (rc != GT_FONT_OK || ctx->cff_fdarray.count == 0u) {
            return GT_FONT_ERR_FORMAT;
        }
        ctx->cff_fdselect_off = cff_base + (uint32_t)top_info.fdselect_rel;
    } else {
        rc = populate_fd_entry(ctx, top_info.priv_rel, top_info.priv_size,
                               0u, &ctx->cff_noncid_fd);
        if (rc != GT_FONT_OK) return rc;
    }

    return GT_FONT_OK;
}

int gt_nano_cff_get_charstring_span(gt_nano_ctx_t *ctx, uint32_t gid,
                                    uint32_t *out_off, uint32_t *out_len)
{
    return get_cff_index_item(ctx, &ctx->cff_charstrings, gid, out_off, out_len);
}

static int lookup_cid_fd_index(gt_nano_ctx_t *ctx, uint32_t gid, uint8_t *out_fd)
{
    uint8_t fmt = 0xFFu;
    int rc = gt_nano_fast_u8(ctx, ctx->cff_fdselect_off, &fmt);
    if (rc != GT_FONT_OK) return rc;

    if (fmt == 0u) {
        return gt_nano_fast_u8(ctx, ctx->cff_fdselect_off + 1u + gid, out_fd);
    } else if (fmt == 3u) {
        uint16_t n_ranges = 0u;
        uint32_t base = ctx->cff_fdselect_off + 3u;
        uint32_t lo = 0u, hi;

        rc = gt_nano_fast_be16(ctx, ctx->cff_fdselect_off + 1u, &n_ranges);
        if (rc != GT_FONT_OK || n_ranges == 0u) return GT_FONT_ERR_FORMAT;
        hi = (uint32_t)n_ranges - 1u;

        while (lo < hi) {
            uint32_t mid = (lo + hi + 1u) >> 1;
            uint16_t first_gid = 0u;
            rc = gt_nano_fast_be16(ctx, base + mid * 3u, &first_gid);
            if (rc != GT_FONT_OK) return rc;
            if ((uint32_t)first_gid <= gid) lo = mid;
            else hi = mid - 1u;
        }
        return gt_nano_fast_u8(ctx, base + lo * 3u + 2u, out_fd);
    } else if (fmt == 4u) {
        uint32_t n_ranges = 0u;
        uint32_t base = ctx->cff_fdselect_off + 5u;
        uint32_t lo = 0u, hi;
        uint16_t fd16 = 0u;

        rc = gt_nano_read_be32(ctx, ctx->cff_fdselect_off + 1u, &n_ranges);
        if (rc != GT_FONT_OK || n_ranges == 0u) return GT_FONT_ERR_FORMAT;
        hi = n_ranges - 1u;

        while (lo < hi) {
            uint32_t mid = (lo + hi + 1u) >> 1;
            uint32_t first_gid = 0u;
            rc = gt_nano_read_be32(ctx, base + mid * 6u, &first_gid);
            if (rc != GT_FONT_OK) return rc;
            if (first_gid <= gid) lo = mid;
            else hi = mid - 1u;
        }
        rc = gt_nano_fast_be16(ctx, base + lo * 6u + 4u, &fd16);
        if (rc != GT_FONT_OK) return rc;
        *out_fd = (uint8_t)fd16;
        return GT_FONT_OK;
    }

    return GT_FONT_ERR_UNSUPPORTED;
}

static int resolve_glyph_fd(gt_nano_ctx_t *ctx, uint32_t gid,
                            const gt_cff_fd_cache_t **out_fd)
{
    uint8_t  fd_idx = 0u;
    uint16_t i, victim = 0u;
    uint32_t min_tick = 0xFFFFFFFFu;
    uint32_t fd_dict_off = 0u, fd_dict_len = 0u;
    gt_cff_dict_info_t fd_info;
    int rc;

    if (!ctx->is_cid_cff) {
        *out_fd = &ctx->cff_noncid_fd;
        return GT_FONT_OK;
    }
    if (!ctx->cff_fd_lru || ctx->mem.cff_fd_lru_count == 0u) {
        return GT_FONT_ERR_UNSUPPORTED;
    }

    rc = lookup_cid_fd_index(ctx, gid, &fd_idx);
    if (rc != GT_FONT_OK) return rc;
    if (fd_idx >= ctx->cff_fdarray.count) return GT_FONT_ERR_FORMAT;

    for (i = 0u; i < ctx->mem.cff_fd_lru_count; i++) {
        if (ctx->cff_fd_lru[i].fd_index == fd_idx) {
            ctx->cff_fd_lru[i].lru_tick = ++ctx->lru_clock;
            *out_fd = &ctx->cff_fd_lru[i];
            return GT_FONT_OK;
        }
        if (ctx->cff_fd_lru[i].fd_index == 0xFFu) {
            victim   = i;
            min_tick = 0u;
        } else if (min_tick != 0u && ctx->cff_fd_lru[i].lru_tick < min_tick) {
            min_tick = ctx->cff_fd_lru[i].lru_tick;
            victim   = i;
        }
    }

    rc = get_cff_index_item(ctx, &ctx->cff_fdarray, fd_idx, &fd_dict_off, &fd_dict_len);
    if (rc != GT_FONT_OK) return rc;

    rc = parse_cff_dict(ctx, fd_dict_off, fd_dict_len, &fd_info);
    if (rc != GT_FONT_OK) return rc;

    rc = populate_fd_entry(ctx, fd_info.priv_rel, fd_info.priv_size,
                           fd_idx, &ctx->cff_fd_lru[victim]);
    if (rc != GT_FONT_OK) return rc;

    ctx->cff_fd_lru[victim].lru_tick = ++ctx->lru_clock;
    *out_fd = &ctx->cff_fd_lru[victim];
    return GT_FONT_OK;
}

static int get_local_subr_span(gt_nano_ctx_t *ctx,
                               const gt_cff_fd_cache_t *fd,
                               int32_t biased_idx,
                               uint32_t *out_off,
                               uint32_t *out_len)
{
    int32_t real_idx = biased_idx + (int32_t)fd->lsubr_bias;
    gt_cff_index_t tmp_idx;

    if (real_idx < 0 || (uint32_t)real_idx >= fd->lsubr_count ||
        fd->lsubr_off_size == 0u) {
        return GT_FONT_ERR_FORMAT;
    }
    tmp_idx.count         = fd->lsubr_count;
    tmp_idx.off_size      = fd->lsubr_off_size;
    tmp_idx.off_array_pos = fd->lsubr_off_base;
    tmp_idx.data_base_pos = fd->lsubr_data_off;
    tmp_idx.next_pos      = 0u;
    return get_cff_index_item(ctx, &tmp_idx, (uint32_t)real_idx, out_off, out_len);
}

/* --------- Type 2 CharString Virtual Machine Helpers --------- */
static void vm_drop_bottom_arg(gt_cff_vm_t *vm)
{
    if (vm->op_count > 0u) {
        uint16_t i;
        for (i = 1u; i < vm->op_count; i++) {
            vm->op_stack[i - 1u] = vm->op_stack[i];
        }
        vm->op_count--;
    }
}

static int vm_close_subpath(gt_nano_ctx_t *ctx,
                            gt_cff_vm_t *vm,
                            gt_outline_sink_t *sink)
{
    int rc = GT_FONT_OK;
    if (vm->path_open) {
        if (vm->cur_x_fp16 != vm->first_x_fp16 ||
            vm->cur_y_fp16 != vm->first_y_fp16) {
            rc = gt_nano_sink_line(ctx, sink, vm->cur_pt, vm->first_pt);
        }
        vm->path_open = 0u;
    }
    return rc;
}

static int vm_line_to_rel(gt_nano_ctx_t *ctx,
                          gt_cff_vm_t *vm,
                          gt_outline_sink_t *sink,
                          int32_t dx_fp16,
                          int32_t dy_fp16)
{
    int32_t     nx      = vm->cur_x_fp16 + dx_fp16;
    int32_t     ny      = vm->cur_y_fp16 + dy_fp16;
    gt_pt26_6_t next_pt = gt_nano_transform_pt_identity(sink, nx, ny);
    int         rc      = gt_nano_sink_line(ctx, sink, vm->cur_pt, next_pt);
    vm->cur_x_fp16 = nx;
    vm->cur_y_fp16 = ny;
    vm->cur_pt     = next_pt;
    return rc;
}

static int vm_cubic_to_rel(gt_nano_ctx_t *ctx,
                           gt_cff_vm_t *vm,
                           gt_outline_sink_t *sink,
                           int32_t dx1, int32_t dy1,
                           int32_t dx2, int32_t dy2,
                           int32_t dx3, int32_t dy3)
{
    int32_t     x1 = vm->cur_x_fp16 + dx1;
    int32_t     y1 = vm->cur_y_fp16 + dy1;
    int32_t     x2 = x1 + dx2;
    int32_t     y2 = y1 + dy2;
    int32_t     x3 = x2 + dx3;
    int32_t     y3 = y2 + dy3;
    gt_pt26_6_t p1 = gt_nano_transform_pt_identity(sink, x1, y1);
    gt_pt26_6_t p2 = gt_nano_transform_pt_identity(sink, x2, y2);
    gt_pt26_6_t p3 = gt_nano_transform_pt_identity(sink, x3, y3);
    int         rc = gt_nano_sink_cubic(ctx, sink, vm->cur_pt, p1, p2, p3);
    vm->cur_x_fp16 = x3;
    vm->cur_y_fp16 = y3;
    vm->cur_pt     = p3;
    return rc;
}

static int32_t cff_div_fp16(int32_t num_fp16, int32_t den_fp16)
{
    uint32_t u_den;
    uint64_t u_num;
    uint64_t q;
    int      neg;

    if (den_fp16 == 0) return 0;
    neg   = ((num_fp16 ^ den_fp16) < 0);
    u_num = (num_fp16 < 0) ? ((uint64_t)(-(int64_t)num_fp16) << 16)
                           : ((uint64_t)num_fp16 << 16);
    u_den = (den_fp16 < 0) ? (uint32_t)(-(int64_t)den_fp16)
                           : (uint32_t)den_fp16;
    q = gt_u64_div_u32(u_num, u_den);
    return neg ? -(int32_t)q : (int32_t)q;
}

/* Fetch 1 byte from active intra-page CharString slice or refresh slice */
#define CFF_FETCH_U8(dst_u8)                                                    \
    do {                                                                        \
        if (pc >= cs_win_end) {                                                 \
            uint32_t _av = 0u;                                                  \
            cs_ptr = gt_nano_peek_page(ctx, pc, &_av, NULL);                    \
            if (!cs_ptr || _av == 0u) return GT_FONT_ERR_IO;                    \
            cs_win_end = pc + _av;                                              \
            if (cs_win_end > pc_end) cs_win_end = pc_end;                       \
        }                                                                       \
        (dst_u8) = *cs_ptr++;                                                   \
        pc++;                                                                   \
    } while (0)

int gt_nano_cff_emit_glyph(gt_nano_ctx_t *ctx,
                           uint32_t gid,
                           uint32_t cs_off,
                           uint32_t cs_len,
                           gt_outline_sink_t *sink)
{
    const gt_cff_fd_cache_t *fd = NULL;
    gt_cff_vm_t   *vm = ctx->cff_vm;
    const uint8_t *cs_ptr     = NULL;
    uint32_t       cs_win_end = 0u;
    uint32_t       pc, pc_end;
    int            rc;

    if (cs_len == 0u) return GT_FONT_OK;
    if (!vm) return GT_FONT_ERR_UNSUPPORTED;

    rc = resolve_glyph_fd(ctx, gid, &fd);
    if (rc != GT_FONT_OK) return rc;

    vm->op_count     = 0u;
    vm->call_depth   = 0u;
    vm->stem_count   = 0u;
    vm->width_parsed = 0u;
    vm->path_open    = 0u;
    vm->cur_x_fp16   = 0;
    vm->cur_y_fp16   = 0;
    vm->first_x_fp16 = 0;
    vm->first_y_fp16 = 0;
    vm->cur_pt       = gt_nano_transform_pt_identity(sink, 0, 0);
    vm->first_pt     = vm->cur_pt;

    pc     = cs_off;
    pc_end = cs_off + cs_len;

    for (;;) {
        uint8_t b0 = 0u;

        while (pc >= pc_end) {
            if (vm->call_depth == 0u) {
                return vm_close_subpath(ctx, vm, sink);
            }
            vm->call_depth--;
            pc         = vm->call_stack[vm->call_depth].cur_off;
            pc_end     = vm->call_stack[vm->call_depth].end_off;
            cs_win_end = 0u;
        }

        CFF_FETCH_U8(b0);

        /* --- Number Operands (pushed as 16.16 fixed-point) --- */
        if (b0 >= 32u && b0 <= 246u) {
            if (vm->op_count >= GT_NANO_CFF_MAX_OPS) return GT_FONT_ERR_FORMAT;
            vm->op_stack[vm->op_count++] = gt_shl32((int32_t)b0 - 139, 16u);
            continue;
        }
        if (b0 >= 247u && b0 <= 250u) {
            uint8_t b1 = 0u;
            if (pc >= pc_end || vm->op_count >= GT_NANO_CFF_MAX_OPS) {
                return GT_FONT_ERR_FORMAT;
            }
            CFF_FETCH_U8(b1);
            vm->op_stack[vm->op_count++] = gt_shl32(((int32_t)b0 - 247) * 256 + (int32_t)b1 + 108, 16u);
            continue;
        }
        if (b0 >= 251u && b0 <= 254u) {
            uint8_t b1 = 0u;
            if (pc >= pc_end || vm->op_count >= GT_NANO_CFF_MAX_OPS) {
                return GT_FONT_ERR_FORMAT;
            }
            CFF_FETCH_U8(b1);
            vm->op_stack[vm->op_count++] = gt_shl32(-((int32_t)b0 - 251) * 256 - (int32_t)b1 - 108, 16u);
            continue;
        }
        if (b0 == 28u) {
            if (pc + 2u > pc_end || vm->op_count >= GT_NANO_CFF_MAX_OPS) {
                return GT_FONT_ERR_FORMAT;
            }
            if (pc + 2u <= cs_win_end) {
                vm->op_stack[vm->op_count++] = gt_shl32((int32_t)gt_bes16(cs_ptr), 16u);
                cs_ptr += 2;
                pc     += 2u;
            } else {
                uint8_t b[2];
                rc = gt_nano_read_bytes(ctx, pc, b, 2u);
                if (rc != GT_FONT_OK) return rc;
                pc += 2u;
                cs_win_end = 0u;
                vm->op_stack[vm->op_count++] = gt_shl32((int32_t)gt_bes16(b), 16u);
            }
            continue;
        }
        if (b0 == 255u) {
            if (pc + 4u > pc_end || vm->op_count >= GT_NANO_CFF_MAX_OPS) {
                return GT_FONT_ERR_FORMAT;
            }
            if (pc + 4u <= cs_win_end) {
                vm->op_stack[vm->op_count++] = gt_bes32(cs_ptr);
                cs_ptr += 4;
                pc     += 4u;
            } else {
                uint8_t b[4];
                rc = gt_nano_read_bytes(ctx, pc, b, 4u);
                if (rc != GT_FONT_OK) return rc;
                pc += 4u;
                cs_win_end = 0u;
                vm->op_stack[vm->op_count++] = gt_bes32(b);
            }
            continue;
        }

        /* --- Type 2 Operators --- */
        switch (b0) {
        case 1u:  /* hstem */
        case 3u:  /* vstem */
        case 18u: /* hstemhm */
        case 23u: /* vstemhm */
            if (!vm->width_parsed) {
                if (vm->op_count & 1u) vm_drop_bottom_arg(vm);
                vm->width_parsed = 1u;
            }
            vm->stem_count = (uint16_t)(vm->stem_count + (vm->op_count >> 1));
            vm->op_count = 0u;
            break;

        case 19u: /* hintmask */
        case 20u: /* cntrmask */
            if (!vm->width_parsed) {
                if (vm->op_count & 1u) vm_drop_bottom_arg(vm);
                vm->width_parsed = 1u;
            }
            if (vm->op_count > 0u) {
                vm->stem_count = (uint16_t)(vm->stem_count + (vm->op_count >> 1));
                vm->op_count = 0u;
            }
            /* Skip `(stem_count + 7) >> 3` mask bytes */
            {
                uint32_t mask_bytes = ((uint32_t)vm->stem_count + 7u) >> 3;
                if (pc + mask_bytes > pc_end) return GT_FONT_ERR_FORMAT;
                if (pc + mask_bytes <= cs_win_end) {
                    cs_ptr += mask_bytes;
                    pc     += mask_bytes;
                } else {
                    pc += mask_bytes;
                    cs_win_end = 0u;
                }
            }
            break;

        case 21u: /* rmoveto */
            if (!vm->width_parsed) {
                if (vm->op_count > 2u) vm_drop_bottom_arg(vm);
                vm->width_parsed = 1u;
            }
            if (vm->op_count < 2u) return GT_FONT_ERR_FORMAT;
            rc = vm_close_subpath(ctx, vm, sink);
            if (rc != GT_FONT_OK) return rc;
            vm->cur_x_fp16  += vm->op_stack[0];
            vm->cur_y_fp16  += vm->op_stack[1];
            vm->first_x_fp16 = vm->cur_x_fp16;
            vm->first_y_fp16 = vm->cur_y_fp16;
            vm->cur_pt       = gt_nano_transform_pt_identity(sink, vm->cur_x_fp16, vm->cur_y_fp16);
            vm->first_pt     = vm->cur_pt;
            vm->path_open    = 1u;
            vm->op_count     = 0u;
            break;

        case 22u: /* hmoveto */
            if (!vm->width_parsed) {
                if (vm->op_count > 1u) vm_drop_bottom_arg(vm);
                vm->width_parsed = 1u;
            }
            if (vm->op_count < 1u) return GT_FONT_ERR_FORMAT;
            rc = vm_close_subpath(ctx, vm, sink);
            if (rc != GT_FONT_OK) return rc;
            vm->cur_x_fp16  += vm->op_stack[0];
            vm->first_x_fp16 = vm->cur_x_fp16;
            vm->first_y_fp16 = vm->cur_y_fp16;
            vm->cur_pt       = gt_nano_transform_pt_identity(sink, vm->cur_x_fp16, vm->cur_y_fp16);
            vm->first_pt     = vm->cur_pt;
            vm->path_open    = 1u;
            vm->op_count     = 0u;
            break;

        case 4u: /* vmoveto */
            if (!vm->width_parsed) {
                if (vm->op_count > 1u) vm_drop_bottom_arg(vm);
                vm->width_parsed = 1u;
            }
            if (vm->op_count < 1u) return GT_FONT_ERR_FORMAT;
            rc = vm_close_subpath(ctx, vm, sink);
            if (rc != GT_FONT_OK) return rc;
            vm->cur_y_fp16  += vm->op_stack[0];
            vm->first_x_fp16 = vm->cur_x_fp16;
            vm->first_y_fp16 = vm->cur_y_fp16;
            vm->cur_pt       = gt_nano_transform_pt_identity(sink, vm->cur_x_fp16, vm->cur_y_fp16);
            vm->first_pt     = vm->cur_pt;
            vm->path_open    = 1u;
            vm->op_count     = 0u;
            break;

        case 5u: /* rlineto */
            {
                uint16_t i;
                for (i = 0u; i + 1u < vm->op_count; i = (uint16_t)(i + 2u)) {
                    rc = vm_line_to_rel(ctx, vm, sink,
                                        vm->op_stack[i], vm->op_stack[i + 1u]);
                    if (rc != GT_FONT_OK) return rc;
                }
                vm->op_count = 0u;
            }
            break;

        case 6u: /* hlineto */
        case 7u: /* vlineto */
            {
                uint16_t i;
                int horiz = (b0 == 6u);
                for (i = 0u; i < vm->op_count; i++) {
                    rc = vm_line_to_rel(ctx, vm, sink,
                                        horiz ? vm->op_stack[i] : 0,
                                        horiz ? 0 : vm->op_stack[i]);
                    if (rc != GT_FONT_OK) return rc;
                    horiz = !horiz;
                }
                vm->op_count = 0u;
            }
            break;

        case 8u: /* rrcurveto */
            {
                uint16_t i;
                for (i = 0u; i + 5u < vm->op_count; i = (uint16_t)(i + 6u)) {
                    rc = vm_cubic_to_rel(ctx, vm, sink,
                                         vm->op_stack[i],      vm->op_stack[i + 1u],
                                         vm->op_stack[i + 2u], vm->op_stack[i + 3u],
                                         vm->op_stack[i + 4u], vm->op_stack[i + 5u]);
                    if (rc != GT_FONT_OK) return rc;
                }
                vm->op_count = 0u;
            }
            break;

        case 24u: /* rcurveline */
            {
                uint16_t i = 0u;
                if (vm->op_count < 8u) return GT_FONT_ERR_FORMAT;
                for (; i + 7u < vm->op_count; i = (uint16_t)(i + 6u)) {
                    rc = vm_cubic_to_rel(ctx, vm, sink,
                                         vm->op_stack[i],      vm->op_stack[i + 1u],
                                         vm->op_stack[i + 2u], vm->op_stack[i + 3u],
                                         vm->op_stack[i + 4u], vm->op_stack[i + 5u]);
                    if (rc != GT_FONT_OK) return rc;
                }
                rc = vm_line_to_rel(ctx, vm, sink,
                                    vm->op_stack[i], vm->op_stack[i + 1u]);
                if (rc != GT_FONT_OK) return rc;
                vm->op_count = 0u;
            }
            break;

        case 25u: /* rlinecurve */
            {
                uint16_t i = 0u;
                if (vm->op_count < 8u) return GT_FONT_ERR_FORMAT;
                for (; i + 7u < vm->op_count; i = (uint16_t)(i + 2u)) {
                    rc = vm_line_to_rel(ctx, vm, sink,
                                        vm->op_stack[i], vm->op_stack[i + 1u]);
                    if (rc != GT_FONT_OK) return rc;
                }
                rc = vm_cubic_to_rel(ctx, vm, sink,
                                     vm->op_stack[i],      vm->op_stack[i + 1u],
                                     vm->op_stack[i + 2u], vm->op_stack[i + 3u],
                                     vm->op_stack[i + 4u], vm->op_stack[i + 5u]);
                if (rc != GT_FONT_OK) return rc;
                vm->op_count = 0u;
            }
            break;

        case 26u: /* vvcurveto */
            {
                uint16_t i   = 0u;
                int32_t  dx1 = 0;
                if (vm->op_count & 1u) {
                    dx1 = vm->op_stack[0];
                    i   = 1u;
                }
                for (; i + 3u < vm->op_count; i = (uint16_t)(i + 4u)) {
                    rc = vm_cubic_to_rel(ctx, vm, sink,
                                         dx1,                  vm->op_stack[i],
                                         vm->op_stack[i + 1u], vm->op_stack[i + 2u],
                                         0,                    vm->op_stack[i + 3u]);
                    if (rc != GT_FONT_OK) return rc;
                    dx1 = 0;
                }
                vm->op_count = 0u;
            }
            break;

        case 27u: /* hhcurveto */
            {
                uint16_t i   = 0u;
                int32_t  dy1 = 0;
                if (vm->op_count & 1u) {
                    dy1 = vm->op_stack[0];
                    i   = 1u;
                }
                for (; i + 3u < vm->op_count; i = (uint16_t)(i + 4u)) {
                    rc = vm_cubic_to_rel(ctx, vm, sink,
                                         vm->op_stack[i],      dy1,
                                         vm->op_stack[i + 1u], vm->op_stack[i + 2u],
                                         vm->op_stack[i + 3u], 0);
                    if (rc != GT_FONT_OK) return rc;
                    dy1 = 0;
                }
                vm->op_count = 0u;
            }
            break;

        case 30u: /* vhcurveto */
        case 31u: /* hvcurveto */
            {
                uint16_t i = 0u;
                int horiz = (b0 == 31u);
                while (i + 3u < vm->op_count) {
                    int     has_extra = (i + 5u == vm->op_count);
                    int32_t extra     = has_extra ? vm->op_stack[i + 4u] : 0;
                    if (horiz) {
                        rc = vm_cubic_to_rel(ctx, vm, sink,
                                             vm->op_stack[i],      0,
                                             vm->op_stack[i + 1u], vm->op_stack[i + 2u],
                                             extra,                vm->op_stack[i + 3u]);
                    } else {
                        rc = vm_cubic_to_rel(ctx, vm, sink,
                                             0,                    vm->op_stack[i],
                                             vm->op_stack[i + 1u], vm->op_stack[i + 2u],
                                             vm->op_stack[i + 3u], extra);
                    }
                    if (rc != GT_FONT_OK) return rc;
                    i = (uint16_t)(i + (has_extra ? 5u : 4u));
                    horiz = !horiz;
                }
                vm->op_count = 0u;
            }
            break;

        case 10u: /* callsubr (Local Subr) */
        case 29u: /* callgsubr (Global Subr) */
            {
                int32_t  biased_subr;
                uint32_t subr_off = 0u, subr_len = 0u;
                if (vm->op_count < 1u) return GT_FONT_ERR_FORMAT;
                if (vm->call_depth >= ctx->mem.max_cff_subr_depth) {
                    return GT_FONT_ERR_STACK_OVERFLOW;
                }
                biased_subr = vm->op_stack[--vm->op_count] >> 16;

                if (b0 == 10u) {
                    rc = get_local_subr_span(ctx, fd, biased_subr, &subr_off, &subr_len);
                } else {
                    int32_t real_g = biased_subr + (int32_t)ctx->cff_gsubr_bias;
                    if (real_g < 0 || (uint32_t)real_g >= ctx->cff_gsubrs.count) {
                        return GT_FONT_ERR_FORMAT;
                    }
                    rc = get_cff_index_item(ctx, &ctx->cff_gsubrs, (uint32_t)real_g,
                                            &subr_off, &subr_len);
                }
                if (rc != GT_FONT_OK) return rc;

                vm->call_stack[vm->call_depth].cur_off = pc;
                vm->call_stack[vm->call_depth].end_off = pc_end;
                vm->call_depth++;
                if (vm->call_depth > ctx->peak_subr_depth) {
                    ctx->peak_subr_depth = vm->call_depth;
                }
                pc         = subr_off;
                pc_end     = subr_off + subr_len;
                cs_win_end = 0u;
            }
            break;

        case 11u: /* return */
            if (vm->call_depth == 0u) return GT_FONT_ERR_FORMAT;
            vm->call_depth--;
            pc         = vm->call_stack[vm->call_depth].cur_off;
            pc_end     = vm->call_stack[vm->call_depth].end_off;
            cs_win_end = 0u;
            break;

        case 14u: /* endchar */
            vm->width_parsed = 1u;
            vm->op_count     = 0u;
            return vm_close_subpath(ctx, vm, sink);

        case 12u: /* Two-byte escape operators (flex + arithmetic) */
            {
                uint8_t b1 = 0u;
                if (pc >= pc_end) return GT_FONT_ERR_FORMAT;
                CFF_FETCH_U8(b1);

                switch (b1) {
                case 34u: /* hflex */
                    if (vm->op_count < 7u) return GT_FONT_ERR_FORMAT;
                    rc = vm_cubic_to_rel(ctx, vm, sink,
                                         vm->op_stack[0], 0,
                                         vm->op_stack[1], vm->op_stack[2],
                                         vm->op_stack[3], 0);
                    if (rc != GT_FONT_OK) return rc;
                    rc = vm_cubic_to_rel(ctx, vm, sink,
                                         vm->op_stack[4], 0,
                                         vm->op_stack[5], -vm->op_stack[2],
                                         vm->op_stack[6], 0);
                    if (rc != GT_FONT_OK) return rc;
                    vm->op_count = 0u;
                    break;

                case 35u: /* flex */
                    if (vm->op_count < 13u) return GT_FONT_ERR_FORMAT;
                    rc = vm_cubic_to_rel(ctx, vm, sink,
                                         vm->op_stack[0], vm->op_stack[1],
                                         vm->op_stack[2], vm->op_stack[3],
                                         vm->op_stack[4], vm->op_stack[5]);
                    if (rc != GT_FONT_OK) return rc;
                    rc = vm_cubic_to_rel(ctx, vm, sink,
                                         vm->op_stack[6],  vm->op_stack[7],
                                         vm->op_stack[8],  vm->op_stack[9],
                                         vm->op_stack[10], vm->op_stack[11]);
                    if (rc != GT_FONT_OK) return rc;
                    vm->op_count = 0u;
                    break;

                case 36u: /* hflex1 */
                    if (vm->op_count < 9u) return GT_FONT_ERR_FORMAT;
                    {
                        int32_t dy6 = -(vm->op_stack[1] + vm->op_stack[3] + vm->op_stack[7]);
                        rc = vm_cubic_to_rel(ctx, vm, sink,
                                             vm->op_stack[0], vm->op_stack[1],
                                             vm->op_stack[2], vm->op_stack[3],
                                             vm->op_stack[4], 0);
                        if (rc != GT_FONT_OK) return rc;
                        rc = vm_cubic_to_rel(ctx, vm, sink,
                                             vm->op_stack[5], 0,
                                             vm->op_stack[6], vm->op_stack[7],
                                             vm->op_stack[8], dy6);
                        if (rc != GT_FONT_OK) return rc;
                        vm->op_count = 0u;
                    }
                    break;

                case 37u: /* flex1 */
                    if (vm->op_count < 11u) return GT_FONT_ERR_FORMAT;
                    {
                        int32_t dx = vm->op_stack[0] + vm->op_stack[2] +
                                     vm->op_stack[4] + vm->op_stack[6] + vm->op_stack[8];
                        int32_t dy = vm->op_stack[1] + vm->op_stack[3] +
                                     vm->op_stack[5] + vm->op_stack[7] + vm->op_stack[9];
                        int32_t dx6, dy6;
                        if (gt_abs32(dx) > gt_abs32(dy)) {
                            dx6 = vm->op_stack[10];
                            dy6 = -dy;
                        } else {
                            dx6 = -dx;
                            dy6 = vm->op_stack[10];
                        }
                        rc = vm_cubic_to_rel(ctx, vm, sink,
                                             vm->op_stack[0], vm->op_stack[1],
                                             vm->op_stack[2], vm->op_stack[3],
                                             vm->op_stack[4], vm->op_stack[5]);
                        if (rc != GT_FONT_OK) return rc;
                        rc = vm_cubic_to_rel(ctx, vm, sink,
                                             vm->op_stack[6], vm->op_stack[7],
                                             vm->op_stack[8], vm->op_stack[9],
                                             dx6, dy6);
                        if (rc != GT_FONT_OK) return rc;
                        vm->op_count = 0u;
                    }
                    break;

                /* Standard Type 2 arithmetic / stack / transient storage ops */
                case 9u: /* abs */
                    if (vm->op_count >= 1u) {
                        vm->op_stack[vm->op_count - 1u] = gt_abs32(vm->op_stack[vm->op_count - 1u]);
                    }
                    break;
                case 10u: /* add */
                    if (vm->op_count >= 2u) {
                        vm->op_stack[vm->op_count - 2u] += vm->op_stack[vm->op_count - 1u];
                        vm->op_count--;
                    }
                    break;
                case 11u: /* sub */
                    if (vm->op_count >= 2u) {
                        vm->op_stack[vm->op_count - 2u] -= vm->op_stack[vm->op_count - 1u];
                        vm->op_count--;
                    }
                    break;
                case 12u: /* div (zero libgcc __aeabi_ldivmod!) */
                    if (vm->op_count >= 2u) {
                        vm->op_stack[vm->op_count - 2u] =
                            cff_div_fp16(vm->op_stack[vm->op_count - 2u],
                                         vm->op_stack[vm->op_count - 1u]);
                        vm->op_count--;
                    }
                    break;
                case 14u: /* neg */
                    if (vm->op_count >= 1u) {
                        vm->op_stack[vm->op_count - 1u] = -vm->op_stack[vm->op_count - 1u];
                    }
                    break;
                case 15u: /* eq */
                    if (vm->op_count >= 2u) {
                        int eq = (vm->op_stack[vm->op_count - 2u] == vm->op_stack[vm->op_count - 1u]);
                        vm->op_stack[vm->op_count - 2u] = eq ? 0x10000 : 0;
                        vm->op_count--;
                    }
                    break;
                case 18u: /* drop */
                    if (vm->op_count >= 1u) vm->op_count--;
                    break;
                case 20u: /* put */
                    if (vm->op_count >= 2u) {
                        int32_t idx = vm->op_stack[vm->op_count - 1u] >> 16;
                        int32_t val = vm->op_stack[vm->op_count - 2u];
                        if (idx >= 0 && idx < (int32_t)vm->transient_cap) {
                            vm->transient[idx] = val;
                        }
                        vm->op_count = (uint16_t)(vm->op_count - 2u);
                    }
                    break;
                case 21u: /* get */
                    if (vm->op_count >= 1u) {
                        int32_t idx = vm->op_stack[vm->op_count - 1u] >> 16;
                        vm->op_stack[vm->op_count - 1u] =
                            (idx >= 0 && idx < (int32_t)vm->transient_cap) ? vm->transient[idx] : 0;
                    }
                    break;
                case 22u: /* ifelse */
                    if (vm->op_count >= 4u) {
                        int32_t s1 = vm->op_stack[vm->op_count - 4u];
                        int32_t s2 = vm->op_stack[vm->op_count - 3u];
                        int32_t v1 = vm->op_stack[vm->op_count - 2u];
                        int32_t v2 = vm->op_stack[vm->op_count - 1u];
                        vm->op_stack[vm->op_count - 4u] = (v1 <= v2) ? s1 : s2;
                        vm->op_count = (uint16_t)(vm->op_count - 3u);
                    }
                    break;
                case 24u: /* mul */
                    if (vm->op_count >= 2u) {
                        int64_t p = (int64_t)vm->op_stack[vm->op_count - 2u] *
                                    (int64_t)vm->op_stack[vm->op_count - 1u];
                        vm->op_stack[vm->op_count - 2u] = (int32_t)(p >> 16);
                        vm->op_count--;
                    }
                    break;
                case 27u: /* dup */
                    if (vm->op_count >= 1u && vm->op_count < GT_NANO_CFF_MAX_OPS) {
                        vm->op_stack[vm->op_count] = vm->op_stack[vm->op_count - 1u];
                        vm->op_count++;
                    }
                    break;
                case 28u: /* exch */
                    if (vm->op_count >= 2u) {
                        int32_t t = vm->op_stack[vm->op_count - 1u];
                        vm->op_stack[vm->op_count - 1u] = vm->op_stack[vm->op_count - 2u];
                        vm->op_stack[vm->op_count - 2u] = t;
                    }
                    break;
                case 29u: /* index */
                    if (vm->op_count >= 1u) {
                        int32_t k = vm->op_stack[vm->op_count - 1u] >> 16;
                        if (k < 0) k = 0;
                        if (k + 2 <= (int32_t)vm->op_count) {
                            vm->op_stack[vm->op_count - 1u] =
                                vm->op_stack[vm->op_count - 2u - (uint16_t)k];
                        }
                    }
                    break;
                default:
                    vm->op_count = 0u;
                    break;
                }
            }
            break;

        default:
            vm->op_count = 0u;
            break;
        }
    }
}

#undef CFF_FETCH_U8

#endif /* !GT_NANO_DISABLE_CFF */
