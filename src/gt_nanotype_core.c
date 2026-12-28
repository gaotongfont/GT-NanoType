/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * gt_nanotype_core.c
 * Static Workspace Slicer (3KB Tiny-TTF / 4KB / 8KB / 10KB+),
 * O(1) MRU + Associative LRU SPI Flash Page Cache, SFNT/TTC & Cmap/Hmtx Engine,
 * Unified HAL Driver Binding & Diagnostics.
 *
 * Strictly ZERO dynamic memory allocation (0 malloc/calloc/realloc/free)
 * and ZERO 64-bit soft-division calls on 32-bit ARM Cortex-M.
 */
#include "gt_nanotype_internal.h"

uint64_t gt_nano_u64_div_u32_slow(uint64_t num, uint32_t den)
{
    uint32_t hi   = (uint32_t)(num >> 32);
    uint32_t lo   = (uint32_t)num;
    uint32_t q_hi = hi / den;
    uint64_t rem  = (uint64_t)(hi - q_hi * den);
    uint32_t q_lo = 0u;
    int i;

    for (i = 31; i >= 0; i--) {
        rem = (rem << 1) | ((uint64_t)(lo >> i) & 1ULL);
        if (rem >= (uint64_t)den) {
            rem -= (uint64_t)den;
            q_lo |= (1u << i);
        }
    }
    return ((uint64_t)q_hi << 32) | (uint64_t)q_lo;
}

/* --------- Pure-integer tiny string builder (avoids heavy printf on MCU) -------- */
static char *append_str(char *dst, char *end, const char *s)
{
    while (s && *s && dst < end) {
        *dst++ = *s++;
    }
    return dst;
}

static char *append_u32(char *dst, char *end, uint32_t v)
{
    char tmp[12];
    int n = 0;
    if (v == 0u) {
        if (dst < end) *dst++ = '0';
        return dst;
    }
    while (v > 0u && n < 12) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0 && dst < end) {
        *dst++ = tmp[--n];
    }
    return dst;
}

/* --------- Built-in memory-backed read_fn helper --------- */
int gt_nano_mem_read_cb(void *io_user, uint32_t offset, void *dst, uint32_t len)
{
    const gt_nano_mem_io_t *mem = (const gt_nano_mem_io_t *)io_user;
    if (!mem || !mem->data || (!dst && len > 0u)) return GT_FONT_ERR_ARG;
    if (offset > mem->size || len > mem->size - offset) return GT_FONT_ERR_IO;
    if (len > 0u) {
        memcpy(dst, mem->data + offset, len);
    }
    return 0;
}

const char *gt_nano_error_str(int err)
{
    switch (err) {
    case GT_FONT_OK:                 return "OK";
    case GT_FONT_ERR_ARG:            return "Invalid argument";
    case GT_FONT_ERR_IO:             return "Flash/IO read error";
    case GT_FONT_ERR_FORMAT:         return "Malformed SFNT/TTF/CFF font";
    case GT_FONT_ERR_UNSUPPORTED:    return "Unsupported font table or version";
    case GT_FONT_ERR_WORKBUF_SMALL:  return "Static work_buf smaller than minimum";
    case GT_FONT_ERR_NOT_FOUND:      return "Glyph or table not found";
    case GT_FONT_ERR_STACK_OVERFLOW: return "Fixed composite/subr/bezier stack depth exceeded";
    case GT_FONT_ERR_BUFFER_SMALL:   return "Destination bitmap buffer too small";
    case GT_FONT_ERR_CALLBACK_ABORT: return "Scanline callback aborted";
    default:                         return "Unknown error";
    }
}

/* --------- Partition 1: XIP Direct Reader & O(1) MRU + Associative LRU Page Cache --------- */
#if !defined(GT_NANO_XIP_ONLY)
static int resolve_cache_page(gt_nano_ctx_t *ctx,
                              uint32_t page_idx,
                              uint16_t *out_slot)
{
    uint16_t page_cnt = ctx->mem.io_page_count;
    uint16_t mru      = ctx->mru_page_slot;
    uint16_t victim   = 0u;
    uint32_t min_tick = 0xFFFFFFFFu;
    uint16_t i;

    if (page_cnt == 0u) return GT_FONT_ERR_IO;

    /* O(1) MRU shortcut for sequential intra-page byte/word reads */
    if (mru < page_cnt && ctx->page_tags[mru].page_idx == page_idx) {
        ctx->stat_page_hits++;
        ctx->page_tags[mru].lru_tick = ++ctx->lru_clock;
        *out_slot = mru;
        return GT_FONT_OK;
    }

    for (i = 0u; i < page_cnt; i++) {
        if (ctx->page_tags[i].page_idx == page_idx) {
            ctx->stat_page_hits++;
            ctx->page_tags[i].lru_tick = ++ctx->lru_clock;
            ctx->mru_page_slot = i;
            *out_slot = i;
            return GT_FONT_OK;
        }
        if (ctx->page_tags[i].page_idx == 0xFFFFFFFFu) {
            victim   = i;
            min_tick = 0u;
        } else if (min_tick != 0u && ctx->page_tags[i].lru_tick < min_tick) {
            min_tick = ctx->page_tags[i].lru_tick;
            victim   = i;
        }
    }

    {
        uint32_t page_file_off = page_idx << GT_NANO_PAGE_SHIFT;
        uint32_t fetch_len     = GT_NANO_PAGE_SIZE;
        uint8_t *page_ptr      = ctx->page_data + ((uint32_t)victim << GT_NANO_PAGE_SHIFT);
        int rc;

        if (ctx->font_file_size > 0u) {
            if (page_file_off >= ctx->font_file_size) return GT_FONT_ERR_IO;
            if (fetch_len > ctx->font_file_size - page_file_off) {
                fetch_len = ctx->font_file_size - page_file_off;
            }
        }

        ctx->stat_page_misses++;
        ctx->stat_io_calls++;
        ctx->stat_io_bytes += fetch_len;

        rc = ctx->read_fn(ctx->io_user, page_file_off, page_ptr, fetch_len);
        if (rc != 0) return GT_FONT_ERR_IO;

        ctx->page_tags[victim].page_idx  = page_idx;
        ctx->page_tags[victim].valid_len = (uint16_t)fetch_len;
        ctx->page_tags[victim].lru_tick  = ++ctx->lru_clock;
        ctx->mru_page_slot               = victim;
        *out_slot                        = victim;
    }
    return GT_FONT_OK;
}
#endif /* !GT_NANO_XIP_ONLY */

const uint8_t *gt_nano_peek_page(gt_nano_ctx_t *ctx,
                                 uint32_t offset,
                                 uint32_t *out_avail,
                                 uint16_t *out_slot)
{
    if (!ctx || !out_avail) return NULL;
#if defined(GT_NANO_XIP_ONLY)
    if (offset >= ctx->font_file_size) return NULL;
    *out_avail = ctx->font_file_size - offset;
    if (out_slot) *out_slot = 0u;
    return ctx->xip_base + offset;
#else
    if (ctx->xip_base) {
        if (offset >= ctx->font_file_size) return NULL;
        *out_avail = ctx->font_file_size - offset;
        if (out_slot) *out_slot = 0u;
        return ctx->xip_base + offset;
    }
    {
        uint32_t page_idx;
        uint32_t in_page;
        uint16_t slot = 0u;
        uint16_t valid_len;

        if (ctx->font_file_size > 0u && offset >= ctx->font_file_size) {
            return NULL;
        }
        page_idx = offset >> GT_NANO_PAGE_SHIFT;
        in_page  = offset & GT_NANO_PAGE_MASK;

        if (resolve_cache_page(ctx, page_idx, &slot) != GT_FONT_OK) {
            return NULL;
        }
        valid_len = ctx->page_tags[slot].valid_len;
        if (in_page >= valid_len) {
            return NULL;
        }

        *out_avail = (uint32_t)valid_len - in_page;
        if (out_slot) *out_slot = slot;
        return ctx->page_data + ((uint32_t)slot << GT_NANO_PAGE_SHIFT) + in_page;
    }
#endif
}

