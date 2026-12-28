/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * gt_nanotype_internal.h
 * Internal data structures, static workspace slicer & streaming outline sink.
 * Pure C99, strictly zero dynamic memory allocation & zero 64-bit soft division.
 */
#ifndef GT_NANOTYPE_INTERNAL_H
#define GT_NANOTYPE_INTERNAL_H

#include "gt_nanotype.h"
#include <string.h>

#if defined(GT_NANO_DISABLE_CFF) && defined(GT_NANO_DISABLE_GLYF)
#error "GT-NanoType: cannot define both GT_NANO_DISABLE_CFF and GT_NANO_DISABLE_GLYF"
#endif

/* Fixed constants */
#define GT_NANO_PAGE_SIZE            128u
#define GT_NANO_PAGE_SHIFT           7u
#define GT_NANO_PAGE_MASK            0x7Fu

#define GT_NANO_CFF_MAX_OPS          48u
#define GT_NANO_CFF_MAX_SUBR_DEPTH   10u
#define GT_NANO_CFF_TRANSIENT_4K     16u
#define GT_NANO_CFF_TRANSIENT_8K     32u

#define GT_NANO_SUBROWS_GRAY         4u
#define GT_NANO_MAX_BAND_SUBROWS     16u  /* Up to 4 pixel rows x 4 subrows (or 2x8 / 16x1) per pass */
#define GT_NANO_FLAT_TOL_FP6         16   /* 0.25 px flatness in 26.6 subpixels */
#define GT_NANO_MAX_PX_SIZE          2048u

/* Commercial GT-AtomType uncompressed Flash ROM reference sizes (bytes) */
#define GT_ATOMTYPE_GB2312_REF_BYTES 434790u
#define GT_ATOMTYPE_GBK_REF_BYTES    1048576u

/*
 * Big-endian & little-endian unaligned decode/encode helpers.
 * Byte-wise `volatile` access prevents ARMv7-M compilers (`-munaligned-access`)
 * from coalescing odd-offset page-slice / contour-cache reads into unaligned
 * `LDRH`/`STRH`/`LDR`, guaranteeing 0 faults even under `SCB->CCR.UNALIGN_TRP = 1`.
 */
static inline uint16_t gt_be16(const uint8_t *p)
{
    const volatile uint8_t *vp = (const volatile uint8_t *)p;
    uint16_t b0 = vp[0];
    uint16_t b1 = vp[1];
    return (uint16_t)((b0 << 8) | b1);
}

static inline int16_t gt_bes16(const uint8_t *p)
{
    return (int16_t)gt_be16(p);
}

static inline uint32_t gt_be24(const uint8_t *p)
{
    const volatile uint8_t *vp = (const volatile uint8_t *)p;
    uint32_t b0 = vp[0];
    uint32_t b1 = vp[1];
    uint32_t b2 = vp[2];
    return (b0 << 16) | (b1 << 8) | b2;
}

static inline uint32_t gt_be32(const uint8_t *p)
{
    const volatile uint8_t *vp = (const volatile uint8_t *)p;
    uint32_t b0 = vp[0];
    uint32_t b1 = vp[1];
    uint32_t b2 = vp[2];
    uint32_t b3 = vp[3];
    return (b0 << 24) | (b1 << 16) | (b2 << 8) | b3;
}

static inline int32_t gt_bes32(const uint8_t *p)
{
    return (int32_t)gt_be32(p);
}

static inline uint16_t gt_le16(const uint8_t *p)
{
    const volatile uint8_t *vp = (const volatile uint8_t *)p;
    uint16_t b0 = vp[0];
    uint16_t b1 = vp[1];
    return (uint16_t)(b0 | (b1 << 8));
}

static inline void gt_put_le16(uint8_t *p, uint16_t v)
{
    volatile uint8_t *vp = (volatile uint8_t *)p;
    vp[0] = (uint8_t)(v & 0xFFu);
    vp[1] = (uint8_t)((v >> 8) & 0xFFu);
}

/*
 * Defined two's-complement left shift for signed 32-bit integers.
 * Eliminates ISO C99 6.5.7p4 Undefined Behavior when shifting negative numbers left.
 */
