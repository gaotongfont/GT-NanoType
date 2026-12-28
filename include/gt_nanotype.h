/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * gt_nanotype.h
 * GT-NanoType: Zero-Malloc 2~8KB Static-RAM Embedded TTF/OTF Vector Font Engine
 *
 * Supports:
 * - SFNT TrueType (`glyf` simple + nested affine composite glyphs, `loca` short/long)
 * - SFNT OpenType (`CFF ` v1 Type 2 CharStrings + CID-keyed CFF with FDArray/FDSelect)
 * - TrueType/OpenType Collections (`.ttc` / `.otc`)
 * - `cmap` Format 4 (BMP) & Format 12 (Full Unicode Plane 0..16)
 * - Non-Zero Winding 8x/4x-oversampled analytical streaming scanline rasterizer (8bpp/4bpp/1bpp)
 *   with single-pass compact 26.6 contour caching (`P4 -> P3`) & zero 64-bit soft division
 * - External SPI NOR Flash (`20x128B` O(1) MRU + associative LRU page cache) AND
 *   Zero-Page-Cache Memory-Mapped XIP Direct Mode (`cfg.xip_base` / `-DGT_NANO_XIP_ONLY`)
 * - Modular ROM/RAM cropping macros: `-DGT_NANO_DISABLE_CFF`, `-DGT_NANO_DISABLE_GLYF`, `-DGT_NANO_XIP_ONLY`
 * - Optional ROM-resident small-CJK (12~20px) Gamma contrast enhancement LUT
 *
 * Hardened for ARMv6-M (Cortex-M0/M0+) strict alignment, 0 signed-shift UB,
 * 0 float, 0 .bss, 0 C recursion, and strictly 0 heap allocations (`malloc`/`free` == 0).
 */
#ifndef GT_NANOTYPE_H
#define GT_NANOTYPE_H

#include "gt_font_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Official static workspace RAM tiers */
#define GT_NANO_WORKBUF_XIP_TINY_TTF 2048u  /* 2 KB pure-TTF XIP footprint (-DGT_NANO_DISABLE_CFF + XIP) */
#define GT_NANO_WORKBUF_TINY_TTF     3072u  /* 3 KB compact pure-TTF footprint (-DGT_NANO_DISABLE_CFF) */
#define GT_NANO_WORKBUF_MIN          4096u  /* 4 KB extreme minimum footprint (full TTF + OTF) */
#define GT_NANO_WORKBUF_RECOMMENDED  8192u  /* 8 KB golden recommended footprint */

/* Outline format detected in SFNT container */
typedef enum {
    GT_NANO_OUTLINE_NONE = 0,
    GT_NANO_OUTLINE_TTF  = 1, /* TrueType `glyf` quadratic splines */
    GT_NANO_OUTLINE_CFF  = 2  /* OpenType `CFF ` cubic Type 2 / CID CharStrings */
} gt_nano_outline_kind_t;

/* Opaque engine context residing at 8-byte aligned base of caller's `work_buf` */
typedef struct gt_nano_ctx_s gt_nano_ctx_t;

/* Initialization configuration */
typedef struct {
    uint8_t        *work_buf;               /* Caller-owned static array (8-byte aligned recommended) */
    uint32_t        work_buf_size;          /* >= 2048 (XIP pure-TTF), 3072 (SPI pure-TTF), 4096 (dual min), 8192 recommended */
    gt_io_read_fn_t read_fn;                /* Flash / FS / memory read callback (may be NULL when `xip_base != NULL`) */
    void           *io_user;                /* Opaque handle passed to `read_fn` */
    uint32_t        font_file_size;         /* Total font byte size (required when `xip_base != NULL` for bounds check) */
    uint16_t        ttc_index;              /* Face index inside .ttc/.otc (0 for .ttf/.otf) */
    uint8_t         small_cjk_gamma_enable; /* 1: apply perceptual contrast LUT for 12..20px CJK */
    uint8_t         suppress_upgrade_hint;  /* 0: emit friendly Flash size & GT-AtomType hint via `log_fn` */
    gt_log_fn_t     log_fn;                 /* Optional log callback (NULL to disable) */
    void           *log_user;               /* Opaque handle passed to `log_fn` */
    const uint8_t  *xip_base;               /* Optional: memory-mapped XIP Flash pointer (0 B page cache; NULL for SPI/FS) */
} gt_nano_config_t;

/* Honest end-to-end static RAM partition ledger (sums to `work_buf_total`) */
typedef struct {
    uint32_t work_buf_total;          /* Total bytes provided by caller (after alignment trim) */
    uint32_t alignment_pad_bytes;     /* Leading pointer alignment adjustment (0..7 B) */
    uint32_t ctx_header_bytes;        /* Engine context state & SFNT/CFF table directory */
    uint32_t io_page_cache_bytes;     /* Partition 1: SPI Flash / FS LRU Page Cache (0 B in XIP mode) */
    uint32_t table_micro_cache_bytes; /* Partition 2: Cmap guideposts + Cmap/Metrics/FDArray LRU */
    uint32_t parse_subr_stack_bytes;  /* Partition 3: Composite stack + CFF Type2 VM + Bezier stack */
    uint32_t scanline_raster_bytes;   /* Partition 4: Subrow crossings + cover row + packed line out */
    uint32_t unused_slack_bytes;      /* Remaining unallocated slack bytes */

    /* Sub-structure capacities active in this workspace */
    uint16_t io_page_size;            /* Bytes per cached Flash page (128 B, or 0 in XIP mode) */
    uint16_t io_page_count;           /* Number of associative LRU pages (0 in XIP, 6 @ 3KB, 8 @ 4KB, 20 @ 8KB) */
    uint16_t cmap_guidepost_count;    /* Coarse RAM binary-search checkpoints */
    uint16_t cmap_lru_count;          /* Codepoint -> GID micro-cache entries */
    uint16_t metrics_lru_count;       /* Scaled glyph metrics & tight bbox cache entries */
    uint16_t cff_fd_lru_count;        /* CID FontDict (`FDArray`) cache entries */
    uint16_t max_composite_depth;     /* Max nested TTF composite depth */
    uint16_t max_cff_subr_depth;      /* Max nested CFF `callsubr`/`callgsubr` depth */
    uint16_t max_bezier_depth;        /* Max iterative Bezier subdivision stack depth */
    uint16_t raster_cover_px_cap;     /* Max horizontal strip pixels per pass (tiles automatically if wider) */
    uint16_t raster_crossing_cap;     /* Total `int32_t` scanline crossings in pool */
} gt_nano_mem_layout_t;