int gt_nano_read_bytes(gt_nano_ctx_t *ctx, uint32_t offset, void *dst, uint32_t len)
{
    uint8_t *out = (uint8_t *)dst;

    if (!ctx || (!dst && len > 0u)) return GT_FONT_ERR_ARG;
    if (len == 0u) return GT_FONT_OK;

#if defined(GT_NANO_XIP_ONLY)
    if (offset > ctx->font_file_size || len > ctx->font_file_size - offset) {
        return GT_FONT_ERR_IO;
    }
    if (len == 1u) out[0] = ctx->xip_base[offset];
    else memcpy(out, ctx->xip_base + offset, len);
    return GT_FONT_OK;
#else
    if (ctx->xip_base) {
        if (offset > ctx->font_file_size || len > ctx->font_file_size - offset) {
            return GT_FONT_ERR_IO;
        }
        if (len == 1u) out[0] = ctx->xip_base[offset];
        else memcpy(out, ctx->xip_base + offset, len);
        return GT_FONT_OK;
    }
    if (ctx->font_file_size > 0u) {
        if (offset > ctx->font_file_size || len > ctx->font_file_size - offset) {
            return GT_FONT_ERR_IO;
        }
    }

    while (len > 0u) {
        uint32_t page_idx = offset >> GT_NANO_PAGE_SHIFT;
        uint32_t in_page  = offset & GT_NANO_PAGE_MASK;
        uint32_t chunk    = GT_NANO_PAGE_SIZE - in_page;
        uint16_t slot     = 0u;
        const uint8_t *src;
        int rc;

        if (chunk > len) chunk = len;

        rc = resolve_cache_page(ctx, page_idx, &slot);
        if (rc != GT_FONT_OK) return rc;
        if (in_page + chunk > ctx->page_tags[slot].valid_len) {
            return GT_FONT_ERR_IO;
        }

        src = ctx->page_data + ((uint32_t)slot << GT_NANO_PAGE_SHIFT) + in_page;
        if (chunk == 1u) {
            out[0] = src[0];
        } else {
            memcpy(out, src, chunk);
        }

        offset += chunk;
        out    += chunk;
        len    -= chunk;
    }

    return GT_FONT_OK;
#endif
}

int gt_nano_read_u8(gt_nano_ctx_t *ctx, uint32_t offset, uint8_t *out_v)
{
    return gt_nano_read_bytes(ctx, offset, out_v, 1u);
}

int gt_nano_read_be16(gt_nano_ctx_t *ctx, uint32_t offset, uint16_t *out_v)
{
    uint8_t b[2];
    int rc;
    if (!out_v) return GT_FONT_ERR_ARG;
    rc = gt_nano_read_bytes(ctx, offset, b, 2u);
    if (rc != GT_FONT_OK) return rc;
    *out_v = gt_be16(b);
    return GT_FONT_OK;
}

int gt_nano_read_be32(gt_nano_ctx_t *ctx, uint32_t offset, uint32_t *out_v)
{
    uint8_t b[4];
    int rc;
    if (!out_v) return GT_FONT_ERR_ARG;
    rc = gt_nano_read_bytes(ctx, offset, b, 4u);
    if (rc != GT_FONT_OK) return rc;
    *out_v = gt_be32(b);
    return GT_FONT_OK;
}

/* --------- Deterministic Zero-Malloc Static Workspace Slicer --------- */
static uint32_t align8_u32(uint32_t x)
{
    return (x + 7u) & ~7u;
}

typedef struct {
    uint16_t min_usable;
    uint8_t  page_cnt;
    uint8_t  guide_cnt;
    uint8_t  cmap_lru_cnt;
    uint8_t  metrics_lru_cnt;
    uint8_t  fd_lru_cnt;
    uint8_t  comp_depth;
    uint8_t  bezier_depth;
    uint8_t  transient_cap;
    uint16_t cover_px_cap;
} gt_tier_preset_t;

static const gt_tier_preset_t s_tier_presets[6] = {
    {9216u, 20u, 64u, 64u, 22u, 12u, 10u, 12u, GT_NANO_CFF_TRANSIENT_8K, 256u},
    {8184u, 20u, 48u, 32u, 22u,  8u,  8u, 12u, GT_NANO_CFF_TRANSIENT_8K, 256u},
    {6144u, 14u, 32u, 32u, 16u,  8u,  8u, 12u, GT_NANO_CFF_TRANSIENT_8K, 256u},
    {4088u,  8u, 16u, 16u,  8u,  4u,  5u,  9u, GT_NANO_CFF_TRANSIENT_4K, 128u},
    {3064u,  6u, 12u, 16u,  4u,  0u,  4u,  9u,                       0u,  64u},
    {   0u,  0u,  8u,  8u,  4u,  0u,  4u,  9u,                       0u,  64u}
};

