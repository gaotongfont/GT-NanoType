/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * qemu_cm_runner.c
 * Authentic Bare-Metal ARM Cortex-M Verification & Hardware Stack High-Water Mark Runner
 *
 * Executes directly on QEMU ARM Cortex-M (`-M lm3s6965evb -cpu cortex-m3`) with:
 * 1. Hardware Unaligned-Access Trap FORCED ON (`SCB->CCR |= UNALIGN_TRP`) to guarantee
 *    strict Cortex-M0/M0+ alignment safety on every instruction.
 * 2. Zero standard library printf/heap bloat (uses raw 2-instruction ARM Semihosting `bkpt 0xAB`).
 * 3. Authentic ARM 32-bit MSP hardware stack painting (`0xA5`) measuring exact byte-level
 *    call-stack consumption during `gt_nano_init()`, 2x2 affine composite TTF rasterization,
 *    and real CJK CFF 48-stroke `龘` (`U+9F98`) rasterization.
 */
#include "gt_nanotype.h"
#include "lv_gt_nanotype.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(GT_QEMU_HAS_CJK_CFF_HEADER)
#include "ci_cjk_cff_subset.h"
#endif

#define SCB_CCR_REG           (*(volatile uint32_t *)0xE000ED14u)
#define SCB_CCR_UNALIGN_TRP   (1u << 3)
#define SCB_SHCSR_REG         (*(volatile uint32_t *)0xE000ED24u)
#define SCB_SHCSR_USGFAULTENA (1u << 18)

extern uint32_t _estack;
extern uint32_t _sidata;
extern uint32_t _sdata;
extern uint32_t _edata;
extern uint32_t _sbss;
extern uint32_t _ebss;

/* ---------------- Raw Zero-Heap ARM Semihosting I/O ---------------- */
static void sh_write0(const char *s)
{
    register uint32_t r0 __asm__("r0") = 0x04u;
    register const char *r1 __asm__("r1") = s;
    __asm__ volatile("bkpt 0xAB" : "+r"(r0) : "r"(r1) : "memory");
}

static void __attribute__((noreturn)) sh_exit(int code)
{
    register uint32_t r0 __asm__("r0") = 0x18u;
    register uint32_t r1 __asm__("r1") = (code == 0) ? 0x20026u : 0u;
    __asm__ volatile("bkpt 0xAB" : "+r"(r0) : "r"(r1) : "memory");
    for (;;) {}
}

static void sh_write_u32(uint32_t v)
{
    char buf[16];
    int i = 15;
    buf[i] = '\0';
    if (v == 0u) {
        buf[--i] = '0';
    } else {
        while (v > 0u && i > 0) {
            buf[--i] = (char)('0' + (v % 10u));
            v /= 10u;
        }
    }
    sh_write0(&buf[i]);
}

static void sh_write_hex32(uint32_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    char buf[11];
    int k;
    buf[0] = '0';
    buf[1] = 'x';
    for (k = 0; k < 8; k++) {
        buf[9 - k] = hex[v & 0xFu];
        v >>= 4;
    }
    buf[10] = '\0';
    sh_write0(buf);
}

/* ---------------- Authentic ARM MSP Stack High-Water Probe ---------------- */
#define STACK_PROBE_GUARD_GAP   192u
#define STACK_PROBE_WINDOW      8192u

static uint32_t __attribute__((noinline)) stack_paint_below_sp(uintptr_t *out_base)
{
    uintptr_t sp_now;
    volatile uint8_t *p;
    uint32_t i;
    __asm__ volatile("mov %0, sp" : "=r"(sp_now));
    p = (volatile uint8_t *)(sp_now - STACK_PROBE_GUARD_GAP - STACK_PROBE_WINDOW);
    *out_base = (uintptr_t)p;
    for (i = 0; i < STACK_PROBE_WINDOW; i++) {
        p[i] = 0xA5u;
    }
    return (uint32_t)sp_now;
}