static inline int32_t gt_shl32(int32_t v, uint32_t shift)
{
    return (int32_t)((uint32_t)v << shift);
}

/* Overflow-safe 32-bit absolute value (saturates INT32_MIN without signed UB) */
static inline int32_t gt_abs32(int32_t v)
{
    if (v < 0) {
        uint32_t mag = 0u - (uint32_t)v;
        return (mag > 0x7FFFFFFFu) ? 0x7FFFFFFF : (int32_t)mag;
    }
    return v;
}

/*
 * Portable arithmetic floor right-shift by `shift` (1..30) using unsigned magnitude.
 * Avoids implementation-defined signed `>>` and avoids signed negation overflow.
 */
static inline int32_t gt_sar_floor(int32_t v, uint32_t shift)
{
    if (v >= 0) {
        return (int32_t)((uint32_t)v >> shift);
    } else {
        uint32_t mag = 0u - (uint32_t)v;
        uint32_t q   = (mag + ((1u << shift) - 1u)) >> shift;
        return (int32_t)(0u - q);
    }
}

/* Portable 64-bit arithmetic floor right-shift (`shift` in 1..32) */
static inline int32_t gt_sar64_floor(int64_t v, uint32_t shift)
{
    if (v >= 0) {
        return (int32_t)((uint64_t)v >> shift);
    } else {
        uint64_t mag = 0ULL - (uint64_t)v;
        uint64_t q   = (mag + ((1ULL << shift) - 1ULL)) >> shift;
        return (int32_t)(0u - (uint32_t)q);
    }
}

/*
 * Exact unsigned 64-by-32 division without calling libgcc `__aeabi_uldivmod` /
 * `__aeabi_ldivmod` on 32-bit ARM Cortex-M. Fast-paths 32-bit numerators inline
 * directly to single-instruction hardware `UDIV`, delegating rare >32-bit numerators
 * to a single shared helper in `gt_nanotype_core.c` (0 code bloat).
 */
uint64_t gt_nano_u64_div_u32_slow(uint64_t num, uint32_t den);

static inline uint64_t gt_u64_div_u32(uint64_t num, uint32_t den)
{
    if (den == 0u) return 0ULL;
    if ((num >> 32) == 0ULL) {
        return (uint64_t)((uint32_t)num / den);
    }
    return gt_nano_u64_div_u32_slow(num, den);
}

/* 26.6 subpixel point */
typedef struct {
    int32_t x;
    int32_t y;
} gt_pt26_6_t;

/* 16.16 fixed-point 2D affine matrix + 16.16 font-unit translation */
typedef struct {
    int32_t m00; /* 16.16 (identity = 0x10000) */
    int32_t m01; /* 16.16 */
    int32_t m10; /* 16.16 */
    int32_t m11; /* 16.16 */
    int32_t dx;  /* 16.16 design units */
    int32_t dy;  /* 16.16 design units */
} gt_affine2d_t;

/* ---------------- Partition 1: SPI Flash LRU Page Cache ---------------- */
typedef struct {
    uint32_t page_idx;   /* File offset >> 7; 0xFFFFFFFFu = invalid */
    uint32_t lru_tick;   /* Monotonic access timestamp */
    uint16_t valid_len;  /* Valid bytes in page (<= 128) */
    uint16_t _pad;
} gt_page_tag_t;         /* 12 bytes */

/* ------------- Partition 2: Table & Cmap/Metrics Micro-Cache ----------- */
typedef struct {
    uint32_t end_code;
    uint32_t start_code;
    uint32_t entry_idx;  /* Segment index (fmt 4) or group index (fmt 12) */
} gt_cmap_guide_t;       /* 12 bytes */

typedef struct {
    uint32_t codepoint;  /* 0xFFFFFFFFu = empty */
    uint32_t gid;
} gt_cmap_lru_t;         /* 8 bytes */

typedef struct {
    uint32_t gid;        /* 0xFFFFFFFFu = empty */
    uint16_t px_size;
    uint8_t  bbox_valid;
    uint8_t  _pad;
    uint32_t glyph_off;  /* Offset inside file (glyf record or CFF CharString) */
    uint32_t glyph_len;
    uint16_t adv_funit;
    int16_t  lsb_funit;
    int16_t  bearing_x;
    int16_t  bearing_y;
    uint16_t bbox_w;
    uint16_t bbox_h;
    uint32_t lru_tick;
} gt_metrics_cache_t;    /* 32 bytes */

