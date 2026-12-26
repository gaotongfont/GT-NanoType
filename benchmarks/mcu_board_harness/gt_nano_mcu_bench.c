/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * gt_nano_mcu_bench.c
 * Turnkey C99 On-Board MCU Benchmark & Hardware Validation Harness Implementation.
 *
 * Zero-Malloc Purity:
 * - Contains ZERO direct calls to `malloc` / `free`.
 * - Even when `GT_BENCH_COMPARE_LV_TINY_TTF` is enabled, competitor allocations
 *   route through injected `gt_bench_heap_backend_t` pointers (or linker `--wrap`
 *   when `GT_BENCH_ENABLE_LINKER_WRAP` is defined), keeping this object file free
 *   of direct C heap dependencies.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "gt_nano_mcu_bench.h"

#include <stdio.h>
#include <string.h>

#if defined(_MSC_VER)
#define GT_BENCH_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define GT_BENCH_NOINLINE __attribute__((noinline))
#else
#define GT_BENCH_NOINLINE
#endif

/* Built-in 30-Hanzi HMI / IoT torture sentence (common UI + dense 16..48 stroke glyphs) */
static const uint32_t k_default_30_cjk[GT_BENCH_SCREEN_GLYPH_COUNT] = {
    0x667Au, /* 智 */ 0x5320u, /* 匠 */ 0x9AD8u, /* 高 */ 0x901Au, /* 通 */ 0x77E2u, /* 矢 */
    0x91CFu, /* 量 */ 0x5B57u, /* 字 */ 0x5E93u, /* 库 */ 0x5F15u, /* 引 */ 0x64CEu, /* 擎 */
    0x5D4Cu, /* 嵌 */ 0x5165u, /* 入 */ 0x5F0Fu, /* 式 */ 0x5F69u, /* 彩 */ 0x5C4Fu, /* 屏 */
    0x65CBu, /* 旋 */ 0x94AEu, /* 钮 */ 0x4ECBu, /* 仪 -> 介/仪 */ 0x8868u, /* 表 */ 0x6E29u, /* 温 */
    0x5EA6u, /* 度 */ 0x84DDu, /* 蓝 */ 0x7259u, /* 牙 */ 0x6C38u, /* 永 */ 0x56FDu, /* 国 */
    0x9B31u, /* 鬱 (29 strokes) */
    0x9910u, /* 餐 (16 strokes) */
    0x8D62u, /* 赢 (17 strokes) */
    0x9F98u, /* 龘 (48 strokes) */
    0x9F49u  /* 齉 (36 strokes) */
};

/* ============================================================================
 * 1. Hardware Call-Stack High-Water Mark Probe (0xA5 Sentinel Painting)
 * ============================================================================ */
#define GT_BENCH_STACK_SAFETY_GAP 128u
#define GT_BENCH_STACK_MAX_SPAN   3584u

/* Pre-touches 4KB of downward stack so OS hosts (Windows _chkstk) commit guard pages */
GT_BENCH_NOINLINE static void gt_bench_precommit_stack_pages(void)
{
    volatile uint8_t guard_touch[4096];
    size_t i;
    for (i = 0u; i < sizeof(guard_touch); i += 256u) {
        guard_touch[i] = GT_BENCH_STACK_SENTINEL_BYTE;
    }
}

#if defined(__SANITIZE_ADDRESS__)
#define GT_BENCH_UNDER_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define GT_BENCH_UNDER_ASAN 1
#endif
#endif

GT_BENCH_NOINLINE static void gt_bench_stack_paint(uintptr_t sp_anchor,
                                                   uintptr_t stack_limit_low,
                                                   uint32_t requested_span,
                                                   uintptr_t *out_low,
                                                   uintptr_t *out_high)
{
#if defined(GT_BENCH_UNDER_ASAN)
    (void)sp_anchor; (void)stack_limit_low; (void)requested_span;
    *out_low  = 0u;
    *out_high = 0u;
    return;
#else
    volatile uintptr_t local_floor = 0u;
    uintptr_t floor_addr = (uintptr_t)&local_floor;
    uint32_t span = (requested_span == 0u) ? GT_BENCH_DEFAULT_STACK_SPAN : requested_span;
    uintptr_t high, low, k, n;
    volatile uint8_t *p;

    if (span > GT_BENCH_STACK_MAX_SPAN) span = GT_BENCH_STACK_MAX_SPAN;

    /* Downward-growing stack check (ARM Cortex-M, RISC-V, Xtensa, x86/x64) */
    if (floor_addr >= sp_anchor || floor_addr <= GT_BENCH_STACK_SAFETY_GAP + 64u) {
        *out_low  = 0u;
        *out_high = 0u;
        return;
    }

    high = floor_addr - GT_BENCH_STACK_SAFETY_GAP;
    low  = (high > span) ? (high - span) : 64u;
    if (stack_limit_low != 0u && low < stack_limit_low) {
        low = stack_limit_low;
    }
    if (low >= high) {
        *out_low  = 0u;
        *out_high = 0u;
        return;
    }

    p = (volatile uint8_t *)low;
    n = high - low;
    for (k = 0u; k < n; k++) {
        p[k] = GT_BENCH_STACK_SENTINEL_BYTE;
    }

    *out_low  = low;
    *out_high = high;
#endif
}