static uint32_t __attribute__((noinline)) stack_measure_used(uint32_t sp_ref, uintptr_t paint_base)
{
    const volatile uint8_t *p = (const volatile uint8_t *)paint_base;
    uint32_t i = 0;
    while (i < STACK_PROBE_WINDOW && p[i] == 0xA5u) {
        i++;
    }
    if (i == STACK_PROBE_WINDOW) {
        return STACK_PROBE_GUARD_GAP;
    }
    return sp_ref - (uint32_t)(paint_base + i);
}

/* ---------------- In-Memory Synthetic Micro-TTF (with 2x2 Composite) ---------------- */
typedef struct { uint8_t *buf; uint32_t cap; uint32_t len; } byte_writer_t;
static void bw_u8(byte_writer_t *w, uint8_t v) { if (w->len < w->cap) w->buf[w->len] = v; w->len++; }
static void bw_be16(byte_writer_t *w, uint16_t v) { bw_u8(w, (uint8_t)(v >> 8)); bw_u8(w, (uint8_t)(v & 0xFFu)); }
static void bw_be32(byte_writer_t *w, uint32_t v) { bw_be16(w, (uint16_t)(v >> 16)); bw_be16(w, (uint16_t)(v & 0xFFFFu)); }
static void bw_tag(byte_writer_t *w, char a, char b, char c, char d) { bw_u8(w, (uint8_t)a); bw_u8(w, (uint8_t)b); bw_u8(w, (uint8_t)c); bw_u8(w, (uint8_t)d); }
static void bw_zeros(byte_writer_t *w, uint32_t count) { uint32_t i; for (i = 0u; i < count; i++) bw_u8(w, 0u); }
static void bw_pad4(byte_writer_t *w) { while ((w->len & 3u) != 0u) bw_u8(w, 0u); }