static int slice_static_workspace(uint8_t *raw_buf,
                                  uint32_t raw_size,
                                  int is_xip,
                                  gt_nano_ctx_t **out_ctx)
{
    uintptr_t addr     = (uintptr_t)raw_buf;
    uint32_t  lead_pad = (uint32_t)((8u - (addr & 7u)) & 7u);
    uint32_t  min_req  = GT_NANO_WORKBUF_MIN;
    uint8_t  *base;
    uint32_t  usable;
    uint32_t  ctx_bytes;
    uint32_t  cursor;
    gt_nano_ctx_t *ctx;
    const gt_tier_preset_t *pr = &s_tier_presets[5];
    uint32_t ti;

    uint16_t page_cnt;
    uint16_t guide_cnt;
    uint16_t cmap_lru_cnt;
    uint16_t metrics_lru_cnt;
    uint16_t fd_lru_cnt;
    uint16_t comp_depth;
    uint16_t bezier_depth;
    uint16_t transient_cap;
    uint16_t cover_px_cap;

    uint32_t p1_tags_b, p1_data_b, p1_total_b;
    uint32_t p2_guide_b, p2_cmap_b, p2_met_b, p2_fd_b, p2_total_b;
    uint32_t p3_comp_b, p3_vm_b, p3_trans_b, p3_bez_b, p3_scr_b, p3_total_b;
    uint32_t p4_cover_b, p4_line_b, p4_rem_b, p4_cross_cnt, p4_cross_b, p4_total_b;

#if defined(GT_NANO_DISABLE_CFF)
    min_req = is_xip ? GT_NANO_WORKBUF_XIP_TINY_TTF : GT_NANO_WORKBUF_TINY_TTF;
#endif

    if (!raw_buf || raw_size < min_req) {
        return GT_FONT_ERR_WORKBUF_SMALL;
    }
    if (raw_size - lead_pad < min_req - 8u) {
        return GT_FONT_ERR_WORKBUF_SMALL;
    }

    base   = raw_buf + lead_pad;
    usable = (raw_size - lead_pad) & ~7u;
    memset(base, 0, usable);

    ctx       = (gt_nano_ctx_t *)base;
    ctx_bytes = align8_u32((uint32_t)sizeof(gt_nano_ctx_t));

    for (ti = 0u; ti < 6u; ti++) {
        if (usable >= (uint32_t)s_tier_presets[ti].min_usable) {
            pr = &s_tier_presets[ti];
            break;
        }
    }
    page_cnt        = pr->page_cnt;
    guide_cnt       = pr->guide_cnt;
    cmap_lru_cnt    = pr->cmap_lru_cnt;
    metrics_lru_cnt = pr->metrics_lru_cnt;
    fd_lru_cnt      = pr->fd_lru_cnt;
    comp_depth      = pr->comp_depth;
    bezier_depth    = pr->bezier_depth;
    transient_cap   = pr->transient_cap;
    cover_px_cap    = pr->cover_px_cap;

    if (usable >= 9216u) {
        uint32_t extra       = usable - 8192u;
        uint32_t extra_pages = (extra >> 8); /* ~55% of extra bytes -> 128B pages */
        uint32_t extra_met   = (extra >> 7);
        if (extra_pages > 96u) extra_pages = 96u;
        if (extra_met > 64u)   extra_met   = 64u;
        page_cnt        = (uint16_t)(20u + extra_pages);
        metrics_lru_cnt = (uint16_t)(22u + (extra_met >> 2));
    }

#if defined(GT_NANO_XIP_ONLY)
    (void)is_xip;
    page_cnt = 0u;
#else
    if (is_xip) {
        /* XIP zero-page-cache mode: redirect entire P1 budget to P4 contour cache */
        page_cnt = 0u;
    }
#endif
#if defined(GT_NANO_DISABLE_CFF)
    /* Reclaim CFF FDArray micro-cache & CFF Type 2 VM RAM for contour cache & scanline pool */
    fd_lru_cnt    = 0u;
    transient_cap = 0u;
    (void)transient_cap;
#endif
#if defined(GT_NANO_DISABLE_GLYF)
    /* Reclaim TTF composite transform stack RAM for contour cache & scanline pool */
    comp_depth    = 0u;
#endif

    cursor = ctx_bytes;

    /* Partition 1: SPI Flash / FS LRU Page Cache (0 B in XIP mode) */
#if defined(GT_NANO_XIP_ONLY)
    p1_tags_b  = 0u;
    p1_data_b  = 0u;
    p1_total_b = 0u;
    (void)p1_tags_b;
    (void)p1_data_b;
#else
    p1_tags_b  = align8_u32((uint32_t)page_cnt * (uint32_t)sizeof(gt_page_tag_t));
    p1_data_b  = (uint32_t)page_cnt * GT_NANO_PAGE_SIZE;
    p1_total_b = p1_tags_b + p1_data_b;
    ctx->page_tags = (page_cnt > 0u) ? (gt_page_tag_t *)(base + cursor) : NULL;
    cursor += p1_tags_b;
    ctx->page_data = (page_cnt > 0u) ? (base + cursor) : NULL;
    cursor += p1_data_b;
#endif

    /* Partition 2: SFNT/CFF Table & Cmap/Metrics Micro-Cache */
    p2_guide_b = align8_u32((uint32_t)guide_cnt * (uint32_t)sizeof(gt_cmap_guide_t));
    p2_cmap_b  = align8_u32((uint32_t)cmap_lru_cnt * (uint32_t)sizeof(gt_cmap_lru_t));
    p2_met_b   = align8_u32((uint32_t)metrics_lru_cnt * (uint32_t)sizeof(gt_metrics_cache_t));
    p2_fd_b    = align8_u32((uint32_t)fd_lru_cnt * (uint32_t)sizeof(gt_cff_fd_cache_t));
    p2_total_b = p2_guide_b + p2_cmap_b + p2_met_b + p2_fd_b;

    ctx->cmap_guides = (gt_cmap_guide_t *)(base + cursor);
    cursor += p2_guide_b;
    ctx->cmap_lru    = (gt_cmap_lru_t *)(base + cursor);
    cursor += p2_cmap_b;
    ctx->metrics_lru = (gt_metrics_cache_t *)(base + cursor);
    cursor += p2_met_b;
    ctx->cff_fd_lru  = (fd_lru_cnt > 0u) ? (gt_cff_fd_cache_t *)(base + cursor) : NULL;
    cursor += p2_fd_b;

    /* Partition 3: Parse & Composite / CFF Type 2 VM / Bezier Subdivision Stack */
    ctx->p3_base = base + cursor;
    p3_comp_b    = align8_u32((uint32_t)comp_depth * (uint32_t)sizeof(gt_ttf_comp_frame_t));
#if defined(GT_NANO_DISABLE_CFF)
    p3_vm_b      = 0u;
    p3_trans_b   = 0u;
#else
    p3_vm_b      = align8_u32((uint32_t)sizeof(gt_cff_vm_t));
    p3_trans_b   = align8_u32((uint32_t)transient_cap * (uint32_t)sizeof(int32_t));
#endif
    p3_bez_b     = align8_u32((uint32_t)bezier_depth * (uint32_t)sizeof(gt_bezier_frame_t));
    p3_scr_b     = 32u;
    p3_total_b   = p3_comp_b + p3_vm_b + p3_trans_b + p3_bez_b + p3_scr_b;

    ctx->comp_stack = (comp_depth > 0u) ? (gt_ttf_comp_frame_t *)(base + cursor) : NULL;
    cursor += p3_comp_b;
#if defined(GT_NANO_DISABLE_CFF)
    ctx->cff_vm = NULL;
#else
    ctx->cff_vm = (gt_cff_vm_t *)(base + cursor);
    cursor += p3_vm_b;
    ctx->cff_vm->transient     = (int32_t *)(base + cursor);
    ctx->cff_vm->transient_cap = transient_cap;
    cursor += p3_trans_b;
#endif
    ctx->bezier_stack  = (gt_bezier_frame_t *)(base + cursor);
    cursor += p3_bez_b;
    ctx->parse_scratch = base + cursor;
    cursor += p3_scr_b;

    /*
     * Partition 4: Streaming Scanline Rasterizer.
     * Placed as `[raster_crossings][raster_cover][raster_line_out]` so `p3_base` and
     * the front of `raster_crossings` form one contiguous block for relocated contour caching!
     */
    p4_cover_b = align8_u32((uint32_t)cover_px_cap * (uint32_t)sizeof(uint16_t));
    p4_line_b  = align8_u32((uint32_t)cover_px_cap * (uint32_t)sizeof(uint8_t));
    if (cursor + p4_cover_b + p4_line_b + 64u * (uint32_t)sizeof(int32_t) > usable) {
        return GT_FONT_ERR_WORKBUF_SMALL;
    }

    p4_rem_b     = usable - cursor - p4_cover_b - p4_line_b;
    p4_cross_cnt = (p4_rem_b / (uint32_t)sizeof(int32_t)) & ~1u; /* Even count -> 8B aligned */
    if (p4_cross_cnt > 16384u) p4_cross_cnt = 16384u;
    p4_cross_b   = p4_cross_cnt * (uint32_t)sizeof(int32_t);

    ctx->raster_crossings = (int32_t *)(base + cursor);
    cursor += p4_cross_b;
    ctx->raster_cover     = (uint16_t *)(base + cursor);
    cursor += p4_cover_b;
    ctx->raster_line_out  = base + cursor;
    cursor += p4_line_b;
    p4_total_b = p4_cross_b + p4_cover_b + p4_line_b;

    /* Record honest byte-exact memory ledger */
    ctx->mem.work_buf_total          = raw_size;
    ctx->mem.alignment_pad_bytes     = lead_pad;
    ctx->mem.ctx_header_bytes        = ctx_bytes;
    ctx->mem.io_page_cache_bytes     = p1_total_b;
    ctx->mem.table_micro_cache_bytes = p2_total_b;
    ctx->mem.parse_subr_stack_bytes  = p3_total_b;
    ctx->mem.scanline_raster_bytes   = p4_total_b;
    ctx->mem.unused_slack_bytes      = raw_size - lead_pad - cursor;

    ctx->mem.io_page_size            = (page_cnt > 0u) ? GT_NANO_PAGE_SIZE : 0u;
    ctx->mem.io_page_count           = page_cnt;
    ctx->mem.cmap_guidepost_count    = guide_cnt;
    ctx->mem.cmap_lru_count          = cmap_lru_cnt;
    ctx->mem.metrics_lru_count       = metrics_lru_cnt;
    ctx->mem.cff_fd_lru_count        = fd_lru_cnt;
    ctx->mem.max_composite_depth     = comp_depth;
#if defined(GT_NANO_DISABLE_CFF)
    ctx->mem.max_cff_subr_depth      = 0u;
#else
    ctx->mem.max_cff_subr_depth      = GT_NANO_CFF_MAX_SUBR_DEPTH;
#endif
    ctx->mem.max_bezier_depth        = bezier_depth;
    ctx->mem.raster_cover_px_cap     = cover_px_cap;
    ctx->mem.raster_crossing_cap     = (uint16_t)p4_cross_cnt;

    *out_ctx = ctx;
    return GT_FONT_OK;
}