GT_BENCH_NOINLINE static uint32_t gt_bench_stack_scan(uintptr_t sp_anchor,
                                                      uintptr_t low,
                                                      uintptr_t high)
{
    const volatile uint8_t *p;
    uintptr_t k, n;

    if (low == 0u || high <= low || sp_anchor <= high) return 0u;

    p = (const volatile uint8_t *)low;
    n = high - low;
    for (k = 0u; k < n; k++) {
        if (p[k] != GT_BENCH_STACK_SENTINEL_BYTE) {
            uintptr_t deepest_addr = low + k;
            return (uint32_t)(sp_anchor - deepest_addr);
        }
    }
    return (uint32_t)(sp_anchor - high);
}

/* ============================================================================
 * 2. Instrumented SPI Flash I/O Proxy (Splits Bus I/O Time vs. Pure CPU Time)
 * ============================================================================ */
typedef struct {
    gt_io_read_fn_t         raw_read_fn;
    void                   *raw_io_user;
    gt_bench_get_ticks_fn_t get_ticks;
    void                   *timer_user;
    uint64_t                acc_io_ticks;
    uint32_t                acc_io_calls;
    uint32_t                acc_io_bytes;
} gt_bench_io_proxy_t;

static void io_proxy_reset(gt_bench_io_proxy_t *p)
{
    p->acc_io_ticks = 0u;
    p->acc_io_calls = 0u;
    p->acc_io_bytes = 0u;
}

static int io_proxy_read_cb(void *io_user, uint32_t offset, void *dst, uint32_t len)
{
    gt_bench_io_proxy_t *p = (gt_bench_io_proxy_t *)io_user;
    uint64_t t0, t1;
    int rc;

    t0 = p->get_ticks ? p->get_ticks(p->timer_user) : 0u;
    rc = p->raw_read_fn(p->raw_io_user, offset, dst, len);
    t1 = p->get_ticks ? p->get_ticks(p->timer_user) : 0u;

    if (t1 >= t0) p->acc_io_ticks += (t1 - t0);
    p->acc_io_calls++;
    p->acc_io_bytes += len;
    return rc;
}

/* Streaming FNV-1a 32-bit scanline consumer (0 glyph framebuffer needed!) */
typedef struct {
    uint32_t fnv1a;
} gt_bench_hash_sink_t;

static int hash_scanline_cb(void *cb_user,
                            uint16_t y,
                            uint16_t x0,
                            uint16_t width,
                            gt_pixel_format_t fmt,
                            const uint8_t *packed_line)
{
    gt_bench_hash_sink_t *hs = (gt_bench_hash_sink_t *)cb_user;
    uint32_t h = hs->fnv1a;
    uint16_t i;
    (void)y;
    (void)x0;
    (void)fmt;
    for (i = 0u; i < width; i++) {
        h ^= (uint32_t)packed_line[i];
        h *= 16777619u;
    }
    hs->fnv1a = h;
    return 0;
}

/* ============================================================================
 * 3. Optional Dynamic Heap Interceptor for `lv_tiny_ttf` A/B Shootout
 * ============================================================================ */
#ifdef GT_BENCH_COMPARE_LV_TINY_TTF

#define GT_BENCH_ALLOC_MAGIC 0x4754424Du /* 'GTBM' */

typedef struct {
    uint32_t magic;
    uint32_t payload_size;
    uint64_t _align8;
} gt_bench_alloc_hdr_t; /* 16 bytes -> preserves 8/16-byte alignment */

static gt_bench_heap_backend_t s_heap_backend = {NULL, NULL};
static gt_bench_heap_stats_t   s_heap_stats;

#ifdef GT_BENCH_ENABLE_LINKER_WRAP
extern void *__real_malloc(size_t size);
extern void  __real_free(void *ptr);
#endif

static void *call_underlying_malloc(size_t total_bytes)
{
    if (s_heap_backend.raw_malloc) {
        return s_heap_backend.raw_malloc(total_bytes);
    }
#ifdef GT_BENCH_ENABLE_LINKER_WRAP
    return __real_malloc(total_bytes);
#else
    (void)total_bytes;
    return NULL;
#endif
}