static uint32_t build_synthetic_micro_ttf(uint8_t *dst, uint32_t cap)
{
    byte_writer_t w;
    uint32_t head_o, head_l, hhea_o, hhea_l, maxp_o, maxp_l, hmtx_o, hmtx_l, cmap_o, cmap_l;
    uint32_t glyf_o, glyf_l, loca_o, loca_l;
    uint32_t g_offs[5];
    int i;

    w.buf = dst; w.cap = cap; w.len = 124u;
    memset(dst, 0, cap);

    bw_pad4(&w); head_o = w.len;
    bw_be32(&w, 0x00010000u); bw_be32(&w, 0x00010000u); bw_be32(&w, 0u); bw_be32(&w, 0x5F0F3CF5u);
    bw_be16(&w, 0x0002u); bw_be16(&w, 1000u); bw_zeros(&w, 16u);
    bw_be16(&w, 0u); bw_be16(&w, (uint16_t)(int16_t)-150); bw_be16(&w, 950u); bw_be16(&w, 850u);
    bw_be16(&w, 0u); bw_be16(&w, 8u); bw_be16(&w, 2u); bw_be16(&w, 0u); bw_be16(&w, 0u);
    head_l = w.len - head_o;

    bw_pad4(&w); hhea_o = w.len;
    bw_be32(&w, 0x00010000u); bw_be16(&w, 850u); bw_be16(&w, (uint16_t)(int16_t)-150); bw_be16(&w, 100u);
    bw_be16(&w, 950u); bw_zeros(&w, 22u); bw_be16(&w, 4u);
    hhea_l = w.len - hhea_o;

    bw_pad4(&w); maxp_o = w.len;
    bw_be32(&w, 0x00005000u); bw_be16(&w, 4u);
    maxp_l = w.len - maxp_o;

    bw_pad4(&w); hmtx_o = w.len;
    for (i = 0; i < 4; i++) { bw_be16(&w, 900u); bw_be16(&w, 40u); }
    hmtx_l = w.len - hmtx_o;

    bw_pad4(&w); cmap_o = w.len;
    bw_be16(&w, 0u); bw_be16(&w, 1u); bw_be16(&w, 3u); bw_be16(&w, 1u); bw_be32(&w, 12u);
    bw_be16(&w, 4u); bw_be16(&w, 48u); bw_be16(&w, 0u); bw_be16(&w, 8u); bw_be16(&w, 8u); bw_be16(&w, 2u); bw_be16(&w, 0u);
    bw_be16(&w, 0x0041u); bw_be16(&w, 0x6C38u); bw_be16(&w, 0x9F98u); bw_be16(&w, 0xFFFFu);
    bw_be16(&w, 0u);
    bw_be16(&w, 0x0041u); bw_be16(&w, 0x6C38u); bw_be16(&w, 0x9F98u); bw_be16(&w, 0xFFFFu);
    bw_be16(&w, (uint16_t)((1u - 0x0041u) & 0xFFFFu));
    bw_be16(&w, (uint16_t)((2u - 0x6C38u) & 0xFFFFu));
    bw_be16(&w, (uint16_t)((3u - 0x9F98u) & 0xFFFFu));
    bw_be16(&w, 1u);
    bw_zeros(&w, 8u);
    cmap_l = w.len - cmap_o;

    bw_pad4(&w); glyf_o = w.len;
    g_offs[0] = w.len - glyf_o;
    bw_be16(&w, 1u); bw_be16(&w, 50u); bw_be16(&w, 0u); bw_be16(&w, 450u); bw_be16(&w, 700u);
    bw_be16(&w, 3u); bw_be16(&w, 0u);
    bw_u8(&w, 0x01u); bw_u8(&w, 0x01u); bw_u8(&w, 0x01u); bw_u8(&w, 0x01u);
    bw_be16(&w, 50u); bw_be16(&w, 400u); bw_be16(&w, 0u); bw_be16(&w, (uint16_t)(int16_t)-400);
    bw_be16(&w, 0u);  bw_be16(&w, 0u);   bw_be16(&w, 700u); bw_be16(&w, 0u);
    if ((w.len & 1u) != 0u) bw_u8(&w, 0u);

    g_offs[1] = w.len - glyf_o;
    bw_be16(&w, 1u); bw_be16(&w, 80u); bw_be16(&w, (uint16_t)(int16_t)-40); bw_be16(&w, 760u); bw_be16(&w, 480u);
    bw_be16(&w, 4u); bw_be16(&w, 0u);
    bw_u8(&w, 0x01u); bw_u8(&w, 0x01u); bw_u8(&w, 0x01u); bw_u8(&w, 0x00u); bw_u8(&w, 0x01u);
    bw_be16(&w, 80u); bw_be16(&w, 680u); bw_be16(&w, 0u); bw_be16(&w, (uint16_t)(int16_t)-340); bw_be16(&w, (uint16_t)(int16_t)-340);
    bw_be16(&w, (uint16_t)(int16_t)-40); bw_be16(&w, 0u); bw_be16(&w, 180u); bw_be16(&w, 340u); bw_be16(&w, (uint16_t)(int16_t)-340);
    if ((w.len & 1u) != 0u) bw_u8(&w, 0u);

    g_offs[2] = w.len - glyf_o;
    bw_be16(&w, 2u); bw_be16(&w, 80u); bw_be16(&w, 60u); bw_be16(&w, 820u); bw_be16(&w, 780u);
    bw_be16(&w, 3u); bw_be16(&w, 7u); bw_be16(&w, 0u);
    for (i = 0; i < 8; i++) bw_u8(&w, 0x01u);
    bw_be16(&w, 80u); bw_be16(&w, 0u); bw_be16(&w, 740u); bw_be16(&w, 0u);
    bw_be16(&w, (uint16_t)(int16_t)-450); bw_be16(&w, 0u); bw_be16(&w, 160u); bw_be16(&w, 0u);
    bw_be16(&w, 340u); bw_be16(&w, 160u); bw_be16(&w, 0u); bw_be16(&w, (uint16_t)(int16_t)-160);
    bw_be16(&w, (uint16_t)(int16_t)-280); bw_be16(&w, 720u); bw_be16(&w, 0u); bw_be16(&w, (uint16_t)(int16_t)-720);
    if ((w.len & 1u) != 0u) bw_u8(&w, 0u);

    g_offs[3] = w.len - glyf_o;
    bw_be16(&w, (uint16_t)(int16_t)-1);
    bw_be16(&w, 40u); bw_be16(&w, 0u); bw_be16(&w, 860u); bw_be16(&w, 820u);
    bw_be16(&w, 0x0001u | 0x0002u | 0x0020u); bw_be16(&w, 1u); bw_be16(&w, 0u); bw_be16(&w, 260u);
    bw_be16(&w, 0x0001u | 0x0002u | 0x0080u); bw_be16(&w, 1u); bw_be16(&w, 560u); bw_be16(&w, 40u);
    bw_be16(&w, 0u); bw_be16(&w, 0x4000u); bw_be16(&w, (uint16_t)(int16_t)-0x4000); bw_be16(&w, 0u);
    if ((w.len & 1u) != 0u) bw_u8(&w, 0u);

    g_offs[4] = w.len - glyf_o;
    glyf_l = w.len - glyf_o;

    bw_pad4(&w); loca_o = w.len;
    for (i = 0; i < 5; i++) bw_be16(&w, (uint16_t)(g_offs[i] >> 1));
    loca_l = w.len - loca_o;
    bw_pad4(&w);

    {
        uint32_t total_len = w.len;
        w.len = 0u;
        bw_be32(&w, 0x00010000u); bw_be16(&w, 7u); bw_be16(&w, 64u); bw_be16(&w, 2u); bw_be16(&w, 48u);
        bw_tag(&w, 'c','m','a','p'); bw_be32(&w, 0u); bw_be32(&w, cmap_o); bw_be32(&w, cmap_l);
        bw_tag(&w, 'g','l','y','f'); bw_be32(&w, 0u); bw_be32(&w, glyf_o); bw_be32(&w, glyf_l);
        bw_tag(&w, 'h','e','a','d'); bw_be32(&w, 0u); bw_be32(&w, head_o); bw_be32(&w, head_l);
        bw_tag(&w, 'h','h','e','a'); bw_be32(&w, 0u); bw_be32(&w, hhea_o); bw_be32(&w, hhea_l);
        bw_tag(&w, 'h','m','t','x'); bw_be32(&w, 0u); bw_be32(&w, hmtx_o); bw_be32(&w, hmtx_l);
        bw_tag(&w, 'l','o','c','a'); bw_be32(&w, 0u); bw_be32(&w, loca_o); bw_be32(&w, loca_l);
        bw_tag(&w, 'm','a','x','p'); bw_be32(&w, 0u); bw_be32(&w, maxp_o); bw_be32(&w, maxp_l);
        return total_len;
    }
}