static void invalidate_all_caches(gt_nano_ctx_t *ctx)
{
    uint16_t i;
    ctx->cached_outline_gid = 0xFFFFFFFFu;
    ctx->cached_outline_px  = 0u;
    ctx->cached_outline_len = 0u;

#if !defined(GT_NANO_XIP_ONLY)
    ctx->mru_page_slot      = 0xFFFFu;
    for (i = 0u; i < ctx->mem.io_page_count; i++) {
        ctx->page_tags[i].page_idx  = 0xFFFFFFFFu;
        ctx->page_tags[i].lru_tick  = 0u;
        ctx->page_tags[i].valid_len = 0u;
    }
#endif
    for (i = 0u; i < ctx->mem.cmap_lru_count; i++) {
        ctx->cmap_lru[i].codepoint = 0xFFFFFFFFu;
        ctx->cmap_lru[i].gid       = 0u;
    }
    for (i = 0u; i < ctx->mem.metrics_lru_count; i++) {
        ctx->metrics_lru[i].gid        = 0xFFFFFFFFu;
        ctx->metrics_lru[i].bbox_valid = 0u;
        ctx->metrics_lru[i].lru_tick   = 0u;
    }
    for (i = 0u; i < ctx->mem.cff_fd_lru_count; i++) {
        ctx->cff_fd_lru[i].fd_index = 0xFFu;
        ctx->cff_fd_lru[i].lru_tick = 0u;
    }
}

void gt_nano_reset_stats(gt_nano_ctx_t *ctx, int flush_caches)
{
    if (!ctx) return;
    if (flush_caches) {
        invalidate_all_caches(ctx);
    }
    ctx->stat_io_calls       = 0u;
    ctx->stat_io_bytes       = 0u;
#if !defined(GT_NANO_XIP_ONLY)
    ctx->stat_page_hits      = 0u;
    ctx->stat_page_misses    = 0u;
#endif
    ctx->stat_cmap_hits      = 0u;
    ctx->stat_cmap_misses    = 0u;
    ctx->stat_metrics_hits   = 0u;
    ctx->stat_metrics_misses = 0u;
    ctx->peak_comp_depth     = 0u;
    ctx->peak_subr_depth     = 0u;
    ctx->peak_bezier_depth   = 0u;
    ctx->peak_crossings      = 0u;
}

/* --------- SFNT & Cmap Initialization --------- */
#define GT_TAG(a, b, c, d) \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

static int init_cmap_table(gt_nano_ctx_t *ctx)
{
    uint8_t  hdr[4];
    uint16_t num_sub;
    uint16_t i;
    int      best_score = -1;
    uint32_t best_off   = 0u;
    uint16_t best_fmt   = 0u;
    int      rc;

    if (ctx->tbl_cmap_off == 0u || ctx->tbl_cmap_len < 4u) {
        return GT_FONT_ERR_FORMAT;
    }
    rc = gt_nano_read_bytes(ctx, ctx->tbl_cmap_off, hdr, 4u);
    if (rc != GT_FONT_OK) return rc;
    num_sub = gt_be16(hdr + 2);

    for (i = 0u; i < num_sub; i++) {
        uint8_t  rec[8];
        uint16_t plat, enc, fmt;
        uint32_t rel_off, abs_off;
        int      score = -1;

        rc = gt_nano_read_bytes(ctx, ctx->tbl_cmap_off + 4u + (uint32_t)i * 8u, rec, 8u);
        if (rc != GT_FONT_OK) return rc;
        plat    = gt_be16(rec);
        enc     = gt_be16(rec + 2);
        rel_off = gt_be32(rec + 4);
        if (rel_off >= ctx->tbl_cmap_len) continue;
        abs_off = ctx->tbl_cmap_off + rel_off;

        rc = gt_nano_read_be16(ctx, abs_off, &fmt);
        if (rc != GT_FONT_OK) continue;

        if (fmt == 12u) {
            if ((plat == 3u && enc == 10u) || (plat == 0u && enc >= 3u)) score = 100;
            else if (plat == 0u) score = 90;
        } else if (fmt == 4u) {
            if (plat == 3u && enc == 1u) score = 80;
            else if (plat == 0u && enc == 3u) score = 75;
            else if (plat == 0u) score = 70;
            else if (plat == 3u && enc == 0u) score = 50;
        }

        if (score > best_score) {
            best_score = score;
            best_off   = abs_off;
            best_fmt   = fmt;
        }
    }

    if (best_score < 0) return GT_FONT_ERR_UNSUPPORTED;

    ctx->cmap_format  = best_fmt;
    ctx->cmap_sub_off = best_off;

    if (best_fmt == 4u) {
        uint8_t  f4[14];
        uint16_t seg_count_x2, seg_count;
        uint32_t end_arr, start_arr;
        uint16_t g_cnt, g;

        rc = gt_nano_read_bytes(ctx, best_off, f4, 14u);
        if (rc != GT_FONT_OK) return rc;
        ctx->cmap_sub_len = gt_be16(f4 + 2);
        seg_count_x2      = gt_be16(f4 + 6);
        if (seg_count_x2 < 2u || (seg_count_x2 & 1u)) return GT_FONT_ERR_FORMAT;
        seg_count = seg_count_x2 >> 1;
        ctx->cmap_entry_count = seg_count;

        end_arr   = best_off + 14u;
        start_arr = end_arr + (uint32_t)seg_count_x2 + 2u;

        g_cnt = ctx->mem.cmap_guidepost_count;
        if (g_cnt > seg_count) g_cnt = seg_count;
        for (g = 0u; g < g_cnt; g++) {
            uint32_t idx = ((uint32_t)(g + 1u) * (uint32_t)seg_count - 1u) / (uint32_t)g_cnt;
            uint16_t ec, sc;
            rc = gt_nano_read_be16(ctx, end_arr + idx * 2u, &ec);
            if (rc != GT_FONT_OK) return rc;
            rc = gt_nano_read_be16(ctx, start_arr + idx * 2u, &sc);
            if (rc != GT_FONT_OK) return rc;
            ctx->cmap_guides[g].end_code   = ec;
            ctx->cmap_guides[g].start_code = sc;
            ctx->cmap_guides[g].entry_idx  = idx;
        }
        ctx->mem.cmap_guidepost_count = g_cnt;
    } else if (best_fmt == 12u) {
        uint8_t  f12[16];
        uint32_t num_groups, grp_base;
        uint16_t g_cnt, g;

        rc = gt_nano_read_bytes(ctx, best_off, f12, 16u);
        if (rc != GT_FONT_OK) return rc;
        ctx->cmap_sub_len     = gt_be32(f12 + 4);
        num_groups            = gt_be32(f12 + 12);
        if (num_groups == 0u) return GT_FONT_ERR_FORMAT;
        ctx->cmap_entry_count = num_groups;
        grp_base              = best_off + 16u;

        g_cnt = ctx->mem.cmap_guidepost_count;
        if ((uint32_t)g_cnt > num_groups) g_cnt = (uint16_t)num_groups;
        for (g = 0u; g < g_cnt; g++) {
            uint32_t idx = (uint32_t)gt_u64_div_u32(
                (uint64_t)(g + 1u) * (uint64_t)num_groups - 1ULL,
                (uint32_t)g_cnt);
            uint8_t grp[12];
            rc = gt_nano_read_bytes(ctx, grp_base + idx * 12u, grp, 12u);
            if (rc != GT_FONT_OK) return rc;
            ctx->cmap_guides[g].start_code = gt_be32(grp);
            ctx->cmap_guides[g].end_code   = gt_be32(grp + 4);
            ctx->cmap_guides[g].entry_idx  = idx;
        }
        ctx->mem.cmap_guidepost_count = g_cnt;
    }

    return GT_FONT_OK;
}