typedef struct {
    uint32_t lsubr_data_off; /* File offset right before 1-based data (0 if none) */
    uint32_t lsubr_off_base; /* File offset of offset array */
    uint32_t lru_tick;
    int32_t  default_width_x; /* 16.16 */
    int32_t  nominal_width_x; /* 16.16 */
    uint16_t lsubr_count;
    int16_t  lsubr_bias;
    uint8_t  lsubr_off_size;
    uint8_t  fd_index;        /* 0xFF = empty */
    uint16_t _pad;
} gt_cff_fd_cache_t;     /* 28 bytes */

/* -------- Partition 3: Parse & Composite / CFF VM / Bezier Stack ------- */
typedef struct {
    uint32_t      comp_cursor; /* Current offset inside composite record */
    uint32_t      comp_end;    /* End offset of composite record */
    uint16_t      flags;       /* Flags of active component (MORE_COMPONENTS bit) */
    uint16_t      _pad;
    gt_affine2d_t parent_xfm;  /* Saved parent affine transform */
} gt_ttf_comp_frame_t;   /* 36 bytes */

typedef struct {
    uint32_t cur_off;
    uint32_t end_off;
} gt_cff_call_frame_t;   /* 8 bytes */

typedef struct {
    int32_t             op_stack[GT_NANO_CFF_MAX_OPS];           /* 192 B */
    gt_cff_call_frame_t call_stack[GT_NANO_CFF_MAX_SUBR_DEPTH];  /* 80 B  */
    int32_t            *transient;                               /* Points into Partition 3 */
    uint16_t            transient_cap;
    uint16_t            op_count;
    uint16_t            call_depth;
    uint16_t            stem_count;
    uint8_t             width_parsed;
    uint8_t             path_open;
    uint16_t            _pad;
    int32_t             cur_x_fp16;   /* 16.16 design units */
    int32_t             cur_y_fp16;   /* 16.16 design units */
    int32_t             first_x_fp16; /* 16.16 design units */
    int32_t             first_y_fp16; /* 16.16 design units */
    gt_pt26_6_t         cur_pt;       /* Cached transformed 26.6 current vertex */
    gt_pt26_6_t         first_pt;     /* Cached transformed 26.6 subpath start vertex */
} gt_cff_vm_t;

/* Iterative Bezier subdivision frame (shared by Quadratic & Cubic) */
typedef struct {
    gt_pt26_6_t p0;
    gt_pt26_6_t p1;
    gt_pt26_6_t p2;
#if !defined(GT_NANO_DISABLE_CFF)
    gt_pt26_6_t p3; /* Cubic endpoint (omitted in pure-TTF builds to save RAM) */
#endif
    uint16_t    depth;
    uint16_t    is_cubic;
} gt_bezier_frame_t;

/* -------- Partition 4: Streaming Scanline Rasterizer & Outline Sink ---- */
typedef enum {
    GT_SINK_BBOX           = 0, /* Pass 0: analytical tight curve bounding box */
    GT_SINK_SCANLINE       = 1, /* Pass 1..N: subrow scanline intersection collector */
    GT_SINK_BBOX_AND_CACHE = 2  /* Single-pass tight bbox + compact 26.6 contour cache */
} gt_sink_mode_t;