/* Runtime I/O, cache hit-rate, peak depth & commercial Flash savings diagnostics */
typedef struct {
    gt_nano_outline_kind_t outline_kind;
    uint8_t                is_cid_cff;
    uint16_t               units_per_em;
    uint16_t               num_glyphs;
    uint16_t               cmap_format;
    uint32_t               font_file_size;

    /* Exact static workspace byte breakdown */
    gt_nano_mem_layout_t   mem;

    /* Cumulative SPI Flash / FS I/O statistics */
    uint64_t               io_read_calls;
    uint64_t               io_read_bytes;
    uint64_t               page_cache_hits;
    uint64_t               page_cache_misses;

    /* Micro-cache statistics */
    uint64_t               cmap_cache_hits;
    uint64_t               cmap_cache_misses;
    uint64_t               metrics_cache_hits;
    uint64_t               metrics_cache_misses;

    /* Peak runtime watermarks */
    uint16_t               peak_composite_depth;
    uint16_t               peak_cff_subr_depth;
    uint16_t               peak_bezier_depth;
    uint16_t               peak_subrow_crossings;

    /* Commercial GT-AtomType uncompressed Flash ROM reference (bytes) */
    uint32_t               atomtype_gb2312_ref_bytes; /* 434,790 B (~425 KB) */
    uint32_t               atomtype_gbk_ref_bytes;    /* ~1,048,576 B (~1.0 MB) */
} gt_nano_diagnostics_t;

/* Exported unified HAL driver table for GT-NanoType */
GT_FONT_API extern const gt_font_driver_t gt_nanotype_driver;

/*
 * Initialize GT-NanoType entirely inside `cfg->work_buf` (0 malloc).
 * Populates `*out_ctx` (and optionally `*out_face` for unified HAL calls).
 */
GT_FONT_API int gt_nano_init(const gt_nano_config_t *cfg,
                             gt_nano_ctx_t **out_ctx,
                             gt_font_face_t *out_face);

/* Reset cumulative I/O & cache hit/miss counters (keeps warm caches intact unless `flush_caches != 0`) */
GT_FONT_API void gt_nano_reset_stats(gt_nano_ctx_t *ctx, int flush_caches);

/* Retrieve full memory partition ledger, I/O counts, cache hit rates & peak watermarks */
GT_FONT_API int gt_nano_get_diagnostics(const gt_nano_ctx_t *ctx,
                                        gt_nano_diagnostics_t *out_diag);

/* Direct C APIs (identical to calling via `gt_font_face_t` HAL) */
GT_FONT_API int gt_nano_get_line_metrics(gt_nano_ctx_t *ctx,
                                         uint16_t px_size,
                                         gt_line_metrics_t *out_line);

GT_FONT_API uint32_t gt_nano_map_codepoint(gt_nano_ctx_t *ctx,
                                           uint32_t unicode);

GT_FONT_API int gt_nano_get_glyph_metrics(gt_nano_ctx_t *ctx,
                                          uint32_t unicode,
                                          uint16_t px_size,
                                          gt_glyph_metrics_t *out_metrics);

GT_FONT_API int gt_nano_render_glyph_stream(gt_nano_ctx_t *ctx,
                                            uint32_t unicode,
                                            uint16_t px_size,
                                            gt_pixel_format_t fmt,
                                            gt_scanline_cb_t line_cb,
                                            void *cb_user,
                                            gt_glyph_metrics_t *out_metrics);

/* Render directly by glyph ID (useful for testing all glyphs or GSUB pre-shaped GIDs) */
GT_FONT_API int gt_nano_get_gid_metrics(gt_nano_ctx_t *ctx,
                                        uint32_t glyph_id,
                                        uint16_t px_size,
                                        gt_glyph_metrics_t *out_metrics);

GT_FONT_API int gt_nano_render_gid_stream(gt_nano_ctx_t *ctx,
                                          uint32_t glyph_id,
                                          uint16_t px_size,
                                          gt_pixel_format_t fmt,
                                          gt_scanline_cb_t line_cb,
                                          void *cb_user,
                                          gt_glyph_metrics_t *out_metrics);

/* Built-in memory buffer read callback helper (`io_user` points to `gt_nano_mem_io_t`) */
typedef struct {
    const uint8_t *data;
    uint32_t       size;
} gt_nano_mem_io_t;

GT_FONT_API int gt_nano_mem_read_cb(void *io_user, uint32_t offset, void *dst, uint32_t len);

/* Human-readable error string */
GT_FONT_API const char *gt_nano_error_str(int err);

#ifdef __cplusplus
}
#endif

#endif /* GT_NANOTYPE_H */