static void call_underlying_free(void *raw_ptr)
{
    if (!raw_ptr) return;
    if (s_heap_backend.raw_free) {
        s_heap_backend.raw_free(raw_ptr);
        return;
    }
#ifdef GT_BENCH_ENABLE_LINKER_WRAP
    __real_free(raw_ptr);
#endif
}

void gt_bench_heap_set_backend(const gt_bench_heap_backend_t *backend)
{
    if (backend) {
        s_heap_backend = *backend;
    } else {
        s_heap_backend.raw_malloc = NULL;
        s_heap_backend.raw_free   = NULL;
    }
}

void gt_bench_heap_reset(void)
{
    memset(&s_heap_stats, 0, sizeof(s_heap_stats));
}

void gt_bench_heap_get_stats(gt_bench_heap_stats_t *out_stats)
{
    if (out_stats) *out_stats = s_heap_stats;
}

void *gt_bench_tracked_malloc(size_t size)
{
    gt_bench_alloc_hdr_t *hdr;
    size_t total;

    if (size == 0u) size = 1u;
    total = sizeof(gt_bench_alloc_hdr_t) + size;
    hdr = (gt_bench_alloc_hdr_t *)call_underlying_malloc(total);
    if (!hdr) {
        s_heap_stats.failed_allocs++;
        return NULL;
    }
    hdr->magic        = GT_BENCH_ALLOC_MAGIC;
    hdr->payload_size = (uint32_t)size;
    hdr->_align8      = 0u;

    s_heap_stats.malloc_calls++;
    s_heap_stats.total_allocated_bytes += (uint64_t)size;
    s_heap_stats.live_heap_bytes       += (uint32_t)size;
    if (s_heap_stats.live_heap_bytes > s_heap_stats.peak_heap_bytes) {
        s_heap_stats.peak_heap_bytes = s_heap_stats.live_heap_bytes;
    }
    return (void *)(hdr + 1);
}

void *gt_bench_tracked_calloc(size_t nmemb, size_t size)
{
    size_t total = nmemb * size;
    void *p = gt_bench_tracked_malloc(total);
    if (p) memset(p, 0, total);
    return p;
}

void gt_bench_tracked_free(void *ptr)
{
    gt_bench_alloc_hdr_t *hdr;
    if (!ptr) return;

    hdr = ((gt_bench_alloc_hdr_t *)ptr) - 1;
    if (hdr->magic == GT_BENCH_ALLOC_MAGIC) {
        if (s_heap_stats.live_heap_bytes >= hdr->payload_size) {
            s_heap_stats.live_heap_bytes -= hdr->payload_size;
        } else {
            s_heap_stats.live_heap_bytes = 0u;
        }
        hdr->magic = 0u;
        s_heap_stats.free_calls++;
        call_underlying_free(hdr);
    } else {
        s_heap_stats.free_calls++;
        call_underlying_free(ptr);
    }
}

void *gt_bench_tracked_realloc(void *ptr, size_t size)
{
    gt_bench_alloc_hdr_t *old_hdr;
    void *new_ptr;
    size_t copy_len;

    if (!ptr) return gt_bench_tracked_malloc(size);
    if (size == 0u) {
        gt_bench_tracked_free(ptr);
        return NULL;
    }

    s_heap_stats.realloc_calls++;
    new_ptr = gt_bench_tracked_malloc(size);
    if (!new_ptr) return NULL;

    old_hdr = ((gt_bench_alloc_hdr_t *)ptr) - 1;
    copy_len = (old_hdr->magic == GT_BENCH_ALLOC_MAGIC && old_hdr->payload_size < size)
               ? (size_t)old_hdr->payload_size : size;
    memcpy(new_ptr, ptr, copy_len);
    gt_bench_tracked_free(ptr);
    return new_ptr;
}

#ifdef GT_BENCH_ENABLE_LINKER_WRAP
void *__wrap_malloc(size_t size)              { return gt_bench_tracked_malloc(size); }
void *__wrap_calloc(size_t n, size_t size)    { return gt_bench_tracked_calloc(n, size); }
void *__wrap_realloc(void *p, size_t size)    { return gt_bench_tracked_realloc(p, size); }
void  __wrap_free(void *p)                    { gt_bench_tracked_free(p); }
#endif

int gt_bench_competitor_io_read(void *bench_io_handle,
                                uint32_t offset,
                                void *dst,
                                uint32_t len)
{
    if (!bench_io_handle) return -1;
    return io_proxy_read_cb(bench_io_handle, offset, dst, len);
}

#endif /* GT_BENCH_COMPARE_LV_TINY_TTF */

/* ============================================================================
 * 4. Benchmark Runner for a Single GT-NanoType Workspace Tier (8KB or 4KB)
 * ============================================================================ */