typedef struct {
    gt_sink_mode_t mode;

    /* Font design units (16.16) -> 26.6 subpixel scaling state */
    uint16_t       px_size;
    uint16_t       units_per_em;

    /* Offset applied in Pass 1 (bitmap_left * 64, bitmap_top * 64) */
    int32_t        origin_x64;
    int32_t        origin_y_top64;

    /* Pass 0 tight bounding box accumulator (26.6 font Y-up coordinates) */
    int32_t        bbox_xmin;
    int32_t        bbox_ymin;
    int32_t        bbox_xmax;
    int32_t        bbox_ymax;
    uint8_t        bbox_has_geometry;

    /* Compact 26.6 flattened contour delta cache state (staged in P4 -> relocated to P3) */
    uint8_t        cache_overflow;
    uint8_t        cache_chain_open;
    int8_t         subrow_step_shift;
    uint8_t       *cache_buf;
    uint16_t       cache_cap;
    uint16_t       cache_pos;
    uint16_t       cache_chain_hdr_pos;
    int16_t        cache_chain_ymin;
    int16_t        cache_chain_ymax;
    int16_t        cache_prev_x;
    int16_t        cache_prev_y;

    /* Pass 1 multi-subrow intersection collector (bitmap top-down 26.6 coords) */
    uint16_t       subrow_count;
    int32_t        yc[GT_NANO_MAX_BAND_SUBROWS];
    int32_t        band_y_min;
    int32_t        band_y_max;
    int32_t       *crossings_base;
    uint16_t       crossing_stride;
    uint16_t       crossing_counts[GT_NANO_MAX_BAND_SUBROWS];
    uint8_t        crossing_overflow;
} gt_outline_sink_t;

/* CFF INDEX descriptor (cached for CharStrings & GlobalSubrs) */
typedef struct {
    uint32_t count;
    uint8_t  off_size;
    uint8_t  _pad[3];
    uint32_t off_array_pos; /* File offset of first offset entry */
    uint32_t data_base_pos; /* File offset right before 1-based data (so pos = data_base_pos + off) */
    uint32_t next_pos;      /* File offset immediately following this INDEX */
} gt_cff_index_t;

/* ---------------- Main Engine Context (Offset 0 of work_buf) ----------- */
struct gt_nano_ctx_s {
    /* Configuration & callbacks */
    const uint8_t         *xip_base;
#if !defined(GT_NANO_XIP_ONLY)
    gt_io_read_fn_t        read_fn;
    void                  *io_user;
#endif
    gt_log_fn_t            log_fn;
    void                  *log_user;
    uint32_t               font_file_size;
    uint8_t                small_cjk_gamma_enable;
    uint8_t                outline_kind; /* gt_nano_outline_kind_t */
    uint8_t                is_cid_cff;
    uint8_t                loca_is_32;
    uint8_t                lsb_at_x0;    /* head.flags bit 1 (0x0002) */
    uint8_t                _pad_hdr;
#if !defined(GT_NANO_XIP_ONLY)
    uint16_t               mru_page_slot;/* O(1) MRU page shortcut (0xFFFFu = none) */
#else
    uint16_t               _pad_xip;
#endif

    /* SFNT table offsets & lengths */
    uint32_t               tbl_head_off, tbl_head_len;
    uint32_t               tbl_hhea_off, tbl_hhea_len;
    uint32_t               tbl_maxp_off, tbl_maxp_len;
    uint32_t               tbl_cmap_off, tbl_cmap_len;
    uint32_t               tbl_hmtx_off, tbl_hmtx_len;
    uint32_t               tbl_loca_off, tbl_loca_len;
    uint32_t               tbl_glyf_off, tbl_glyf_len;
    uint32_t               tbl_cff_off,  tbl_cff_len;

    /* Core typography metrics */
    uint16_t               units_per_em;
    uint16_t               num_glyphs;
    uint16_t               num_hmetrics;
    int16_t                ascender_funit;
    int16_t                descender_funit;
    int16_t                line_gap_funit;

    /* Selected Unicode cmap subtable state */
    uint16_t               cmap_format;      /* 4 or 12 */
    uint16_t               _pad_cmap;
    uint32_t               cmap_sub_off;     /* File offset of chosen subtable */
    uint32_t               cmap_sub_len;
    uint32_t               cmap_entry_count; /* segCount (fmt 4) or numGroups (fmt 12) */

#if !defined(GT_NANO_DISABLE_CFF)
    /* CFF global structures (file-absolute offsets; omitted when GT_NANO_DISABLE_CFF) */
    gt_cff_index_t         cff_charstrings;
    gt_cff_index_t         cff_gsubrs;
    gt_cff_index_t         cff_fdarray;
    int16_t                cff_gsubr_bias;
    uint16_t               _pad_cff;
    uint32_t               cff_fdselect_off;
    gt_cff_fd_cache_t      cff_noncid_fd;    /* Direct Private/LSubr info for non-CID CFF */
#endif

