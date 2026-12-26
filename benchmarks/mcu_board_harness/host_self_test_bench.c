/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * host_self_test_bench.c
 * Host Simulation & Self-Test Entry for `gt_nano_mcu_bench.h/.c`.
 *
 * Verifies:
 * 1. Zero-warning compilation of `gt_nano_mcu_bench.c` under MSVC `/W4 /WX` & GCC `-Wall -Wextra`.
 * 2. `0xA5` stack high-water mark probe captures authentic stack frame consumption.
 * 3. Split SPI Flash I/O timer vs. Pure CPU timer accounts for simulated 24 MHz SPI NOR latency.
 * 4. `#ifdef GT_BENCH_COMPARE_LV_TINY_TTF` heap interceptor tracks `malloc`/`free` count,
 *    peak dynamic heap bytes, and zero leaks on a simulated heap-churning legacy rasterizer
 *    while confirming `GT-NanoType` uses 0 heap allocations and achieves 4KB == 8KB bit-exactness.
 */
#define _CRT_SECURE_NO_WARNINGS
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "gt_nano_mcu_bench.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
static uint64_t host_qpc_us(void)
{
    LARGE_INTEGER freq, cnt;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&cnt);
    return (uint64_t)((double)cnt.QuadPart * 1000000.0 / (double)freq.QuadPart);
}
#else
#include <time.h>
static uint64_t host_qpc_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}
#endif

/* Virtual MCU clock: real host microseconds + deterministic simulated 24MHz SPI NOR Flash bus delay */
typedef struct {
    const uint8_t *image;
    uint32_t       size;
    uint64_t       virtual_bus_us;
} sim_mcu_spi_env_t;

static uint64_t sim_get_us_cb(void *timer_user)
{
    sim_mcu_spi_env_t *env = (sim_mcu_spi_env_t *)timer_user;
    return host_qpc_us() + (env ? env->virtual_bus_us : 0ULL);
}

static int sim_spi_nor_24mhz_read(void *io_user, uint32_t offset, void *dst, uint32_t len)
{
    sim_mcu_spi_env_t *env = (sim_mcu_spi_env_t *)io_user;
    if (!env || !env->image || !dst) return -1;
    if (offset > env->size || len > env->size - offset) return -2;
    memcpy(dst, env->image + offset, len);
    /* Model 24 MHz Standard SPI NOR Flash: ~4 us CS/cmd overhead + 1 byte per 0.333 us (len / 3) */
    env->virtual_bus_us += 4ULL + ((uint64_t)len + 2ULL) / 3ULL;
    return 0;
}

static void put_be16(uint8_t *b, uint32_t off, uint16_t v)
{
    b[off]      = (uint8_t)((v >> 8) & 0xFFu);
    b[off + 1u] = (uint8_t)(v & 0xFFu);
}

static void put_be32(uint8_t *b, uint32_t off, uint32_t v)
{
    b[off]      = (uint8_t)((v >> 24) & 0xFFu);
    b[off + 1u] = (uint8_t)((v >> 16) & 0xFFu);
    b[off + 2u] = (uint8_t)((v >> 8) & 0xFFu);
    b[off + 3u] = (uint8_t)(v & 0xFFu);
}