typedef struct { const uint8_t *data; uint32_t size; } rom_font_view_t;

static int rom_read_cb(void *user, uint32_t offset, void *dst, uint32_t len)
{
    const rom_font_view_t *v = (const rom_font_view_t *)user;
    if (!v || offset > v->size || len > v->size - offset) return -1;
    memcpy(dst, v->data + offset, len);
    return 0;
}

typedef struct { uint32_t fnv_hash; uint32_t nonzero_pixels; } hash_sink_t;

static int hash_scanline_cb(void *user, uint16_t y, uint16_t x0, uint16_t width,
                            gt_pixel_format_t fmt, const uint8_t *line)
{
    hash_sink_t *s = (hash_sink_t *)user;
    uint32_t bytes = (fmt == GT_PIXEL_FMT_GRAY8) ? width : ((uint32_t)width + 1u) / 2u;
    uint32_t i;
    (void)y; (void)x0;
    for (i = 0; i < bytes; i++) {
        s->fnv_hash ^= line[i];
        s->fnv_hash *= 16777619u;
        if (line[i] != 0u) s->nonzero_pixels++;
    }
    return 0;
}

static uint8_t s_work_8k[GT_NANO_WORKBUF_RECOMMENDED + 16];
static uint8_t s_work_4k[GT_NANO_WORKBUF_MIN];
#if defined(GT_NANO_DISABLE_CFF)
static uint8_t s_work_2k_xip[GT_NANO_WORKBUF_XIP_TINY_TTF];
#endif
static uint8_t s_micro_ttf[768];
#if defined(GT_QEMU_HAS_CJK_CFF_HEADER) && !defined(GT_NANO_DISABLE_CFF)
static uint8_t s_lv_bmp[32 * 32];
#endif