static int parse_sfnt_tables(gt_nano_ctx_t *ctx, uint16_t ttc_index)
{
    uint8_t  hdr[12];
    uint32_t dir_off = 0u;
    uint32_t sfnt_ver;
    uint16_t num_tables, i;
    int      rc;

    rc = gt_nano_read_bytes(ctx, 0u, hdr, 12u);
    if (rc != GT_FONT_OK) return rc;

    sfnt_ver = gt_be32(hdr);
    if (sfnt_ver == GT_TAG('t', 't', 'c', 'f')) {
        uint32_t num_fonts = gt_be32(hdr + 8);
        if ((uint32_t)ttc_index >= num_fonts) return GT_FONT_ERR_ARG;
        rc = gt_nano_read_be32(ctx, 12u + (uint32_t)ttc_index * 4u, &dir_off);
        if (rc != GT_FONT_OK) return rc;
        rc = gt_nano_read_bytes(ctx, dir_off, hdr, 12u);
        if (rc != GT_FONT_OK) return rc;
        sfnt_ver = gt_be32(hdr);
    }

    if (sfnt_ver == 0x00010000u || sfnt_ver == GT_TAG('t', 'r', 'u', 'e')) {
#if defined(GT_NANO_DISABLE_GLYF)
        return GT_FONT_ERR_UNSUPPORTED;
#else
        ctx->outline_kind = (uint8_t)GT_NANO_OUTLINE_TTF;
#endif
    } else if (sfnt_ver == GT_TAG('O', 'T', 'T', 'O')) {
#if defined(GT_NANO_DISABLE_CFF)
        return GT_FONT_ERR_UNSUPPORTED;
#else
        ctx->outline_kind = (uint8_t)GT_NANO_OUTLINE_CFF;
#endif
    } else {
        return GT_FONT_ERR_UNSUPPORTED;
    }

    num_tables = gt_be16(hdr + 4);
    if (num_tables == 0u || num_tables > 128u) return GT_FONT_ERR_FORMAT;

    for (i = 0u; i < num_tables; i++) {
        uint8_t  trec[16];
        uint32_t tag, off, len;

        rc = gt_nano_read_bytes(ctx, dir_off + 12u + (uint32_t)i * 16u, trec, 16u);
        if (rc != GT_FONT_OK) return rc;
        tag = gt_be32(trec);
        off = gt_be32(trec + 8);
        len = gt_be32(trec + 12);

        if (tag == GT_TAG('h', 'e', 'a', 'd')) {
            ctx->tbl_head_off = off; ctx->tbl_head_len = len;
        } else if (tag == GT_TAG('h', 'h', 'e', 'a')) {
            ctx->tbl_hhea_off = off; ctx->tbl_hhea_len = len;
        } else if (tag == GT_TAG('m', 'a', 'x', 'p')) {
            ctx->tbl_maxp_off = off; ctx->tbl_maxp_len = len;
        } else if (tag == GT_TAG('c', 'm', 'a', 'p')) {
            ctx->tbl_cmap_off = off; ctx->tbl_cmap_len = len;
        } else if (tag == GT_TAG('h', 'm', 't', 'x')) {
            ctx->tbl_hmtx_off = off; ctx->tbl_hmtx_len = len;
        } else if (tag == GT_TAG('l', 'o', 'c', 'a')) {
            ctx->tbl_loca_off = off; ctx->tbl_loca_len = len;
        } else if (tag == GT_TAG('g', 'l', 'y', 'f')) {
            ctx->tbl_glyf_off = off; ctx->tbl_glyf_len = len;
        } else if (tag == GT_TAG('C', 'F', 'F', ' ')) {
            ctx->tbl_cff_off  = off; ctx->tbl_cff_len  = len;
        }
    }

    if (ctx->tbl_head_len < 54u || ctx->tbl_hhea_len < 36u ||
        ctx->tbl_maxp_len < 6u  || ctx->tbl_hmtx_len < 4u) {
        return GT_FONT_ERR_FORMAT;
    }

    /* Parse `head` */
    {
        uint8_t head_b[54];
        rc = gt_nano_read_bytes(ctx, ctx->tbl_head_off, head_b, 54u);
        if (rc != GT_FONT_OK) return rc;
        ctx->lsb_at_x0    = (uint8_t)((gt_be16(head_b + 16) & 0x0002u) != 0u);
        ctx->units_per_em = gt_be16(head_b + 18);
        if (ctx->units_per_em < 16u || ctx->units_per_em > 16384u) {
            return GT_FONT_ERR_FORMAT;
        }
        ctx->loca_is_32 = (uint8_t)(gt_bes16(head_b + 50) != 0);
    }

    /* Parse `maxp` */
    rc = gt_nano_read_be16(ctx, ctx->tbl_maxp_off + 4u, &ctx->num_glyphs);
    if (rc != GT_FONT_OK || ctx->num_glyphs == 0u) return GT_FONT_ERR_FORMAT;

    /* Parse `hhea` */
    {
        uint8_t hhea_b[36];
        rc = gt_nano_read_bytes(ctx, ctx->tbl_hhea_off, hhea_b, 36u);
        if (rc != GT_FONT_OK) return rc;
        ctx->ascender_funit  = gt_bes16(hhea_b + 4);
        ctx->descender_funit = gt_bes16(hhea_b + 6);
        ctx->line_gap_funit  = gt_bes16(hhea_b + 8);
        ctx->num_hmetrics    = gt_be16(hhea_b + 34);
        if (ctx->num_hmetrics == 0u) return GT_FONT_ERR_FORMAT;
    }

    if (ctx->outline_kind == (uint8_t)GT_NANO_OUTLINE_TTF) {
        if (ctx->tbl_loca_off == 0u || ctx->tbl_glyf_off == 0u) {
            return GT_FONT_ERR_FORMAT;
        }
    } else {
#if defined(GT_NANO_DISABLE_CFF)
        return GT_FONT_ERR_UNSUPPORTED;
#else
        if (ctx->tbl_cff_off == 0u) return GT_FONT_ERR_FORMAT;
        rc = gt_nano_cff_init(ctx);
        if (rc != GT_FONT_OK) return rc;
#endif
    }

    return init_cmap_table(ctx);
}