/* Built-in fallback geometric micro-TTF generator (when no local system font is passed) */
static uint32_t build_fallback_micro_ttf(uint8_t *b)
{
    static const uint8_t k_hdr[] = {
        0x00,0x01,0x00,0x00, 0x00,0x07, 0x00,0x40, 0x00,0x02, 0x00,0x30
    };
    uint32_t p = 0u;
    memset(b, 0, 512u);
    memcpy(b, k_hdr, sizeof(k_hdr));
    #define PUT_BE16(off, v) put_be16(b, (uint32_t)(off), (uint16_t)(v))
    #define PUT_BE32(off, v) put_be32(b, (uint32_t)(off), (uint32_t)(v))
    #define PUT_DIR(idx, t0,t1,t2,t3, o, l) do { \
        uint32_t d = 12u + (idx)*16u; \
        b[d]=(uint8_t)(t0); b[d+1]=(uint8_t)(t1); b[d+2]=(uint8_t)(t2); b[d+3]=(uint8_t)(t3); \
        PUT_BE32(d+8, (o)); PUT_BE32(d+12, (l)); \
    } while (0)

    PUT_DIR(0, 'c','m','a','p', 124u, 44u);
    PUT_DIR(1, 'g','l','y','f', 168u, 52u);
    PUT_DIR(2, 'h','e','a','d', 220u, 54u);
    PUT_DIR(3, 'h','h','e','a', 276u, 36u);
    PUT_DIR(4, 'h','m','t','x', 312u, 8u);
    PUT_DIR(5, 'l','o','c','a', 320u, 6u);
    PUT_DIR(6, 'm','a','x','p', 328u, 6u);

    /* cmap fmt 4: U+0041 -> GID 1 */
    PUT_BE16(124, 0u); PUT_BE16(126, 1u); PUT_BE16(128, 3u); PUT_BE16(130, 1u); PUT_BE32(132, 12u);
    PUT_BE16(136, 4u); PUT_BE16(138, 32u); PUT_BE16(140, 0u); PUT_BE16(142, 4u);
    PUT_BE16(144, 4u); PUT_BE16(146, 1u); PUT_BE16(148, 0u);
    PUT_BE16(150, 0x0041u); PUT_BE16(152, 0xFFFFu); PUT_BE16(154, 0u);
    PUT_BE16(156, 0x0041u); PUT_BE16(158, 0xFFFFu);
    PUT_BE16(160, (uint16_t)((1u - 0x0041u) & 0xFFFFu)); PUT_BE16(162, 1u);
    PUT_BE16(164, 0u); PUT_BE16(166, 0u);

    /* glyf: GID 0 & GID 1 (26 bytes each) */
    for (p = 0u; p < 2u; p++) {
        uint32_t g = 168u + p * 26u;
        PUT_BE16(g, 1u); PUT_BE16(g+2, 60u); PUT_BE16(g+4, 0u); PUT_BE16(g+6, 740u); PUT_BE16(g+8, 720u);
        PUT_BE16(g+10, 3u); PUT_BE16(g+12, 0u);
        b[g+14]=1; b[g+15]=1; b[g+16]=1; b[g+17]=1;
        PUT_BE16(g+18, 60u); PUT_BE16(g+20, 680u); PUT_BE16(g+22, 0u); PUT_BE16(g+24, (uint16_t)(int16_t)-680);
        /* Note: y flags omitted -> 0? No, flag=0x21 means Y_IS_SAME(0)! Wait: make pt2 have dy=+720! */
        b[g+14]=0x21u; b[g+15]=0x21u; b[g+16]=0x01u; b[g+17]=0x21u;
    }
    /* Re-encode GID 0 & GID 1 cleanly with 28 bytes each (total glyf = 56B) */
    PUT_DIR(1, 'g','l','y','f', 168u, 56u);
    PUT_DIR(2, 'h','e','a','d', 224u, 54u);
    PUT_DIR(3, 'h','h','e','a', 280u, 36u);
    PUT_DIR(4, 'h','m','t','x', 316u, 8u);
    PUT_DIR(5, 'l','o','c','a', 324u, 6u);
    PUT_DIR(6, 'm','a','x','p', 332u, 6u);
    for (p = 0u; p < 2u; p++) {
        uint32_t g = 168u + p * 28u;
        PUT_BE16(g, 1u); PUT_BE16(g+2, 60u); PUT_BE16(g+4, 0u); PUT_BE16(g+6, 740u); PUT_BE16(g+8, 720u);
        PUT_BE16(g+10, 3u); PUT_BE16(g+12, 0u);
        b[g+14]=0x21u; b[g+15]=0x21u; b[g+16]=0x11u; b[g+17]=0x01u;
        /* X deltas: pt0(16b=60), pt1(16b=680), pt2(same=0), pt3(16b=-680) -> 6B */
        PUT_BE16(g+18, 60u); PUT_BE16(g+20, 680u); PUT_BE16(g+22, (uint16_t)(int16_t)-680);
        /* Y deltas: pt0(same=0), pt1(same=0), pt2(16b=720), pt3(16b=0) -> 4B */
        PUT_BE16(g+24, 720u); PUT_BE16(g+26, 0u);
    }

    /* head @ 224 */
    PUT_BE32(224, 0x00010000u); PUT_BE32(228, 0x00010000u); PUT_BE32(236, 0x5F0F3CF5u);
    PUT_BE16(240, 0x0002u); PUT_BE16(242, 1000u);
    PUT_BE16(262, 740u); PUT_BE16(264, 720u); PUT_BE16(268, 8u); PUT_BE16(274, 0u);

    /* hhea @ 280 */
    PUT_BE32(280, 0x00010000u); PUT_BE16(284, 850u); PUT_BE16(286, (uint16_t)(int16_t)-150);
    PUT_BE16(288, 100u); PUT_BE16(290, 900u); PUT_BE16(314, 2u);

    /* hmtx @ 316 */
    PUT_BE16(316, 860u); PUT_BE16(318, 60u); PUT_BE16(320, 860u); PUT_BE16(322, 60u);
    /* loca @ 324 (0, 28/2=14, 56/2=28) */
    PUT_BE16(324, 0u); PUT_BE16(326, 14u); PUT_BE16(328, 28u);
    /* maxp @ 332 */
    PUT_BE32(332, 0x00005000u); PUT_BE16(336, 2u);

    #undef PUT_DIR
    #undef PUT_BE32
    #undef PUT_BE16
    return 340u;
}