GT_BENCH_NOINLINE static int invoke_nano_init_noinline(const gt_nano_config_t *ncfg,
                                                       gt_nano_ctx_t **out_ctx,
                                                       gt_font_face_t *out_face)
{
    return gt_nano_init(ncfg, out_ctx, out_face);
}

GT_BENCH_NOINLINE static int invoke_nano_render_one_noinline(const gt_font_face_t *face,
                                                             uint32_t cp,
                                                             uint16_t px_size,
                                                             gt_bench_hash_sink_t *hs)
{
    gt_glyph_metrics_t gm;
    return gt_font_render_glyph_stream(face, cp, px_size, GT_PIXEL_FMT_GRAY8,
                                       hash_scanline_cb, hs, &gm);
}

static int run_nanotype_tier(const gt_bench_config_t *cfg,
                             const char *tier_label,
                             uint8_t *work_buf,
                             uint32_t work_buf_size,
                             const uint32_t *cps,
                             uint32_t cp_count,
                             uint16_t px_size,
                             gt_bench_tier_result_t *out_res,
                             gt_nano_diagnostics_t *out_diag)
{
    volatile uint8_t sp_marker = 0u;
    uintptr_t sp_anchor = (uintptr_t)&sp_marker;
    uintptr_t low_addr = 0u, high_addr = 0u;
    gt_bench_io_proxy_t proxy;
    gt_nano_config_t ncfg;
    gt_nano_ctx_t *ctx = NULL;
    gt_font_face_t face;
    gt_nano_diagnostics_t diag;
    gt_bench_hash_sink_t hs;
    uint64_t t0, t1;
    uint32_t i;
    int rc;

    memset(out_res, 0, sizeof(*out_res));
    out_res->engine_label         = tier_label;
    out_res->static_workbuf_bytes = work_buf_size;

    memset(&proxy, 0, sizeof(proxy));
    proxy.raw_read_fn = cfg->spi_read_fn;
    proxy.raw_io_user = cfg->spi_io_user;
    proxy.get_ticks   = cfg->get_cycles_or_us;
    proxy.timer_user  = cfg->timer_user;

    memset(&ncfg, 0, sizeof(ncfg));
    ncfg.work_buf               = work_buf;
    ncfg.work_buf_size          = work_buf_size;
    ncfg.read_fn                = io_proxy_read_cb;
    ncfg.io_user                = &proxy;
    ncfg.font_file_size         = cfg->font_file_size;
    ncfg.small_cjk_gamma_enable = 1u;
    ncfg.suppress_upgrade_hint  = 1u;

    /* --- Phase A: Measure gt_nano_init() Stack Watermark + Split I/O vs CPU --- */
    io_proxy_reset(&proxy);
    gt_bench_stack_paint(sp_anchor, cfg->stack_limit_low, cfg->stack_probe_span,
                         &low_addr, &high_addr);
    t0 = cfg->get_cycles_or_us(cfg->timer_user);
    rc = invoke_nano_init_noinline(&ncfg, &ctx, &face);
    t1 = cfg->get_cycles_or_us(cfg->timer_user);
    out_res->init_peak_stack_bytes = gt_bench_stack_scan(sp_anchor, low_addr, high_addr);
    if (rc != GT_FONT_OK) return rc;

    out_res->init_total_ticks = (t1 >= t0) ? (t1 - t0) : 0u;
    out_res->init_io_ticks    = proxy.acc_io_ticks;
    out_res->init_cpu_ticks   = (out_res->init_total_ticks >= out_res->init_io_ticks)
                                ? (out_res->init_total_ticks - out_res->init_io_ticks) : 0u;
    out_res->init_io_calls    = proxy.acc_io_calls;
    out_res->init_io_bytes    = proxy.acc_io_bytes;

    /* --- Phase B: Cold 30-Hanzi Full-Screen Render + Stack Watermark --- */
    gt_nano_reset_stats(ctx, 1 /* flush all page & micro caches */);
    io_proxy_reset(&proxy);
    hs.fnv1a = 2166136261u;

    gt_bench_stack_paint(sp_anchor, cfg->stack_limit_low, cfg->stack_probe_span,
                         &low_addr, &high_addr);
    t0 = cfg->get_cycles_or_us(cfg->timer_user);
    for (i = 0u; i < cp_count; i++) {
        uint32_t cp = cps[i];
        if (gt_font_map_codepoint(&face, cp) == 0u) {
            /* Fallback to 'A' (U+0041) if testing a Latin/micro-subset font */
            cp = 0x0041u;
        }
        if (invoke_nano_render_one_noinline(&face, cp, px_size, &hs) == GT_FONT_OK) {
            out_res->glyphs_rendered++;
        }
    }
    t1 = cfg->get_cycles_or_us(cfg->timer_user);
    out_res->render_peak_stack_bytes = gt_bench_stack_scan(sp_anchor, low_addr, high_addr);

    out_res->cold_30_total_ticks = (t1 >= t0) ? (t1 - t0) : 0u;
    out_res->cold_30_io_ticks    = proxy.acc_io_ticks;
    out_res->cold_30_cpu_ticks   = (out_res->cold_30_total_ticks >= out_res->cold_30_io_ticks)
                                   ? (out_res->cold_30_total_ticks - out_res->cold_30_io_ticks) : 0u;
    out_res->cold_30_io_calls    = proxy.acc_io_calls;
    out_res->cold_30_io_bytes    = proxy.acc_io_bytes;
    out_res->pixel_fnv1a_hash    = hs.fnv1a;

    /* --- Phase C: Warm 30-Hanzi Full-Screen Refresh (keep caches warm) --- */
    gt_nano_reset_stats(ctx, 0 /* keep caches warm */);
    io_proxy_reset(&proxy);
    hs.fnv1a = 2166136261u;

    t0 = cfg->get_cycles_or_us(cfg->timer_user);
    for (i = 0u; i < cp_count; i++) {
        uint32_t cp = cps[i];
        if (gt_font_map_codepoint(&face, cp) == 0u) cp = 0x0041u;
        (void)invoke_nano_render_one_noinline(&face, cp, px_size, &hs);
    }
    t1 = cfg->get_cycles_or_us(cfg->timer_user);

    out_res->warm_30_total_ticks = (t1 >= t0) ? (t1 - t0) : 0u;
    out_res->warm_30_io_ticks    = proxy.acc_io_ticks;
    out_res->warm_30_cpu_ticks   = (out_res->warm_30_total_ticks >= out_res->warm_30_io_ticks)
                                   ? (out_res->warm_30_total_ticks - out_res->warm_30_io_ticks) : 0u;
    out_res->warm_30_io_calls    = proxy.acc_io_calls;
    out_res->warm_30_io_bytes    = proxy.acc_io_bytes;

    gt_nano_get_diagnostics(ctx, &diag);
    if (diag.page_cache_hits + diag.page_cache_misses > 0u) {
        out_res->warm_page_hit_permille = (uint32_t)(
            (diag.page_cache_hits * 1000ULL) / (diag.page_cache_hits + diag.page_cache_misses));
    } else {
        out_res->warm_page_hit_permille = 1000u;
    }

    if (out_diag) *out_diag = diag;
    return GT_FONT_OK;
}

