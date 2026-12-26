/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * gt_nano_mcu_bench.h
 * Turnkey C99 On-Board MCU Benchmark & Hardware Validation Harness for GT-NanoType
 *
 * Target Hardware:
 * - ARM Cortex-M0 / M0+ / M3 / M4 / M7 / M33 (STM32, GD32, AT32, NXP, Nordic) + SPI NOR Flash
 * - Espressif ESP32 / ESP32-S3 / ESP32-C3 (Xtensa & RISC-V)
 * - RISC-V MCUs (CH32V, HPMicro, Bouffalo) & Desktop Host Self-Test
 *
 * Core Capabilities:
 * 1. Hardware Call-Stack High-Water Mark Probe (0xA5 sentinel painting & upward scan).
 * 2. Split External SPI Flash Bus I/O Time vs. Pure CPU Decode+Rasterization Time.
 * 3. Optional Same-Board A/B Shootout Hook vs. `lv_tiny_ttf` (#ifdef GT_BENCH_COMPARE_LV_TINY_TTF):
 *    intercepts `malloc`/`free` count, peak dynamic heap bytes, cold/warm 30-Hanzi screen refresh
 *    milliseconds, and emits standard JSON + Markdown comparison tables over UART (`printf`).
 */
#ifndef GT_NANO_MCU_BENCH_H
#define GT_NANO_MCU_BENCH_H

#include "gt_nanotype.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Default 30-Hanzi representative HMI / IoT mixed-complexity benchmark sentence */
#define GT_BENCH_SCREEN_GLYPH_COUNT  30u
#define GT_BENCH_STACK_SENTINEL_BYTE 0xA5u
#define GT_BENCH_DEFAULT_STACK_SPAN  2560u

/* ============================================================================
 * Ready-to-Use Hardware Cycle / Microsecond Timer Templates for Cortex-M & ESP32
 * ============================================================================
 *
 * Example A (ARM Cortex-M3 / M4 / M7 / M33 with DWT CYCCNT):
 *   GT_BENCH_DEFINE_CORTEX_M_DWT_TIMER(dwt_timer_init, dwt_get_cycles)
 *   // In main():
 *   dwt_timer_init();
 *   bench_cfg.get_cycles_or_us = dwt_get_cycles;
 *   bench_cfg.ticks_per_sec    = SystemCoreClock; // e.g., 168000000ULL
 *
 * Example B (ARM Cortex-M0 / M0+ without DWT, using 24-bit SysTick + 1ms tick):
 *   extern volatile uint32_t uwTick; // HAL 1ms tick
 *   GT_BENCH_DEFINE_CORTEX_M0_SYSTICK_TIMER(m0_get_cycles, uwTick)
 *   bench_cfg.get_cycles_or_us = m0_get_cycles;
 *   bench_cfg.ticks_per_sec    = SystemCoreClock; // e.g., 64000000ULL
 *
 * Example C (ESP32 / ESP32-S3 / ESP32-C3 with esp_timer.h):
 *   #include "esp_timer.h"
 *   GT_BENCH_DEFINE_ESP32_US_TIMER(esp32_get_us)
 *   bench_cfg.get_cycles_or_us = esp32_get_us;
 *   bench_cfg.ticks_per_sec    = 1000000ULL; // 1 tick = 1 us
 */
#define GT_BENCH_DEFINE_CORTEX_M_DWT_TIMER(init_fn_name, get_fn_name)              \
    static uint32_t s_gt_dwt_last32 = 0u;                                          \
    static uint64_t s_gt_dwt_high   = 0u;                                          \
    static void init_fn_name(void) {                                               \
        volatile uint32_t *demcr    = (volatile uint32_t *)0xE000EDFCu;            \
        volatile uint32_t *dwt_ctrl = (volatile uint32_t *)0xE0001000u;            \
        volatile uint32_t *dwt_cnt  = (volatile uint32_t *)0xE0001004u;            \
        *demcr    |= (1u << 24); /* CoreDebug->DEMCR TRCENA */                     \
        *dwt_cnt   = 0u;                                                           \
        *dwt_ctrl |= 1u;         /* DWT->CTRL CYCCNTENA */                         \
        s_gt_dwt_last32 = 0u;                                                      \
        s_gt_dwt_high   = 0u;                                                      \
    }                                                                              \
    static uint64_t get_fn_name(void *user) {                                      \
        volatile uint32_t *dwt_cnt = (volatile uint32_t *)0xE0001004u;             \
        uint32_t cur = *dwt_cnt;                                                   \
        (void)user;                                                                \
        if (cur < s_gt_dwt_last32) { s_gt_dwt_high += (1ULL << 32); }              \
        s_gt_dwt_last32 = cur;                                                     \
        return s_gt_dwt_high | (uint64_t)cur;                                      \
    }

#define GT_BENCH_DEFINE_CORTEX_M0_SYSTICK_TIMER(get_fn_name, ms_tick_symbol)       \
    static uint64_t get_fn_name(void *user) {                                      \
        volatile uint32_t *stk_load = (volatile uint32_t *)0xE000E014u;            \
        volatile uint32_t *stk_val  = (volatile uint32_t *)0xE000E018u;            \
        uint32_t load = (*stk_load & 0x00FFFFFFu) + 1u;                            \
        uint32_t m0, v, m1;                                                        \
        (void)user;                                                                \
        do {                                                                       \
            m0 = (uint32_t)(ms_tick_symbol);                                       \
            v  = (*stk_val & 0x00FFFFFFu);                                         \
            m1 = (uint32_t)(ms_tick_symbol);                                       \
        } while (m0 != m1);                                                        \
        return (uint64_t)m0 * (uint64_t)load + (uint64_t)(load - 1u - v);          \
    }

#define GT_BENCH_DEFINE_ESP32_US_TIMER(get_fn_name)                                \
    static uint64_t get_fn_name(void *user) {                                      \
        (void)user;                                                                \
        return (uint64_t)esp_timer_get_time();                                     \
    }

/* High-resolution monotonic cycle or microsecond counter callback */
typedef uint64_t (*gt_bench_get_ticks_fn_t)(void *timer_user);

/* Optional custom UART string emitter (if NULL, standard `printf` is used) */
typedef void (*gt_bench_puts_fn_t)(void *puts_user, const char *str);

#ifdef GT_BENCH_COMPARE_LV_TINY_TTF
/* ============================================================================
 * Dynamic Heap Interceptor & Competitor (`lv_tiny_ttf`) A/B Shootout Hooks
 * ============================================================================
 *
 * Usage Option 1 (Zero Linker Changes - override stb_truetype macros in lv_tiny_ttf):
 *   #define STBTT_malloc(x, u)  ((void)(u), gt_bench_tracked_malloc(x))
 *   #define STBTT_free(x, u)    ((void)(u), gt_bench_tracked_free(x))
 *
 * Usage Option 2 (GCC / ARMClang Linker Wrap):
 *   Compile gt_nano_mcu_bench.c with -DGT_BENCH_COMPARE_LV_TINY_TTF -DGT_BENCH_ENABLE_LINKER_WRAP
 *   and add linker flags: -Wl,--wrap=malloc -Wl,--wrap=free -Wl,--wrap=realloc -Wl,--wrap=calloc
 */
typedef struct {
    void *(*raw_malloc)(size_t size);
    void  (*raw_free)(void *ptr);
} gt_bench_heap_backend_t;

typedef struct {
    uint32_t malloc_calls;
    uint32_t free_calls;
    uint32_t realloc_calls;
    uint32_t failed_allocs;
    uint64_t total_allocated_bytes;
    uint32_t live_heap_bytes;
    uint32_t peak_heap_bytes;
} gt_bench_heap_stats_t;

/* Register underlying system malloc/free (optional if GT_BENCH_ENABLE_LINKER_WRAP is used) */
void  gt_bench_heap_set_backend(const gt_bench_heap_backend_t *backend);
void  gt_bench_heap_reset(void);
void  gt_bench_heap_get_stats(gt_bench_heap_stats_t *out_stats);

void *gt_bench_tracked_malloc(size_t size);
void *gt_bench_tracked_calloc(size_t nmemb, size_t size);
void *gt_bench_tracked_realloc(void *ptr, size_t size);
void  gt_bench_tracked_free(void *ptr);

/*
 * Callback invoked by the harness to run the competitor engine (`lv_tiny_ttf`)
 * across the exact same `codepoints[0 .. count-1]` at `px_size`.
 * - `is_cold_pass == 1`: create/destroy or flush `lv_tiny_ttf` cache before rendering.
 * - `is_cold_pass == 0`: render directly with warm `lv_tiny_ttf` state.
 * To split SPI I/O timing inside `lv_tiny_ttf` too, route its file stream reader
 * through `gt_bench_competitor_io_read(bench_io_handle, offset, dst, len)`.
 */
typedef int (*gt_bench_competitor_pass_fn_t)(void *comp_user,
                                             void *bench_io_handle,
                                             const uint32_t *codepoints,
                                             uint32_t count,
                                             uint16_t px_size,
                                             int is_cold_pass);

int gt_bench_competitor_io_read(void *bench_io_handle,
                                uint32_t offset,
                                void *dst,
                                uint32_t len);
#endif /* GT_BENCH_COMPARE_LV_TINY_TTF */

/* Single engine-tier measurement record */
typedef struct {
    const char *engine_label;
    uint32_t    static_workbuf_bytes;

    /* 0xA5 Stack High-Water Mark Probe results */
    uint32_t    init_peak_stack_bytes;
    uint32_t    render_peak_stack_bytes;

    /* Dynamic heap statistics (always 0 for GT-NanoType!) */
    uint32_t    malloc_calls;
    uint32_t    free_calls;
    uint32_t    peak_heap_bytes;
    uint32_t    leaked_heap_bytes;

    /* Initialization timing & SPI Flash I/O */
    uint64_t    init_total_ticks;
    uint64_t    init_io_ticks;
    uint64_t    init_cpu_ticks;
    uint32_t    init_io_calls;
    uint32_t    init_io_bytes;

    /* Cold 30-Hanzi Full-Screen Pass (caches empty) */
    uint64_t    cold_30_total_ticks;
    uint64_t    cold_30_io_ticks;
    uint64_t    cold_30_cpu_ticks;
    uint32_t    cold_30_io_calls;
    uint32_t    cold_30_io_bytes;

    /* Warm 30-Hanzi Full-Screen Refresh Pass (caches warm) */
    uint64_t    warm_30_total_ticks;
    uint64_t    warm_30_io_ticks;
    uint64_t    warm_30_cpu_ticks;
    uint32_t    warm_30_io_calls;
    uint32_t    warm_30_io_bytes;
    uint32_t    warm_page_hit_permille; /* e.g. 992 = 99.2% */

    /* Rendered pixel stream integrity hash (FNV-1a 32-bit across all 30 glyphs) */
    uint32_t    pixel_fnv1a_hash;
    uint32_t    glyphs_rendered;
} gt_bench_tier_result_t;

/* Full board validation report */
typedef struct {
    const char            *board_name;
    const char            *mcu_arch;
    const char            *spi_flash_desc;
    const char            *font_name;
    uint32_t               cpu_freq_hz;
    uint64_t               ticks_per_sec;
    uint32_t               font_file_size;
    uint16_t               px_size;
    uint8_t                outline_is_cff;
    uint8_t                bit_exact_4k_vs_8k;

    /* Exact 8KB static partition ledger from target compiler ABI (32-bit vs 64-bit) */
    gt_nano_mem_layout_t   mem_8k;
    gt_nano_mem_layout_t   mem_4k;

    gt_bench_tier_result_t nano_8k;
    gt_bench_tier_result_t nano_4k;

    uint8_t                has_competitor;
    gt_bench_tier_result_t competitor;
} gt_bench_report_t;

/* Harness input configuration */
typedef struct {
    const char             *board_name;      /* e.g. "STM32G071RB-Nucleo" or "ESP32-S3-DevKitC" */
    const char             *mcu_arch;        /* e.g. "ARM Cortex-M0+" or "Xtensa LX7" */
    const char             *spi_flash_desc;  /* e.g. "W25Q128 Standard SPI @ 24MHz" */
    const char             *font_name;       /* e.g. "SourceHanSansCN-Regular.otf" */
    uint32_t                cpu_freq_hz;     /* e.g. 64000000u */

    /* Caller-owned static buffers (8KB golden + optional 4KB extreme parity buffer) */
    uint8_t                *work_buf_8k;     /* Required: >= 8192 bytes */
    uint32_t                work_buf_8k_size;
    uint8_t                *work_buf_4k;     /* Optional (NULL to skip 4KB tier): >= 4096 bytes */
    uint32_t                work_buf_4k_size;

    /* Font binary I/O source (external SPI NOR Flash callback) */
    gt_io_read_fn_t         spi_read_fn;
    void                   *spi_io_user;
    uint32_t                font_file_size;
    uint16_t                px_size;         /* Default 24 if 0 */

    /* Hardware cycle / microsecond timer */
    gt_bench_get_ticks_fn_t get_cycles_or_us;
    void                   *timer_user;
    uint64_t                ticks_per_sec;   /* Cycle frequency or 1000000 for us timer */

    /* 0xA5 Stack Watermark Probe bounds */
    uint32_t                stack_probe_span;/* Bytes below SP to paint (default 2560 if 0) */
    uintptr_t               stack_limit_low; /* Optional lowest legal task stack addr (0 = auto) */

    /* Custom 30-character test set (NULL uses built-in 30-Hanzi HMI sentence) */
    const uint32_t         *screen_codepoints;
    uint32_t                screen_codepoint_count;

#ifdef GT_BENCH_COMPARE_LV_TINY_TTF
    const char                   *competitor_name; /* Default "lv_tiny_ttf (stb_truetype)" */
    gt_bench_competitor_pass_fn_t competitor_pass_fn;
    void                         *competitor_user;
#endif
} gt_bench_config_t;

/* Execute full on-board validation suite (0 malloc inside GT-NanoType path) */
int gt_bench_run_suite(const gt_bench_config_t *cfg, gt_bench_report_t *out_report);

/* Emit standard JSON + GitHub Markdown comparison table over UART (`printf` or `puts_fn`) */
void gt_bench_print_report(const gt_bench_report_t *rep,
                           gt_bench_puts_fn_t puts_fn,
                           void *puts_user);

#ifdef __cplusplus
}
#endif

#endif /* GT_NANO_MCU_BENCH_H */