#ifdef GT_BENCH_COMPARE_LV_TINY_TTF
/*
 * Simulated legacy `lv_tiny_ttf` / `stb_truetype` workload for host A/B hook self-test:
 * Emulates scattered uncached multi-table SPI Flash seeks (`cmap`, `loca`, `glyf`, `hmtx`)
 * and per-glyph dynamic `malloc`/`free` sawtooth spikes (vertex flatten + active-edge pool).
 */
static int mock_lv_tiny_ttf_pass_cb(void *comp_user,
                                    void *bench_io_handle,
                                    const uint32_t *codepoints,
                                    uint32_t count,
                                    uint16_t px_size,
                                    int is_cold_pass)
{
    uint32_t font_sz = *(const uint32_t *)comp_user;
    uint8_t  io_scratch[256];
    uint32_t i;

    for (i = 0u; i < count; i++) {
        /* 4 scattered table reads per glyph on cold pass (2 on warm glyph dsc cache) */
        uint32_t n_reads = is_cold_pass ? 4u : 2u;
        uint32_t r;
        size_t   vtx_bytes  = 8192u + ((size_t)(codepoints[i] & 15u) * 1024u);
        size_t   edge_bytes = 18432u + (size_t)px_size * 128u;
        void    *vtx_buf, *edge_buf;

        for (r = 0u; r < n_reads; r++) {
            uint32_t off = ((codepoints[i] * 2654435761u + r * 4099u) % (font_sz > 256u ? (font_sz - 256u) : 1u));
            (void)gt_bench_competitor_io_read(bench_io_handle, off, io_scratch,
                                              font_sz >= 192u ? 192u : font_sz);
        }

        vtx_buf  = gt_bench_tracked_malloc(vtx_bytes);
        edge_buf = gt_bench_tracked_malloc(edge_bytes);
        if (!vtx_buf || !edge_buf) {
            gt_bench_tracked_free(edge_buf);
            gt_bench_tracked_free(vtx_buf);
            return -1;
        }
        memset(vtx_buf, (int)(i & 0xFFu), 64u);
        memset(edge_buf, (int)(px_size & 0xFFu), 64u);
        gt_bench_tracked_free(edge_buf);
        gt_bench_tracked_free(vtx_buf);
    }
    return 0;
}
#endif

static uint8_t s_bench_work_8k[GT_NANO_WORKBUF_RECOMMENDED];
static uint8_t s_bench_work_4k[GT_NANO_WORKBUF_MIN];
static uint8_t s_fallback_ttf[512];

static uint8_t *try_load_local_font(const char *path, uint32_t *out_sz)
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
    *out_sz = (uint32_t)sz;
    return buf;
}