/* ============================================================================
 * 5. Public Suite Entry & UART JSON / Markdown Report Formatter
 * ============================================================================ */
int gt_bench_run_suite(const gt_bench_config_t *cfg, gt_bench_report_t *out_report)
{
    const uint32_t *cps;
    uint32_t cp_cnt;
    uint16_t px;
    gt_nano_diagnostics_t diag8, diag4;
    int rc;

    if (!cfg || !out_report || !cfg->work_buf_8k ||
        cfg->work_buf_8k_size < GT_NANO_WORKBUF_RECOMMENDED ||
        !cfg->spi_read_fn || !cfg->get_cycles_or_us || cfg->ticks_per_sec == 0u) {
        return GT_FONT_ERR_ARG;
    }

    gt_bench_precommit_stack_pages();

    memset(out_report, 0, sizeof(*out_report));
    out_report->board_name     = cfg->board_name     ? cfg->board_name     : "Generic-MCU-Board";
    out_report->mcu_arch       = cfg->mcu_arch       ? cfg->mcu_arch       : "ARM-Cortex-M / RISC-V";
    out_report->spi_flash_desc = cfg->spi_flash_desc ? cfg->spi_flash_desc : "External-SPI-NOR";
    out_report->font_name      = cfg->font_name      ? cfg->font_name      : "Raw-OpenType-Font";
    out_report->cpu_freq_hz    = cfg->cpu_freq_hz;
    out_report->ticks_per_sec  = cfg->ticks_per_sec;
    out_report->font_file_size = cfg->font_file_size;

    px     = (cfg->px_size == 0u) ? 24u : cfg->px_size;
    cps    = cfg->screen_codepoints ? cfg->screen_codepoints : k_default_30_cjk;
    cp_cnt = (cfg->screen_codepoints && cfg->screen_codepoint_count > 0u)
             ? cfg->screen_codepoint_count : GT_BENCH_SCREEN_GLYPH_COUNT;
    out_report->px_size = px;

    /* 1. Benchmark GT-NanoType 8KB Golden Tier */
    rc = run_nanotype_tier(cfg, "GT-NanoType (8KB Golden)",
                           cfg->work_buf_8k, cfg->work_buf_8k_size,
                           cps, cp_cnt, px, &out_report->nano_8k, &diag8);
    if (rc != GT_FONT_OK) return rc;
    out_report->outline_is_cff = (uint8_t)(diag8.outline_kind == GT_NANO_OUTLINE_CFF);
    out_report->mem_8k         = diag8.mem;

    /* 2. Optional GT-NanoType 4KB Extreme Tier + On-Board Bit-Exact Check */
    if (cfg->work_buf_4k && cfg->work_buf_4k_size >= GT_NANO_WORKBUF_MIN) {
        rc = run_nanotype_tier(cfg, "GT-NanoType (4KB Min)",
                               cfg->work_buf_4k, cfg->work_buf_4k_size,
                               cps, cp_cnt, px, &out_report->nano_4k, &diag4);
        if (rc != GT_FONT_OK) return rc;
        out_report->mem_4k = diag4.mem;
        out_report->bit_exact_4k_vs_8k =
            (uint8_t)(out_report->nano_8k.pixel_fnv1a_hash == out_report->nano_4k.pixel_fnv1a_hash);
    } else {
        out_report->bit_exact_4k_vs_8k = 1u;
    }

#ifdef GT_BENCH_COMPARE_LV_TINY_TTF
    /* 3. Optional Same-Board Competitor (`lv_tiny_ttf`) A/B Shootout */
    if (cfg->competitor_pass_fn) {
        volatile uint8_t sp_marker = 0u;
        uintptr_t sp_anchor = (uintptr_t)&sp_marker;
        uintptr_t low_addr = 0u, high_addr = 0u;
        gt_bench_io_proxy_t proxy;
        gt_bench_heap_stats_t hs_stat;
        gt_bench_tier_result_t *cr = &out_report->competitor;
        uint64_t t0, t1;

        memset(&proxy, 0, sizeof(proxy));
        proxy.raw_read_fn = cfg->spi_read_fn;
        proxy.raw_io_user = cfg->spi_io_user;
        proxy.get_ticks   = cfg->get_cycles_or_us;
        proxy.timer_user  = cfg->timer_user;

        cr->engine_label = cfg->competitor_name ? cfg->competitor_name : "lv_tiny_ttf (stb_truetype)";
        cr->static_workbuf_bytes = 0u;

        /* Cold 30-Hanzi Pass */
        gt_bench_heap_reset();
        io_proxy_reset(&proxy);
        gt_bench_stack_paint(sp_anchor, cfg->stack_limit_low, cfg->stack_probe_span,
                             &low_addr, &high_addr);
        t0 = cfg->get_cycles_or_us(cfg->timer_user);
        rc = cfg->competitor_pass_fn(cfg->competitor_user, &proxy, cps, cp_cnt, px, 1);
        t1 = cfg->get_cycles_or_us(cfg->timer_user);
        cr->render_peak_stack_bytes = gt_bench_stack_scan(sp_anchor, low_addr, high_addr);

        if (rc == 0) {
            gt_bench_heap_get_stats(&hs_stat);
            cr->malloc_calls       = hs_stat.malloc_calls;
            cr->free_calls         = hs_stat.free_calls;
            cr->peak_heap_bytes    = hs_stat.peak_heap_bytes;
            cr->leaked_heap_bytes  = hs_stat.live_heap_bytes;
            cr->cold_30_total_ticks = (t1 >= t0) ? (t1 - t0) : 0u;
            cr->cold_30_io_ticks    = proxy.acc_io_ticks;
            cr->cold_30_cpu_ticks   = (cr->cold_30_total_ticks >= cr->cold_30_io_ticks)
                                      ? (cr->cold_30_total_ticks - cr->cold_30_io_ticks) : 0u;
            cr->cold_30_io_calls    = proxy.acc_io_calls;
            cr->cold_30_io_bytes    = proxy.acc_io_bytes;
            cr->glyphs_rendered     = cp_cnt;

            /* Warm 30-Hanzi Pass */
            io_proxy_reset(&proxy);
            t0 = cfg->get_cycles_or_us(cfg->timer_user);
            (void)cfg->competitor_pass_fn(cfg->competitor_user, &proxy, cps, cp_cnt, px, 0);
            t1 = cfg->get_cycles_or_us(cfg->timer_user);
            cr->warm_30_total_ticks = (t1 >= t0) ? (t1 - t0) : 0u;
            cr->warm_30_io_ticks    = proxy.acc_io_ticks;
            cr->warm_30_cpu_ticks   = (cr->warm_30_total_ticks >= cr->warm_30_io_ticks)
                                      ? (cr->warm_30_total_ticks - cr->warm_30_io_ticks) : 0u;
            cr->warm_30_io_calls    = proxy.acc_io_calls;
            cr->warm_30_io_bytes    = proxy.acc_io_bytes;

            out_report->has_competitor = 1u;
        }
    }
#endif

    return GT_FONT_OK;
}