    /* Partition pointers inside `work_buf` */
#if !defined(GT_NANO_XIP_ONLY)
    gt_page_tag_t         *page_tags;
    uint8_t               *page_data;
#endif
    gt_cmap_guide_t       *cmap_guides;
    gt_cmap_lru_t         *cmap_lru;
    gt_metrics_cache_t    *metrics_lru;
    gt_cff_fd_cache_t     *cff_fd_lru;
    uint8_t               *p3_base;          /* Start of Partition 3 (contiguous before raster_crossings) */
    gt_ttf_comp_frame_t   *comp_stack;
    gt_cff_vm_t           *cff_vm;
    gt_bezier_frame_t     *bezier_stack;
    uint8_t               *parse_scratch;    /* 32 B staging buffer */
    int32_t               *raster_crossings; /* Start of Partition 4 (immediately follows Partition 3) */
    uint16_t              *raster_cover;
    uint8_t               *raster_line_out;

    /* Monotonic LRU clock, 1-glyph relocated P3 contour cache & exact memory ledger */
    uint32_t               lru_clock;
    uint32_t               cached_outline_gid; /* 0xFFFFFFFFu = empty */
    uint16_t               cached_outline_px;
    uint16_t               cached_outline_len;
    gt_nano_mem_layout_t   mem;

    /* Diagnostics counters */
    uint64_t               stat_io_calls;
    uint64_t               stat_io_bytes;
#if !defined(GT_NANO_XIP_ONLY)
    uint64_t               stat_page_hits;
    uint64_t               stat_page_misses;
#endif
    uint64_t               stat_cmap_hits;
    uint64_t               stat_cmap_misses;
    uint64_t               stat_metrics_hits;
    uint64_t               stat_metrics_misses;
    uint16_t               peak_comp_depth;
    uint16_t               peak_subr_depth;
    uint16_t               peak_bezier_depth;
    uint16_t               peak_crossings;
};

/* Internal cross-module functions */

/* Cached byte/block/slice reader over Partition 1 I/O Page Cache */
const uint8_t *gt_nano_peek_page(gt_nano_ctx_t *ctx,
                                 uint32_t offset,
                                 uint32_t *out_avail,
                                 uint16_t *out_slot);
int gt_nano_read_bytes(gt_nano_ctx_t *ctx, uint32_t offset, void *dst, uint32_t len);
int gt_nano_read_u8(gt_nano_ctx_t *ctx, uint32_t offset, uint8_t *out_v);
int gt_nano_read_be16(gt_nano_ctx_t *ctx, uint32_t offset, uint16_t *out_v);
int gt_nano_read_be32(gt_nano_ctx_t *ctx, uint32_t offset, uint32_t *out_v);

#if defined(GT_NANO_XIP_ONLY)
#define GT_NANO_INIT_SLOT(ctx) (0u)
#else
#define GT_NANO_INIT_SLOT(ctx) ((ctx)->mru_page_slot)
#endif

/* O(1) inline XIP / MRU page fast-path readers */
static inline int gt_nano_fast_u8(gt_nano_ctx_t *ctx, uint32_t offset, uint8_t *out_v)
{
#if defined(GT_NANO_XIP_ONLY)
    if (offset >= ctx->font_file_size) return GT_FONT_ERR_IO;
    *out_v = ctx->xip_base[offset];
    return GT_FONT_OK;
#else
    uint32_t page_idx = offset >> GT_NANO_PAGE_SHIFT;
    uint32_t in_page  = offset & GT_NANO_PAGE_MASK;
    uint16_t slot     = ctx->mru_page_slot;
    if (slot < ctx->mem.io_page_count &&
        ctx->page_tags[slot].page_idx == page_idx &&
        in_page < ctx->page_tags[slot].valid_len) {
        ctx->stat_page_hits++;
        *out_v = ctx->page_data[((uint32_t)slot << GT_NANO_PAGE_SHIFT) + in_page];
        return GT_FONT_OK;
    }
    return gt_nano_read_u8(ctx, offset, out_v);
#endif
}