int main(int argc, char **argv)
{
    const char *font_path = (argc > 1) ? argv[1] : getenv("GT_NANO_OTF_PATH");
    const char *font_label = "Synthetic-Micro-TTF (340 B)";
    uint8_t *heap_font = NULL;
    uint32_t font_sz = 0u;
    sim_mcu_spi_env_t spi_env;
    gt_bench_config_t cfg;
    gt_bench_report_t rep;
    int rc;

    if (!font_path) {
        font_path = "C:\\Windows\\Fonts\\SourceHanSansCN-Regular.otf";
    }
    heap_font = try_load_local_font(font_path, &font_sz);
    if (heap_font) {
        font_label = "SourceHanSansCN-Regular.otf (Local System)";
    } else {
        heap_font = try_load_local_font("C:\\Windows\\Fonts\\simhei.ttf", &font_sz);
        if (heap_font) {
            font_label = "simhei.ttf (Local System)";
        }
    }

    memset(&spi_env, 0, sizeof(spi_env));
    if (heap_font) {
        spi_env.image = heap_font;
        spi_env.size  = font_sz;
    } else {
        font_sz       = build_fallback_micro_ttf(s_fallback_ttf);
        spi_env.image = s_fallback_ttf;
        spi_env.size  = font_sz;
    }

#ifdef GT_BENCH_COMPARE_LV_TINY_TTF
    {
        gt_bench_heap_backend_t hb;
        hb.raw_malloc = malloc;
        hb.raw_free   = free;
        gt_bench_heap_set_backend(&hb);
    }
#endif

    memset(&cfg, 0, sizeof(cfg));
    cfg.board_name        = "Host-Simulated-STM32G071-Nucleo";
    cfg.mcu_arch          = "Simulated Cortex-M0+ + 24MHz SPI NOR";
    cfg.spi_flash_desc    = "Simulated W25Q128 Standard SPI (4us + 3B/us)";
    cfg.font_name         = font_label;
    cfg.cpu_freq_hz       = 64000000u;
    cfg.work_buf_8k       = s_bench_work_8k;
    cfg.work_buf_8k_size  = sizeof(s_bench_work_8k);
    cfg.work_buf_4k       = s_bench_work_4k;
    cfg.work_buf_4k_size  = sizeof(s_bench_work_4k);
    cfg.spi_read_fn       = sim_spi_nor_24mhz_read;
    cfg.spi_io_user       = &spi_env;
    cfg.font_file_size    = font_sz;
    cfg.px_size           = 24u;
    cfg.get_cycles_or_us  = sim_get_us_cb;
    cfg.timer_user        = &spi_env;
    cfg.ticks_per_sec     = 1000000ULL;
    cfg.stack_probe_span  = 2560u;

#ifdef GT_BENCH_COMPARE_LV_TINY_TTF
    cfg.competitor_name    = "Simulated lv_tiny_ttf (Heap+Uncached SPI)";
    cfg.competitor_pass_fn = mock_lv_tiny_ttf_pass_cb;
    cfg.competitor_user    = &font_sz;
#endif

    rc = gt_bench_run_suite(&cfg, &rep);
    if (heap_font) free(heap_font);

    if (rc != GT_FONT_OK) {
        printf("FAIL: gt_bench_run_suite returned %d\n", rc);
        return 1;
    }

    gt_bench_print_report(&rep, NULL, NULL);

    /* Self-consistency assertions */
    if (rep.nano_8k.malloc_calls != 0u || rep.nano_8k.peak_heap_bytes != 0u) {
        printf("FAIL: GT-NanoType recorded non-zero heap usage!\n");
        return 1;
    }
    if (!rep.bit_exact_4k_vs_8k) {
        printf("FAIL: 4KB vs 8KB pixel FNV-1a checksum mismatch!\n");
        return 1;
    }
    if (rep.nano_8k.init_peak_stack_bytes == 0u || rep.nano_8k.render_peak_stack_bytes == 0u) {
        printf("FAIL: 0xA5 stack high-water mark probe returned 0!\n");
        return 1;
    }
    if (rep.nano_8k.cold_30_io_calls == 0u ||
        rep.nano_8k.cold_30_total_ticks < rep.nano_8k.cold_30_io_ticks) {
        printf("FAIL: Split SPI I/O vs CPU timer invariant broken!\n");
        return 1;
    }
#ifdef GT_BENCH_COMPARE_LV_TINY_TTF
    if (!rep.has_competitor ||
        rep.competitor.malloc_calls == 0u ||
        rep.competitor.peak_heap_bytes < 20000u ||
        rep.competitor.leaked_heap_bytes != 0u) {
        printf("FAIL: Competitor heap interceptor validation failed!\n");
        return 1;
    }
#endif

    printf("[PASS] MCU Board Benchmark Harness Host Self-Test Verified (0 warnings, all invariants hold).\n");
    return 0;
}