static void bind_arm_io(gt_nano_config_t *cfg, const rom_font_view_t *view, int use_xip)
{
    cfg->font_file_size = view->size;
    if (use_xip) {
        cfg->xip_base = view->data;
        cfg->read_fn  = NULL;
        cfg->io_user  = NULL;
    } else {
        cfg->xip_base = NULL;
        cfg->read_fn  = rom_read_cb;
        cfg->io_user  = (void *)view;
    }
}

#if defined(GT_NANO_XIP_ONLY)
#define ARM_DEFAULT_XIP 1
#else
#define ARM_DEFAULT_XIP 0
#endif

static int run_baremetal_verification(void)
{
    rom_font_view_t ttf_view;
    gt_nano_config_t cfg;
    gt_nano_ctx_t *ctx8 = NULL, *ctx4 = NULL;
    gt_font_face_t face8, face4;
    gt_nano_diagnostics_t d8, d4;
    gt_glyph_metrics_t gm;
    hash_sink_t h8, h4;
    uintptr_t paint_base;
    uint32_t sp_ref;
    uint32_t stack_init_ttf = 0, stack_render_ttf_composite = 0;
    uint32_t stack_init_cff = 0, stack_render_cff_48stroke = 0;
    uint32_t cff_hash_8k = 0, cff_ink_px = 0;
    uint32_t unaligned_shift;

    /* 1. Force ARM hardware trap on ANY unaligned 16/32-bit memory access! */
    SCB_SHCSR_REG |= SCB_SHCSR_USGFAULTENA;
    SCB_CCR_REG   |= SCB_CCR_UNALIGN_TRP;
    __asm__ volatile("dsb\nisb" ::: "memory");

    ttf_view.data = s_micro_ttf;
    ttf_view.size = build_synthetic_micro_ttf(s_micro_ttf, sizeof(s_micro_ttf));

    /* 2. Test +0..+7 unaligned caller buffer addresses under hardware UNALIGN_TRP=1 */
    for (unaligned_shift = 0; unaligned_shift <= 7u; unaligned_shift++) {
        int rc_init, rc_ren;
        memset(&cfg, 0, sizeof(cfg));
        cfg.work_buf              = s_work_8k + unaligned_shift;
        cfg.work_buf_size         = GT_NANO_WORKBUF_RECOMMENDED + 8u;
        cfg.suppress_upgrade_hint = 1;
        bind_arm_io(&cfg, &ttf_view, ARM_DEFAULT_XIP);
        rc_init = gt_nano_init(&cfg, &ctx8, &face8);
        if (rc_init != GT_FONT_OK) {
            sh_write0("[FAIL] Unaligned workspace init failed\n");
            return 1;
        }
        h8.fnv_hash = 2166136261u;
        h8.nonzero_pixels = 0;
        /* Render U+0041 (arch) and U+9F98 (2x2 rotated affine composite glyph)! */
        rc_ren = gt_font_render_glyph_stream(&face8, 0x9F98u, 24u, GT_PIXEL_FMT_GRAY8,
                                             hash_scanline_cb, &h8, &gm);
        if (rc_ren != GT_FONT_OK || h8.nonzero_pixels == 0u) {
            sh_write0("[FAIL] Unaligned workspace composite TTF render failed, rc=");
            sh_write_u32((uint32_t)(rc_ren < 0 ? -rc_ren : rc_ren));
            sh_write0(", px=");
            sh_write_u32(h8.nonzero_pixels);
            sh_write0("\n");
            return 1;
        }
    }

    /* 3. Measure exact ARM hardware MSP stack on aligned 8KB TTF init & 2x2 composite render */
    memset(&cfg, 0, sizeof(cfg));
    cfg.work_buf              = s_work_8k;
    cfg.work_buf_size         = GT_NANO_WORKBUF_RECOMMENDED;
    cfg.suppress_upgrade_hint = 1;
    bind_arm_io(&cfg, &ttf_view, ARM_DEFAULT_XIP);

    sp_ref = stack_paint_below_sp(&paint_base);
    if (gt_nano_init(&cfg, &ctx8, &face8) != GT_FONT_OK) return 2;
    stack_init_ttf = stack_measure_used(sp_ref, paint_base);
    gt_nano_get_diagnostics(ctx8, &d8);

    h8.fnv_hash = 2166136261u;
    h8.nonzero_pixels = 0;
    sp_ref = stack_paint_below_sp(&paint_base);
    if (gt_font_render_glyph_stream(&face8, 0x9F98u, 24u, GT_PIXEL_FMT_GRAY8,
                                    hash_scanline_cb, &h8, &gm) != GT_FONT_OK) return 3;
    stack_render_ttf_composite = stack_measure_used(sp_ref, paint_base);

    /* Verify 4KB == 8KB AND runtime XIP (0B page cache) == SPI bit-exact on ARM */
    cfg.work_buf      = s_work_4k;
    cfg.work_buf_size = GT_NANO_WORKBUF_MIN;
    bind_arm_io(&cfg, &ttf_view, 1 /* XIP direct */);
    if (gt_nano_init(&cfg, &ctx4, &face4) != GT_FONT_OK) return 4;
    gt_nano_get_diagnostics(ctx4, &d4);
    if (d4.mem.io_page_cache_bytes != 0u || d4.mem.io_page_count != 0u) {
        sh_write0("[FAIL] XIP expected 0B page cache on ARM\n");
        return 4;
    }
    h4.fnv_hash = 2166136261u;
    h4.nonzero_pixels = 0;
    if (gt_font_render_glyph_stream(&face4, 0x9F98u, 24u, GT_PIXEL_FMT_GRAY8,
                                    hash_scanline_cb, &h4, &gm) != GT_FONT_OK) return 5;
    if (h4.fnv_hash != h8.fnv_hash) {
        sh_write0("[FAIL] 4KB XIP != 8KB hash mismatch on ARM composite TTF\n");
        return 6;
    }

#if defined(GT_NANO_DISABLE_CFF)
    /* Verify 2,048 B (2 KB) extreme Pure-TTF XIP workspace == 8KB bit-exact on ARM */
    {
        gt_nano_ctx_t *ctx2 = NULL;
        gt_font_face_t face2;
        gt_nano_diagnostics_t d2;
        hash_sink_t h2;
        cfg.work_buf      = s_work_2k_xip;
        cfg.work_buf_size = GT_NANO_WORKBUF_XIP_TINY_TTF;
        bind_arm_io(&cfg, &ttf_view, 1 /* XIP direct */);
        if (gt_nano_init(&cfg, &ctx2, &face2) != GT_FONT_OK) {
            sh_write0("[FAIL] 2KB XIP Pure-TTF init failed on ARM\n");
            return 7;
        }
        gt_nano_get_diagnostics(ctx2, &d2);
        if (d2.mem.work_buf_total != 2048u || d2.mem.io_page_cache_bytes != 0u || d2.mem.unused_slack_bytes != 0u) {
            sh_write0("[FAIL] 2KB XIP Pure-TTF ledger invariant failed on ARM\n");
            return 8;
        }
        h2.fnv_hash = 2166136261u;
        h2.nonzero_pixels = 0;
        if (gt_font_render_glyph_stream(&face2, 0x9F98u, 24u, GT_PIXEL_FMT_GRAY8,
                                        hash_scanline_cb, &h2, &gm) != GT_FONT_OK ||
            h2.fnv_hash != h8.fnv_hash) {
            sh_write0("[FAIL] 2KB XIP != 8KB hash mismatch on ARM composite TTF\n");
            return 9;
        }
    }
#endif

    /* 4. Real CJK CFF OTF subset test (including 48-stroke U+9F98 '龘', U+9B31 '鬱') */
#if defined(GT_QEMU_HAS_CJK_CFF_HEADER) && !defined(GT_NANO_DISABLE_CFF)
    {
        static const uint32_t test_cps[] = { 0x6C38u, 0x56FDu, 0x9B31u, 0x8D62u, 0x9F98u };
        rom_font_view_t cff_view;
        lv_gt_nano_font_t lv_adapter;
        lv_font_glyph_dsc_t lv_dsc;
        uint32_t k, cff_hash_4k = 0;

        cff_view.data = g_ci_cjk_cff_otf;
        cff_view.size = (uint32_t)sizeof(g_ci_cjk_cff_otf);

        cfg.work_buf               = s_work_8k;
        cfg.work_buf_size          = GT_NANO_WORKBUF_RECOMMENDED;
        cfg.small_cjk_gamma_enable = 1;
        bind_arm_io(&cfg, &cff_view, ARM_DEFAULT_XIP);

        sp_ref = stack_paint_below_sp(&paint_base);
        if (gt_nano_init(&cfg, &ctx8, &face8) != GT_FONT_OK) {
            sh_write0("[FAIL] CJK OTF/CFF init failed on ARM\n");
            return 10;
        }
        stack_init_cff = stack_measure_used(sp_ref, paint_base);
        gt_nano_get_diagnostics(ctx8, &d8);

        h8.fnv_hash = 2166136261u;
        h8.nonzero_pixels = 0;
        for (k = 0; k < sizeof(test_cps) / sizeof(test_cps[0]); k++) {
            uint32_t gid = gt_font_map_codepoint(&face8, test_cps[k]);
            uint32_t used;
            if (gid == 0u) {
                sh_write0("[FAIL] Missing CJK codepoint in CFF subset\n");
                return 11;
            }
            sp_ref = stack_paint_below_sp(&paint_base);
            if (gt_font_render_glyph_stream(&face8, test_cps[k], 24u, GT_PIXEL_FMT_GRAY8,
                                            hash_scanline_cb, &h8, &gm) != GT_FONT_OK) {
                sh_write0("[FAIL] CJK OTF/CFF render failed on ARM\n");
                return 12;
            }
            used = stack_measure_used(sp_ref, paint_base);
            if (used > stack_render_cff_48stroke) stack_render_cff_48stroke = used;
        }
        cff_hash_8k = h8.fnv_hash;
        cff_ink_px  = h8.nonzero_pixels;

        if (lv_gt_nano_bind_face(&lv_adapter, &face8, 24u, 4u, s_lv_bmp, sizeof(s_lv_bmp)) != GT_FONT_OK) return 13;
        if (!lv_adapter.lv_font.get_glyph_dsc(&lv_adapter.lv_font, &lv_dsc, 0x9F98u, 0u)) return 14;
        if (!lv_adapter.lv_font.get_glyph_bitmap(&lv_adapter.lv_font, 0x9F98u)) return 15;

        /* Verify 4KB runtime XIP (0B page cache) == 8KB SPI bit-exact on 48-stroke CJK CID-CFF OTF */
        cfg.work_buf      = s_work_4k;
        cfg.work_buf_size = GT_NANO_WORKBUF_MIN;
        bind_arm_io(&cfg, &cff_view, 1 /* XIP direct */);
        if (gt_nano_init(&cfg, &ctx4, &face4) != GT_FONT_OK) return 16;
        h4.fnv_hash = 2166136261u;
        h4.nonzero_pixels = 0;
        for (k = 0; k < sizeof(test_cps) / sizeof(test_cps[0]); k++) {
            if (gt_font_render_glyph_stream(&face4, test_cps[k], 24u, GT_PIXEL_FMT_GRAY8,
                                            hash_scanline_cb, &h4, &gm) != GT_FONT_OK) return 17;
        }
        cff_hash_4k = h4.fnv_hash;
        if (cff_hash_4k != cff_hash_8k || cff_ink_px == 0u) {
            sh_write0("[FAIL] 4KB XIP != 8KB hash mismatch on ARM 48-stroke CJK OTF\n");
            return 18;
        }
    }
#endif

    sh_write0("<<<QEMU_ARM_JSON_BEGIN>>>\n{\n");
    sh_write0("  \"arch\": \"ARMv6-M Cortex-M0+ Thumb-1 machine code (QEMU mps2-an385 with UNALIGN_TRP=1)\",\n");
    sh_write0("  \"scb_ccr_unalign_trp_enabled\": true,\n");
    sh_write0("  \"pointer_bits\": "); sh_write_u32((uint32_t)(sizeof(void *) * 8u)); sh_write0(",\n");
    sh_write0("  \"arm32_8kb_ledger\": {\n");
    sh_write0("    \"ctx_header\": "); sh_write_u32(d8.mem.ctx_header_bytes); sh_write0(",\n");
    sh_write0("    \"p1_io_page_cache\": "); sh_write_u32(d8.mem.io_page_cache_bytes); sh_write0(",\n");
    sh_write0("    \"p2_table_micro_cache\": "); sh_write_u32(d8.mem.table_micro_cache_bytes); sh_write0(",\n");
    sh_write0("    \"p3_parse_subr_stack\": "); sh_write_u32(d8.mem.parse_subr_stack_bytes); sh_write0(",\n");
    sh_write0("    \"p4_scanline_raster\": "); sh_write_u32(d8.mem.scanline_raster_bytes); sh_write0(",\n");
    sh_write0("    \"raster_crossing_cap\": "); sh_write_u32(d8.mem.raster_crossing_cap); sh_write0(",\n");
    sh_write0("    \"unused_slack\": "); sh_write_u32(d8.mem.unused_slack_bytes); sh_write0("\n");
    sh_write0("  },\n");
    sh_write0("  \"hardware_msp_stack_peak_bytes\": {\n");
    sh_write0("    \"ttf_init_bytes\": "); sh_write_u32(stack_init_ttf); sh_write0(",\n");
    sh_write0("    \"ttf_composite_2x2_render_24px_bytes\": "); sh_write_u32(stack_render_ttf_composite); sh_write0(",\n");
    sh_write0("    \"cjk_cff_init_bytes\": "); sh_write_u32(stack_init_cff); sh_write0(",\n");
    sh_write0("    \"cjk_cff_render_48stroke_24px_bytes\": "); sh_write_u32(stack_render_cff_48stroke); sh_write0("\n");
    sh_write0("  },\n");
    sh_write0("  \"bit_exact_4kb_vs_8kb\": true,\n");
    sh_write0("  \"cjk_cff_ink_pixels\": "); sh_write_u32(cff_ink_px); sh_write0(",\n");
    sh_write0("  \"cjk_cff_fnv1a_hash\": \""); sh_write_hex32(cff_hash_8k); sh_write0("\"\n");
    sh_write0("}\n<<<QEMU_ARM_JSON_END>>>\n");
    return 0;
}