static void emit_init_advisory_log(const gt_nano_ctx_t *ctx, int suppress_hint)
{
    char msg[240];
    char *p, *end;
    if (!ctx->log_fn) return;

    p   = msg;
    end = msg + sizeof(msg) - 1;
    p = append_str(p, end, "[GT-NanoType] Ready: ");
    p = append_str(p, end, ctx->outline_kind == GT_NANO_OUTLINE_CFF
                   ? (ctx->is_cid_cff ? "OTF/CFF-CID" : "OTF/CFF")
                   : "TTF/glyf");
    p = append_str(p, end, ", UPM=");
    p = append_u32(p, end, ctx->units_per_em);
    p = append_str(p, end, ", glyphs=");
    p = append_u32(p, end, ctx->num_glyphs);
    p = append_str(p, end, ", StaticRAM=");
    p = append_u32(p, end, ctx->mem.work_buf_total);
    p = append_str(p, end, "B (0 malloc)");
    *p = '\0';
    ctx->log_fn(ctx->log_user, GT_LOG_INFO, msg);

    if (!suppress_hint && ctx->font_file_size > 0u) {
        p = msg;
        p = append_str(p, end, "[GT-NanoType Hint] Raw font Flash footprint = ");
        p = append_u32(p, end, ctx->font_file_size / 1024u);
        p = append_str(p, end, " KB. Seamless upgrade via gt_font_driver_t to Genitop GT-AtomType shrinks GB2312 to ~425 KB / GBK to ~1024 KB with 0 UI code changes.");
        *p = '\0';
        ctx->log_fn(ctx->log_user, GT_LOG_HINT, msg);
    }
}

/* --------- Public Initialization & Diagnostics --------- */
int gt_nano_init(const gt_nano_config_t *cfg,
                 gt_nano_ctx_t **out_ctx,
                 gt_font_face_t *out_face)
{
    gt_nano_ctx_t *ctx = NULL;
    int is_xip;
    int rc;

    if (!cfg || !cfg->work_buf || !out_ctx) {
        return GT_FONT_ERR_ARG;
    }
#if defined(GT_NANO_XIP_ONLY)
    if (!cfg->xip_base || cfg->font_file_size < 12u) {
        return GT_FONT_ERR_ARG;
    }
    is_xip = 1;
#else
    is_xip = (cfg->xip_base != NULL) ? 1 : 0;
    if (is_xip) {
        if (cfg->font_file_size < 12u) return GT_FONT_ERR_ARG;
    } else {
        if (!cfg->read_fn) return GT_FONT_ERR_ARG;
    }
#endif

    rc = slice_static_workspace(cfg->work_buf, cfg->work_buf_size, is_xip, &ctx);
    if (rc != GT_FONT_OK) return rc;

    ctx->xip_base               = cfg->xip_base;
#if !defined(GT_NANO_XIP_ONLY)
    ctx->read_fn                = cfg->read_fn;
    ctx->io_user                = cfg->io_user;
#endif
    ctx->log_fn                 = cfg->log_fn;
    ctx->log_user               = cfg->log_user;
    ctx->font_file_size         = cfg->font_file_size;
    ctx->small_cjk_gamma_enable = cfg->small_cjk_gamma_enable;

    invalidate_all_caches(ctx);

    rc = parse_sfnt_tables(ctx, cfg->ttc_index);
    if (rc != GT_FONT_OK) return rc;

    emit_init_advisory_log(ctx, cfg->suppress_upgrade_hint);

    *out_ctx = ctx;
    if (out_face) {
        out_face->drv        = &gt_nanotype_driver;
        out_face->engine_ctx = ctx;
    }
    return GT_FONT_OK;
}

int gt_nano_get_diagnostics(const gt_nano_ctx_t *ctx,
                            gt_nano_diagnostics_t *out_diag)
{
    if (!ctx || !out_diag) return GT_FONT_ERR_ARG;
    memset(out_diag, 0, sizeof(*out_diag));

    out_diag->outline_kind          = (gt_nano_outline_kind_t)ctx->outline_kind;
    out_diag->is_cid_cff            = ctx->is_cid_cff;
    out_diag->units_per_em          = ctx->units_per_em;
    out_diag->num_glyphs            = ctx->num_glyphs;
    out_diag->cmap_format           = ctx->cmap_format;
    out_diag->font_file_size        = ctx->font_file_size;
    out_diag->mem                   = ctx->mem;

    out_diag->io_read_calls         = ctx->stat_io_calls;
    out_diag->io_read_bytes         = ctx->stat_io_bytes;
#if !defined(GT_NANO_XIP_ONLY)
    out_diag->page_cache_hits       = ctx->stat_page_hits;
    out_diag->page_cache_misses     = ctx->stat_page_misses;
#endif

    out_diag->cmap_cache_hits       = ctx->stat_cmap_hits;
    out_diag->cmap_cache_misses     = ctx->stat_cmap_misses;
    out_diag->metrics_cache_hits    = ctx->stat_metrics_hits;
    out_diag->metrics_cache_misses  = ctx->stat_metrics_misses;

    out_diag->peak_composite_depth  = ctx->peak_comp_depth;
    out_diag->peak_cff_subr_depth   = ctx->peak_subr_depth;
    out_diag->peak_bezier_depth     = ctx->peak_bezier_depth;
    out_diag->peak_subrow_crossings = ctx->peak_crossings;

    out_diag->atomtype_gb2312_ref_bytes = GT_ATOMTYPE_GB2312_REF_BYTES;
    out_diag->atomtype_gbk_ref_bytes    = GT_ATOMTYPE_GBK_REF_BYTES;
    return GT_FONT_OK;
}

/* --------- Accelerated Cmap Lookup (2-Way LRU + RAM Guideposts + Binary Search) --------- */
static uint32_t cmap_lookup_uncached(gt_nano_ctx_t *ctx, uint32_t unicode)
{
    uint32_t lo = 0u;
    uint32_t hi = ctx->cmap_entry_count > 0u ? ctx->cmap_entry_count - 1u : 0u;
    uint16_t g_cnt = ctx->mem.cmap_guidepost_count;

    if (ctx->cmap_entry_count == 0u) return 0u;

    /* Narrow [lo, hi] via RAM guideposts (0 Flash reads) */
    if (g_cnt > 0u) {
        uint16_t gl = 0u, gh = g_cnt;
        while (gl < gh) {
            uint16_t gm = (uint16_t)((gl + gh) >> 1);
            if (ctx->cmap_guides[gm].end_code < unicode) {
                gl = (uint16_t)(gm + 1u);
            } else {
                gh = gm;
            }
        }
        if (gl >= g_cnt) return 0u;
        hi = ctx->cmap_guides[gl].entry_idx;
        lo = (gl == 0u) ? 0u : (ctx->cmap_guides[gl - 1u].entry_idx + 1u);
        if (unicode >= ctx->cmap_guides[gl].start_code &&
            unicode <= ctx->cmap_guides[gl].end_code) {
            lo = hi;
        }
    }

    if (ctx->cmap_format == 4u) {
        uint32_t seg_count_x2;
        uint32_t end_arr, start_arr, delta_arr, range_arr;
        if (unicode > 0xFFFFu) return 0u;

        seg_count_x2 = ctx->cmap_entry_count * 2u;
        end_arr      = ctx->cmap_sub_off + 14u;
        start_arr    = end_arr + seg_count_x2 + 2u;
        delta_arr    = start_arr + seg_count_x2;
        range_arr    = delta_arr + seg_count_x2;

        while (lo < hi) {
            uint32_t mid = (lo + hi) >> 1;
            uint16_t ec = 0u;
            if (gt_nano_read_be16(ctx, end_arr + mid * 2u, &ec) != GT_FONT_OK) return 0u;
            if ((uint32_t)ec < unicode) lo = mid + 1u;
            else hi = mid;
        }

        {
            uint16_t ec = 0u, sc = 0u, id_delta = 0u, id_range_off = 0u;
            if (gt_nano_read_be16(ctx, end_arr + lo * 2u, &ec) != GT_FONT_OK) return 0u;
            if ((uint32_t)ec < unicode) return 0u;
            if (gt_nano_read_be16(ctx, start_arr + lo * 2u, &sc) != GT_FONT_OK) return 0u;
            if (unicode < (uint32_t)sc) return 0u;
            if (gt_nano_read_be16(ctx, delta_arr + lo * 2u, &id_delta) != GT_FONT_OK) return 0u;
            if (gt_nano_read_be16(ctx, range_arr + lo * 2u, &id_range_off) != GT_FONT_OK) return 0u;

            if (id_range_off == 0u) {
                return (uint32_t)((unicode + (uint32_t)id_delta) & 0xFFFFu);
            } else {
                uint32_t ro_pos  = range_arr + lo * 2u;
                uint32_t gid_pos = ro_pos + (uint32_t)id_range_off + (unicode - (uint32_t)sc) * 2u;
                uint16_t raw_gid = 0u;
                if (gt_nano_read_be16(ctx, gid_pos, &raw_gid) != GT_FONT_OK) return 0u;
                if (raw_gid == 0u) return 0u;
                return (uint32_t)(((uint32_t)raw_gid + (uint32_t)id_delta) & 0xFFFFu);
            }
        }
    } else if (ctx->cmap_format == 12u) {
        uint32_t grp_base = ctx->cmap_sub_off + 16u;
        while (lo < hi) {
            uint32_t mid = (lo + hi) >> 1;
            uint32_t ec = 0u;
            if (gt_nano_read_be32(ctx, grp_base + mid * 12u + 4u, &ec) != GT_FONT_OK) return 0u;
            if (ec < unicode) lo = mid + 1u;
            else hi = mid;
        }
        {
            uint8_t  grp[12];
            uint32_t sc, ec, start_gid;
            if (gt_nano_read_bytes(ctx, grp_base + lo * 12u, grp, 12u) != GT_FONT_OK) return 0u;
            sc        = gt_be32(grp);
            ec        = gt_be32(grp + 4);
            start_gid = gt_be32(grp + 8);
            if (unicode < sc || unicode > ec) return 0u;
            return start_gid + (unicode - sc);
        }
    }

    return 0u;
}