static inline int gt_nano_fast_be16(gt_nano_ctx_t *ctx, uint32_t offset, uint16_t *out_v)
{
#if defined(GT_NANO_XIP_ONLY)
    if (offset > ctx->font_file_size || 2u > ctx->font_file_size - offset) {
        return GT_FONT_ERR_IO;
    }
    *out_v = gt_be16(ctx->xip_base + offset);
    return GT_FONT_OK;
#else
    uint32_t page_idx = offset >> GT_NANO_PAGE_SHIFT;
    uint32_t in_page  = offset & GT_NANO_PAGE_MASK;
    uint16_t slot     = ctx->mru_page_slot;
    if (slot < ctx->mem.io_page_count &&
        ctx->page_tags[slot].page_idx == page_idx &&
        in_page + 2u <= ctx->page_tags[slot].valid_len) {
        const uint8_t *p = ctx->page_data + ((uint32_t)slot << GT_NANO_PAGE_SHIFT) + in_page;
        ctx->stat_page_hits++;
        *out_v = gt_be16(p);
        return GT_FONT_OK;
    }
    return gt_nano_read_be16(ctx, offset, out_v);
#endif
}

/* Raw unscaled hmtx query */
int gt_nano_read_hmtx_raw(gt_nano_ctx_t *ctx, uint32_t gid,
                          uint16_t *out_adv, int16_t *out_lsb);

/* CFF initialization & glyph streaming */
int gt_nano_cff_init(gt_nano_ctx_t *ctx);
int gt_nano_cff_get_charstring_span(gt_nano_ctx_t *ctx, uint32_t gid,
                                    uint32_t *out_off, uint32_t *out_len);
int gt_nano_cff_emit_glyph(gt_nano_ctx_t *ctx, uint32_t gid,
                           uint32_t cs_off, uint32_t cs_len,
                           gt_outline_sink_t *sink);

/* TTF glyf location & glyph streaming */
int gt_nano_glyf_get_span(gt_nano_ctx_t *ctx, uint32_t gid,
                          uint32_t *out_off, uint32_t *out_len);
int gt_nano_glyf_emit_glyph(gt_nano_ctx_t *ctx, uint32_t gid,
                            uint32_t glyph_off, uint32_t glyph_len,
                            int16_t root_lsb_funit,
                            gt_outline_sink_t *sink);

/* Coordinate scaling & geometry primitives fed into sink */
gt_pt26_6_t gt_nano_transform_pt(const gt_outline_sink_t *sink,
                                 const gt_affine2d_t *xfm,
                                 int32_t fx_fp16, int32_t fy_fp16);
gt_pt26_6_t gt_nano_transform_pt_identity(const gt_outline_sink_t *sink,
                                          int32_t fx_fp16, int32_t fy_fp16);
int gt_nano_sink_line(gt_nano_ctx_t *ctx, gt_outline_sink_t *sink,
                      gt_pt26_6_t p0, gt_pt26_6_t p1);
int gt_nano_sink_quad(gt_nano_ctx_t *ctx, gt_outline_sink_t *sink,
                      gt_pt26_6_t p0, gt_pt26_6_t p1, gt_pt26_6_t p2);
int gt_nano_sink_cubic(gt_nano_ctx_t *ctx, gt_outline_sink_t *sink,
                       gt_pt26_6_t p0, gt_pt26_6_t p1,
                       gt_pt26_6_t p2, gt_pt26_6_t p3);
void gt_nano_sink_finish_cache(gt_outline_sink_t *sink);

/* Scanline rasterizer & tight bbox pass */
void gt_nano_fill_slot_metrics(const gt_nano_ctx_t *ctx,
                               const gt_metrics_cache_t *slot,
                               gt_glyph_metrics_t *out_metrics);

int gt_nano_compute_gid_metrics_and_bbox(gt_nano_ctx_t *ctx,
                                         uint32_t gid,
                                         uint16_t px_size,
                                         gt_metrics_cache_t **out_slot);

int gt_nano_rasterize_gid(gt_nano_ctx_t *ctx,
                          uint32_t gid,
                          uint16_t px_size,
                          gt_pixel_format_t fmt,
                          gt_scanline_cb_t line_cb,
                          void *cb_user,
                          gt_glyph_metrics_t *out_metrics);

#endif /* GT_NANOTYPE_INTERNAL_H */