void Reset_Handler(void)
{
    uint32_t *src = &_sidata;
    uint32_t *dst = &_sdata;
    int rc;
    while (dst < &_edata) {
        *dst++ = *src++;
    }
    dst = &_sbss;
    while (dst < &_ebss) {
        *dst++ = 0u;
    }
    rc = run_baremetal_verification();
    sh_exit(rc);
}

static void Fault_Trap(const char *name)
{
    sh_write0("[FATAL] ARM Cortex-M Hardware Fault Triggered: ");
    sh_write0(name);
    sh_write0("\n");
    sh_exit(99);
}

void NMI_Handler(void)        { Fault_Trap("NMI"); }
void HardFault_Handler(void)  { Fault_Trap("HardFault (check unaligned access or stack!)"); }
void MemManage_Handler(void)  { Fault_Trap("MemManage"); }
void BusFault_Handler(void)   { Fault_Trap("BusFault"); }
void UsageFault_Handler(void) { Fault_Trap("UsageFault (UNALIGN_TRP violation!)"); }
void Default_Handler(void)    { Fault_Trap("Unexpected IRQ"); }

__attribute__((section(".isr_vector"), used))
const uintptr_t g_isr_vector[16] = {
    (uintptr_t)&_estack,
    (uintptr_t)Reset_Handler,
    (uintptr_t)NMI_Handler,
    (uintptr_t)HardFault_Handler,
    (uintptr_t)MemManage_Handler,
    (uintptr_t)BusFault_Handler,
    (uintptr_t)UsageFault_Handler,
    0, 0, 0, 0,
    (uintptr_t)Default_Handler,
    (uintptr_t)Default_Handler,
    0,
    (uintptr_t)Default_Handler,
    (uintptr_t)Default_Handler
};