uint32_t gt_nano_map_codepoint(gt_nano_ctx_t *ctx, uint32_t unicode)
{
    uint32_t mask, idx0, idx1, gid;
    if (!ctx) return 0u;

    mask = (uint32_t)ctx->mem.cmap_lru_count - 1u; /* Power of 2 (16, 32, 64) */
    idx0 = ((unicode * 2654435761u) >> 16) & mask;
    idx1 = idx0 ^ 1u;

    if (ctx->cmap_lru[idx0].codepoint == unicode) {
        ctx->stat_cmap_hits++;
        return ctx->cmap_lru[idx0].gid;
    }
    if (ctx->cmap_lru[idx1].codepoint == unicode) {
        gt_cmap_lru_t tmp   = ctx->cmap_lru[idx0];
        ctx->cmap_lru[idx0] = ctx->cmap_lru[idx1];
        ctx->cmap_lru[idx1] = tmp;
        ctx->stat_cmap_hits++;
        return ctx->cmap_lru[idx0].gid;
    }

    ctx->stat_cmap_misses++;
    gid = cmap_lookup_uncached(ctx, unicode);
    if (gid >= ctx->num_glyphs) gid = 0u;

    ctx->cmap_lru[idx1]           = ctx->cmap_lru[idx0];
    ctx->cmap_lru[idx0].codepoint = unicode;
    ctx->cmap_lru[idx0].gid       = gid;
    return gid;
}

/* --------- Raw hmtx Lookup --------- */
int gt_nano_read_hmtx_raw(gt_nano_ctx_t *ctx, uint32_t gid,
                          uint16_t *out_adv, int16_t *out_lsb)
{
    uint8_t b[4];
    int rc;
    if (gid >= ctx->num_glyphs) return GT_FONT_ERR_NOT_FOUND;

    if (gid < ctx->num_hmetrics) {
        rc = gt_nano_read_bytes(ctx, ctx->tbl_hmtx_off + gid * 4u, b, 4u);
        if (rc != GT_FONT_OK) return rc;
        *out_adv = gt_be16(b);
        *out_lsb = gt_bes16(b + 2);
    } else {
        uint32_t last_hm = (uint32_t)(ctx->num_hmetrics - 1u) * 4u;
        uint32_t lsb_off = (uint32_t)ctx->num_hmetrics * 4u +
                           (gid - (uint32_t)ctx->num_hmetrics) * 2u;
        uint16_t adv = 0u, lsb_u = 0u;
        rc = gt_nano_read_be16(ctx, ctx->tbl_hmtx_off + last_hm, &adv);
        if (rc != GT_FONT_OK) return rc;
        if (lsb_off + 2u <= ctx->tbl_hmtx_len) {
            rc = gt_nano_read_be16(ctx, ctx->tbl_hmtx_off + lsb_off, &lsb_u);
            if (rc != GT_FONT_OK) return rc;
        }
        *out_adv = adv;
        *out_lsb = (int16_t)lsb_u;
    }
    return GT_FONT_OK;
}

/* --------- Line & Glyph Metrics + Unified HAL Wrappers (Zero 64-bit Div) --------- */
static int16_t scale_funit_round_px(int32_t funit, uint16_t px_size, uint16_t upm)
{
    /* |funit| <= 32768, px_size <= 2048, upm <= 16384 -> |num| + half < 6.72e7 << INT32_MAX */
    int32_t num  = funit * (int32_t)px_size;
    int32_t half = (int32_t)(upm >> 1);
    if (num >= 0) return (int16_t)((num + half) / (int32_t)upm);
    return (int16_t)(-(((-num) + half) / (int32_t)upm));
}

int gt_nano_get_line_metrics(gt_nano_ctx_t *ctx,
                             uint16_t px_size,
                             gt_line_metrics_t *out_line)
{
    if (!ctx || !out_line || px_size == 0u || px_size > GT_NANO_MAX_PX_SIZE) {
        return GT_FONT_ERR_ARG;
    }
    out_line->px_size     = px_size;
    out_line->ascender    = scale_funit_round_px(ctx->ascender_funit, px_size, ctx->units_per_em);
    out_line->descender   = scale_funit_round_px(ctx->descender_funit, px_size, ctx->units_per_em);
    out_line->line_gap    = scale_funit_round_px(ctx->line_gap_funit, px_size, ctx->units_per_em);
    out_line->line_height = (int16_t)(out_line->ascender - out_line->descender + out_line->line_gap);
    if (out_line->line_height < (int16_t)px_size) {
        out_line->line_height = (int16_t)px_size;
    }
    return GT_FONT_OK;
}

void gt_nano_fill_slot_metrics(const gt_nano_ctx_t *ctx,
                               const gt_metrics_cache_t *slot,
                               gt_glyph_metrics_t *out_metrics)
{
    uint64_t adv_num;
    int32_t  adv_fp6;
    if (!out_metrics) return;

    adv_num = (uint64_t)slot->adv_funit * (uint64_t)slot->px_size * 64ULL +
              (uint64_t)(ctx->units_per_em >> 1);
    adv_fp6 = (int32_t)gt_u64_div_u32(adv_num, (uint32_t)ctx->units_per_em);

    out_metrics->glyph_id      = slot->gid;
    out_metrics->px_size       = slot->px_size;
    out_metrics->advance_x_fp6 = adv_fp6;
    out_metrics->advance_x     = (int16_t)((adv_fp6 + 32) >> 6);
    out_metrics->bearing_x     = slot->bearing_x;
    out_metrics->bearing_y     = slot->bearing_y;
    out_metrics->bbox_w        = slot->bbox_w;
    out_metrics->bbox_h        = slot->bbox_h;
}