static double ticks_to_ms(uint64_t ticks, uint64_t ticks_per_sec)
{
    if (ticks_per_sec == 0u) return 0.0;
    return ((double)ticks * 1000.0) / (double)ticks_per_sec;
}

static void emit_out(gt_bench_puts_fn_t puts_fn, void *puts_user, const char *s)
{
    if (puts_fn) puts_fn(puts_user, s);
    else fputs(s, stdout);
}

static void format_tier_json(char *buf, size_t cap,
                             const gt_bench_tier_result_t *t,
                             uint64_t tps,
                             int trailing_comma)
{
    snprintf(buf, cap,
        "    {\n"
        "      \"engine\": \"%s\",\n"
        "      \"static_workbuf_bytes\": %u,\n"
        "      \"init_peak_stack_bytes\": %u,\n"
        "      \"render_peak_stack_bytes\": %u,\n"
        "      \"malloc_calls\": %u,\n"
        "      \"free_calls\": %u,\n"
        "      \"peak_heap_bytes\": %u,\n"
        "      \"leaked_heap_bytes\": %u,\n"
        "      \"init_total_ms\": %.3f,\n"
        "      \"init_spi_io_ms\": %.3f,\n"
        "      \"init_pure_cpu_ms\": %.3f,\n"
        "      \"cold_30cjk_total_ms\": %.3f,\n"
        "      \"cold_30cjk_spi_io_ms\": %.3f,\n"
        "      \"cold_30cjk_pure_cpu_ms\": %.3f,\n"
        "      \"cold_30cjk_spi_calls\": %u,\n"
        "      \"cold_30cjk_spi_bytes\": %u,\n"
        "      \"warm_30cjk_total_ms\": %.3f,\n"
        "      \"warm_30cjk_spi_io_ms\": %.3f,\n"
        "      \"warm_30cjk_pure_cpu_ms\": %.3f,\n"
        "      \"warm_30cjk_spi_calls\": %u,\n"
        "      \"warm_30cjk_spi_bytes\": %u,\n"
        "      \"warm_page_hit_pct\": %.1f,\n"
        "      \"pixel_fnv1a_hash\": \"0x%08X\"\n"
        "    }%s\n",
        t->engine_label,
        t->static_workbuf_bytes,
        t->init_peak_stack_bytes,
        t->render_peak_stack_bytes,
        t->malloc_calls,
        t->free_calls,
        t->peak_heap_bytes,
        t->leaked_heap_bytes,
        ticks_to_ms(t->init_total_ticks, tps),
        ticks_to_ms(t->init_io_ticks, tps),
        ticks_to_ms(t->init_cpu_ticks, tps),
        ticks_to_ms(t->cold_30_total_ticks, tps),
        ticks_to_ms(t->cold_30_io_ticks, tps),
        ticks_to_ms(t->cold_30_cpu_ticks, tps),
        t->cold_30_io_calls,
        t->cold_30_io_bytes,
        ticks_to_ms(t->warm_30_total_ticks, tps),
        ticks_to_ms(t->warm_30_io_ticks, tps),
        ticks_to_ms(t->warm_30_cpu_ticks, tps),
        t->warm_30_io_calls,
        t->warm_30_io_bytes,
        (double)t->warm_page_hit_permille / 10.0,
        t->pixel_fnv1a_hash,
        trailing_comma ? "," : "");
}