int gt_nano_get_gid_metrics(gt_nano_ctx_t *ctx,
                            uint32_t glyph_id,
                            uint16_t px_size,
                            gt_glyph_metrics_t *out_metrics)
{
    gt_metrics_cache_t *slot = NULL;
    int rc;

    if (!ctx || !out_metrics || px_size == 0u || px_size > GT_NANO_MAX_PX_SIZE) {
        return GT_FONT_ERR_ARG;
    }
    if (glyph_id >= ctx->num_glyphs) return GT_FONT_ERR_NOT_FOUND;

    rc = gt_nano_compute_gid_metrics_and_bbox(ctx, glyph_id, px_size, &slot);
    if (rc != GT_FONT_OK) return rc;

    gt_nano_fill_slot_metrics(ctx, slot, out_metrics);
    return GT_FONT_OK;
}

int gt_nano_get_glyph_metrics(gt_nano_ctx_t *ctx,
                              uint32_t unicode,
                              uint16_t px_size,
                              gt_glyph_metrics_t *out_metrics)
{
    uint32_t gid;
    if (!ctx || !out_metrics) return GT_FONT_ERR_ARG;
    gid = gt_nano_map_codepoint(ctx, unicode);
    if (gid == 0u && unicode != 0u) return GT_FONT_ERR_NOT_FOUND;
    return gt_nano_get_gid_metrics(ctx, gid, px_size, out_metrics);
}

int gt_nano_render_gid_stream(gt_nano_ctx_t *ctx,
                              uint32_t glyph_id,
                              uint16_t px_size,
                              gt_pixel_format_t fmt,
                              gt_scanline_cb_t line_cb,
                              void *cb_user,
                              gt_glyph_metrics_t *out_metrics)
{
    return gt_nano_rasterize_gid(ctx, glyph_id, px_size, fmt, line_cb, cb_user, out_metrics);
}

int gt_nano_render_glyph_stream(gt_nano_ctx_t *ctx,
                                uint32_t unicode,
                                uint16_t px_size,
                                gt_pixel_format_t fmt,
                                gt_scanline_cb_t line_cb,
                                void *cb_user,
                                gt_glyph_metrics_t *out_metrics)
{
    uint32_t gid;
    if (!ctx) return GT_FONT_ERR_ARG;
    gid = gt_nano_map_codepoint(ctx, unicode);
    if (gid == 0u && unicode != 0u) return GT_FONT_ERR_NOT_FOUND;
    return gt_nano_rasterize_gid(ctx, gid, px_size, fmt, line_cb, cb_user, out_metrics);
}

/* --------- HAL VTable Callbacks & Flat Buffer Helper --------- */
static int hal_get_line_metrics(void *engine_ctx, uint16_t px_size, gt_line_metrics_t *out_line)
{
    return gt_nano_get_line_metrics((gt_nano_ctx_t *)engine_ctx, px_size, out_line);
}

static uint32_t hal_map_codepoint(void *engine_ctx, uint32_t unicode)
{
    return gt_nano_map_codepoint((gt_nano_ctx_t *)engine_ctx, unicode);
}

static int hal_get_glyph_metrics(void *engine_ctx, uint32_t unicode,
                                 uint16_t px_size, gt_glyph_metrics_t *out_metrics)
{
    return gt_nano_get_glyph_metrics((gt_nano_ctx_t *)engine_ctx, unicode, px_size, out_metrics);
}

static int hal_render_glyph_stream(void *engine_ctx, uint32_t unicode, uint16_t px_size,
                                   gt_pixel_format_t fmt, gt_scanline_cb_t line_cb,
                                   void *cb_user, gt_glyph_metrics_t *out_metrics)
{
    return gt_nano_render_glyph_stream((gt_nano_ctx_t *)engine_ctx, unicode, px_size,
                                       fmt, line_cb, cb_user, out_metrics);
}

const gt_font_driver_t gt_nanotype_driver = {
    "GT-NanoType (OpenSource Zero-Malloc TTF/OTF)",
    GT_FONT_HAL_ABI_VERSION,
    hal_get_line_metrics,
    hal_map_codepoint,
    hal_get_glyph_metrics,
    hal_render_glyph_stream
};

typedef struct {
    uint8_t *dst;
    size_t   stride;
    size_t   cap;
} gt_buf_sink_user_t;

static int flat_buffer_line_cb(void *cb_user,
                               uint16_t y,
                               uint16_t x0,
                               uint16_t width,
                               gt_pixel_format_t fmt,
                               const uint8_t *packed_line)
{
    gt_buf_sink_user_t *bs = (gt_buf_sink_user_t *)cb_user;
    size_t row_off = (size_t)y * bs->stride;
    if (row_off >= bs->cap) return -1;

    if (fmt == GT_PIXEL_FMT_GRAY8) {
        if (row_off + x0 + width > bs->cap) return -1;
        memcpy(bs->dst + row_off + x0, packed_line, width);
    } else if (fmt == GT_PIXEL_FMT_GRAY4) {
        /* x0 is always a multiple of 8 (strip width 64/128/256) */
        size_t byte_off = row_off + ((size_t)x0 >> 1);
        size_t nbytes   = ((size_t)width + 1u) >> 1;
        if (byte_off + nbytes > bs->cap) return -1;
        memcpy(bs->dst + byte_off, packed_line, nbytes);
    } else if (fmt == GT_PIXEL_FMT_MONO1) {
        /* x0 is always a multiple of 8 (strip width 64/128/256) */
        size_t byte_off = row_off + ((size_t)x0 >> 3);
        size_t nbytes   = ((size_t)width + 7u) >> 3;
        if (byte_off + nbytes > bs->cap) return -1;
        memcpy(bs->dst + byte_off, packed_line, nbytes);
    }
    return 0;
}

int gt_font_render_glyph_to_buffer(const gt_font_face_t *face,
                                   uint32_t unicode,
                                   uint16_t px_size,
                                   gt_pixel_format_t fmt,
                                   uint8_t *dst_buf,
                                   size_t dst_stride,
                                   size_t dst_cap,
                                   gt_glyph_metrics_t *out_metrics)
{
    gt_glyph_metrics_t m;
    gt_buf_sink_user_t bs;
    size_t min_row_bytes;
    int rc;

    if (!face || !dst_buf) return GT_FONT_ERR_ARG;

    rc = gt_font_get_glyph_metrics(face, unicode, px_size, &m);
    if (rc != GT_FONT_OK) return rc;

    if (out_metrics) *out_metrics = m;
    if (m.bbox_w == 0u || m.bbox_h == 0u) return GT_FONT_OK;

    if (fmt == GT_PIXEL_FMT_GRAY8) min_row_bytes = m.bbox_w;
    else if (fmt == GT_PIXEL_FMT_GRAY4) min_row_bytes = ((size_t)m.bbox_w + 1u) >> 1;
    else if (fmt == GT_PIXEL_FMT_MONO1) min_row_bytes = ((size_t)m.bbox_w + 7u) >> 3;
    else return GT_FONT_ERR_ARG;

    if (dst_stride == 0u) dst_stride = min_row_bytes;
    if (dst_stride < min_row_bytes || (size_t)m.bbox_h * dst_stride > dst_cap) {
        return GT_FONT_ERR_BUFFER_SMALL;
    }

    memset(dst_buf, 0, (size_t)m.bbox_h * dst_stride);
    bs.dst    = dst_buf;
    bs.stride = dst_stride;
    bs.cap    = dst_cap;

    return gt_font_render_glyph_stream(face, unicode, px_size, fmt,
                                       flat_buffer_line_cb, &bs, out_metrics);
}