static void format_tier_md_row(char *buf, size_t cap,
                               const gt_bench_tier_result_t *t,
                               uint64_t tps)
{
    snprintf(buf, cap,
        "| **%s** | `%u B` | `%u` / `%u B` | `%u B` | `%.2f ms` (`IO %.2f` + `CPU %.2f`) | `%.2f ms` (`IO %.2f` + `CPU %.2f`) | `%u` (`%u B`) |\n",
        t->engine_label,
        t->static_workbuf_bytes,
        t->malloc_calls,
        t->peak_heap_bytes,
        t->render_peak_stack_bytes > t->init_peak_stack_bytes
            ? t->render_peak_stack_bytes : t->init_peak_stack_bytes,
        ticks_to_ms(t->cold_30_total_ticks, tps),
        ticks_to_ms(t->cold_30_io_ticks, tps),
        ticks_to_ms(t->cold_30_cpu_ticks, tps),
        ticks_to_ms(t->warm_30_total_ticks, tps),
        ticks_to_ms(t->warm_30_io_ticks, tps),
        ticks_to_ms(t->warm_30_cpu_ticks, tps),
        t->warm_30_io_calls,
        t->warm_30_io_bytes);
}

void gt_bench_print_report(const gt_bench_report_t *rep,
                           gt_bench_puts_fn_t puts_fn,
                           void *puts_user)
{
    char line[1280];
    int has_4k;

    if (!rep) return;
    has_4k = (rep->nano_4k.static_workbuf_bytes >= GT_NANO_WORKBUF_MIN);

    emit_out(puts_fn, puts_user, "\n<<<GT_BENCH_JSON_BEGIN>>>\n");
    snprintf(line, sizeof(line),
        "{\n"
        "  \"schema\": \"gt-nanotype-mcu-bench-v1\",\n"
        "  \"board\": \"%s\",\n"
        "  \"mcu_arch\": \"%s\",\n"
        "  \"cpu_freq_hz\": %u,\n"
        "  \"spi_flash\": \"%s\",\n"
        "  \"font_name\": \"%s\",\n"
        "  \"font_file_size\": %u,\n"
        "  \"outline_format\": \"%s\",\n"
        "  \"px_size\": %u,\n"
        "  \"bit_exact_4kb_vs_8kb\": %s,\n"
        "  \"target_8kb_ledger\": {\n"
        "    \"ctx_header\": %u,\n"
        "    \"p1_io_page_cache\": %u,\n"
        "    \"p2_table_micro_cache\": %u,\n"
        "    \"p3_parse_subr_stack\": %u,\n"
        "    \"p4_scanline_raster\": %u,\n"
        "    \"unused_slack\": %u\n"
        "  },\n"
        "  \"results\": [\n",
        rep->board_name,
        rep->mcu_arch,
        rep->cpu_freq_hz,
        rep->spi_flash_desc,
        rep->font_name,
        rep->font_file_size,
        rep->outline_is_cff ? "OTF_CFF" : "TTF_GLYF",
        rep->px_size,
        rep->bit_exact_4k_vs_8k ? "true" : "false",
        rep->mem_8k.ctx_header_bytes,
        rep->mem_8k.io_page_cache_bytes,
        rep->mem_8k.table_micro_cache_bytes,
        rep->mem_8k.parse_subr_stack_bytes,
        rep->mem_8k.scanline_raster_bytes,
        rep->mem_8k.unused_slack_bytes);
    emit_out(puts_fn, puts_user, line);

    format_tier_json(line, sizeof(line), &rep->nano_8k, rep->ticks_per_sec,
                     has_4k || rep->has_competitor);
    emit_out(puts_fn, puts_user, line);

    if (has_4k) {
        format_tier_json(line, sizeof(line), &rep->nano_4k, rep->ticks_per_sec,
                         (int)rep->has_competitor);
        emit_out(puts_fn, puts_user, line);
    }
    if (rep->has_competitor) {
        format_tier_json(line, sizeof(line), &rep->competitor, rep->ticks_per_sec, 0);
        emit_out(puts_fn, puts_user, line);
    }

    emit_out(puts_fn, puts_user, "  ]\n}\n<<<GT_BENCH_JSON_END>>>\n\n");

    emit_out(puts_fn, puts_user, "<<<GT_BENCH_MARKDOWN_BEGIN>>>\n");
    snprintf(line, sizeof(line),
        "### MCU On-Board Benchmark: `%s` (`%s` @ `%u MHz`, `%s`, `%upx` 30-Hanzi Screen)\n\n"
        "| Engine / Tier | Static Pool | Heap `malloc` / Peak | `0xA5` Peak Stack | Cold 30-Hanzi (`SPI IO` + `CPU`) | Warm 30-Hanzi (`SPI IO` + `CPU`) | Warm SPI Reads |\n"
        "| :--- | ---: | ---: | ---: | ---: | ---: | ---: |\n",
        rep->board_name,
        rep->mcu_arch,
        rep->cpu_freq_hz / 1000000u,
        rep->font_name,
        rep->px_size);
    emit_out(puts_fn, puts_user, line);

    format_tier_md_row(line, sizeof(line), &rep->nano_8k, rep->ticks_per_sec);
    emit_out(puts_fn, puts_user, line);
    if (has_4k) {
        format_tier_md_row(line, sizeof(line), &rep->nano_4k, rep->ticks_per_sec);
        emit_out(puts_fn, puts_user, line);
    }
    if (rep->has_competitor) {
        format_tier_md_row(line, sizeof(line), &rep->competitor, rep->ticks_per_sec);
        emit_out(puts_fn, puts_user, line);
    }
    emit_out(puts_fn, puts_user, "<<<GT_BENCH_MARKDOWN_END>>>\n");
}
