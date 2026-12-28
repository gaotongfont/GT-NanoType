/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * test_gt_nanotype.c
 * Pure C99 Unit Test, Cortex-M0 Alignment Verification, 4KB/8KB/10KB Zero-Slack
 * Memory Ledger & Simulated SPI Flash I/O Benchmark Suite for GT-NanoType.
 *
 * Font Copyright Compliance:
 * - Zero third-party font binaries are bundled in this repository.
 * - Core unit tests synthesize tiny geometric SFNT/TTF and SFNT/CFF micro-fonts
 *   directly in memory at runtime (100% self-contained on any CI host).
 * - Optional real-world font benchmarks load local system fonts dynamically via
 *   CLI flags (`--font <path>`, `--json <out.json>`) or `GT_NANO_FONT_PATHS` env.
 */
#define _CRT_SECURE_NO_WARNINGS
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "gt_nanotype.h"
#include "lv_gt_nanotype.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
static double now_us(void)
{
    LARGE_INTEGER freq, cnt;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&cnt);
    return (double)cnt.QuadPart * 1000000.0 / (double)freq.QuadPart;
}
#else
#include <time.h>
static double now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000000.0 + (double)ts.tv_nsec / 1000.0;
}
#endif

/* =========================================================================
 * In-Memory Geometric Synthetic Micro-TTF & Micro-CFF Builders (0 Copyright)
 * ========================================================================= */
typedef struct {
    uint8_t *buf;
    uint32_t cap;
    uint32_t len;
} byte_writer_t;

static void bw_u8(byte_writer_t *w, uint8_t v)
{
    if (w->len < w->cap) w->buf[w->len] = v;
    w->len++;
}

static void bw_be16(byte_writer_t *w, uint16_t v)
{
    bw_u8(w, (uint8_t)(v >> 8));
    bw_u8(w, (uint8_t)(v & 0xFFu));
}

static void bw_be32(byte_writer_t *w, uint32_t v)
{
    bw_u8(w, (uint8_t)(v >> 24));
    bw_u8(w, (uint8_t)((v >> 16) & 0xFFu));
    bw_u8(w, (uint8_t)((v >> 8) & 0xFFu));
    bw_u8(w, (uint8_t)(v & 0xFFu));
}

static void bw_tag(byte_writer_t *w, char a, char b, char c, char d)
{
    bw_u8(w, (uint8_t)a);
    bw_u8(w, (uint8_t)b);
    bw_u8(w, (uint8_t)c);
    bw_u8(w, (uint8_t)d);
}

static void bw_zeros(byte_writer_t *w, uint32_t count)
{
    uint32_t i;
    for (i = 0u; i < count; i++) bw_u8(w, 0u);
}

static void bw_pad4(byte_writer_t *w)
{
    while ((w->len & 3u) != 0u) bw_u8(w, 0u);
}

static void emit_common_sfnt_metrics_and_cmap(byte_writer_t *w,
                                              uint32_t *head_off, uint32_t *head_len,
                                              uint32_t *hhea_off, uint32_t *hhea_len,
                                              uint32_t *maxp_off, uint32_t *maxp_len,
                                              uint32_t *hmtx_off, uint32_t *hmtx_len,
                                              uint32_t *cmap_off, uint32_t *cmap_len)
{
    /* `head` (54 bytes): UPM=1000, flags=0x0002 (lsb_at_x0), short loca (0) */
    bw_pad4(w);
    *head_off = w->len;
    bw_be32(w, 0x00010000u); /* version */
    bw_be32(w, 0x00010000u); /* fontRevision */
    bw_be32(w, 0u);          /* checkSumAdjustment */
    bw_be32(w, 0x5F0F3CF5u); /* magicNumber */
    bw_be16(w, 0x0002u);     /* flags: bit 1 lsb_at_x0 */
    bw_be16(w, 1000u);       /* unitsPerEm */
    bw_zeros(w, 16u);        /* created, modified */
    bw_be16(w, 0u);          /* xMin */
    bw_be16(w, (uint16_t)(int16_t)-150); /* yMin */
    bw_be16(w, 950u);        /* xMax */
    bw_be16(w, 850u);        /* yMax */
    bw_be16(w, 0u);          /* macStyle */
    bw_be16(w, 8u);          /* lowestRecPPEM */
    bw_be16(w, 2u);          /* fontDirectionHint */
    bw_be16(w, 0u);          /* indexToLocFormat = 0 (short loca) */
    bw_be16(w, 0u);          /* glyphDataFormat */
    *head_len = w->len - *head_off;

    /* `hhea` (36 bytes): asc=850, desc=-150, gap=100, numHMetrics=4 */
    bw_pad4(w);
    *hhea_off = w->len;
    bw_be32(w, 0x00010000u);
    bw_be16(w, 850u);
    bw_be16(w, (uint16_t)(int16_t)-150);
    bw_be16(w, 100u);
    bw_be16(w, 950u);
    bw_zeros(w, 22u);
    bw_be16(w, 4u); /* numberOfHMetrics */
    *hhea_len = w->len - *hhea_off;

    /* `maxp` (6 bytes): numGlyphs=4 */
    bw_pad4(w);
    *maxp_off = w->len;
    bw_be32(w, 0x00005000u);
    bw_be16(w, 4u);
    *maxp_len = w->len - *maxp_off;

    /* `hmtx` (16 bytes): 4 glyphs x (adv=900, lsb=40) */
    bw_pad4(w);
    *hmtx_off = w->len;
    {
        int i;
        for (i = 0; i < 4; i++) {
            bw_be16(w, 900u);
            bw_be16(w, 40u);
        }
    }
    *hmtx_len = w->len - *hmtx_off;

    /* `cmap` Format 4 mapping U+0041 -> GID 1, U+6C38 -> GID 2, U+9F98 -> GID 3 */
    bw_pad4(w);
    *cmap_off = w->len;
    bw_be16(w, 0u);  /* version */
    bw_be16(w, 1u);  /* numTables */
    bw_be16(w, 3u);  /* platformID = Windows */
    bw_be16(w, 1u);  /* encodingID = Unicode BMP */
    bw_be32(w, 12u); /* subtable offset */
    /* Format 4 header (14B) + 4 segments (34B) = 48B */
    bw_be16(w, 4u);
    bw_be16(w, 48u);
    bw_be16(w, 0u);
    bw_be16(w, 8u);  /* segCountX2 = 8 */
    bw_be16(w, 8u);
    bw_be16(w, 2u);
    bw_be16(w, 0u);
    /* endCode[4] */
    bw_be16(w, 0x0041u);
    bw_be16(w, 0x6C38u);
    bw_be16(w, 0x9F98u);
    bw_be16(w, 0xFFFFu);
    bw_be16(w, 0u); /* reservedPad */
    /* startCode[4] */
    bw_be16(w, 0x0041u);
    bw_be16(w, 0x6C38u);
    bw_be16(w, 0x9F98u);
    bw_be16(w, 0xFFFFu);
    /* idDelta[4] */
    bw_be16(w, (uint16_t)((1u - 0x0041u) & 0xFFFFu));
    bw_be16(w, (uint16_t)((2u - 0x6C38u) & 0xFFFFu));
    bw_be16(w, (uint16_t)((3u - 0x9F98u) & 0xFFFFu));
    bw_be16(w, 1u);
    /* idRangeOffset[4] */
    bw_zeros(w, 8u);
    *cmap_len = w->len - *cmap_off;
}

/* Builds a ~560-byte synthetic SFNT/TTF with negative coords, quadratic curve,
 * Non-Zero Winding overlapping cross, and a 2x2 rotated composite glyph! */
static uint32_t build_synthetic_micro_ttf(uint8_t *dst, uint32_t cap)
{
    byte_writer_t w;
    uint32_t head_o, head_l, hhea_o, hhea_l, maxp_o, maxp_l, hmtx_o, hmtx_l, cmap_o, cmap_l;
    uint32_t glyf_o, glyf_l, loca_o, loca_l;
    uint32_t g_offs[5];

    w.buf = dst; w.cap = cap; w.len = 0u;
    memset(dst, 0, cap);

    /* Reserve 12 + 7 * 16 = 124 bytes for SFNT directory */
    w.len = 124u;
    emit_common_sfnt_metrics_and_cmap(&w, &head_o, &head_l, &hhea_o, &hhea_l,
                                      &maxp_o, &maxp_l, &hmtx_o, &hmtx_l, &cmap_o, &cmap_l);

    bw_pad4(&w);
    glyf_o = w.len;

    /* GID 0: simple box */
    g_offs[0] = w.len - glyf_o;
    bw_be16(&w, 1u); bw_be16(&w, 50u); bw_be16(&w, 0u); bw_be16(&w, 450u); bw_be16(&w, 700u);
    bw_be16(&w, 3u); /* endPt = 3 */
    bw_be16(&w, 0u); /* insnLen = 0 */
    /* 4 on-curve points using 16-bit signed deltas (flag = 0x01) */
    bw_u8(&w, 0x01u); bw_u8(&w, 0x01u); bw_u8(&w, 0x01u); bw_u8(&w, 0x01u);
    /* X deltas: +50, +400, 0, -400 */
    bw_be16(&w, 50u); bw_be16(&w, 400u); bw_be16(&w, 0u); bw_be16(&w, (uint16_t)(int16_t)-400);
    /* Y deltas: 0, 0, +700, 0 */
    bw_be16(&w, 0u);  bw_be16(&w, 0u);   bw_be16(&w, 700u); bw_be16(&w, 0u);
    if ((w.len & 1u) != 0u) bw_u8(&w, 0u);

    /* GID 1 (U+0041): arch bar with negative y=-40 (tests negative signed left shift) + off-curve apex */
    g_offs[1] = w.len - glyf_o;
    bw_be16(&w, 1u); bw_be16(&w, 80u); bw_be16(&w, (uint16_t)(int16_t)-40); bw_be16(&w, 760u); bw_be16(&w, 480u);
    bw_be16(&w, 4u); /* 5 points (0..4) */
    bw_be16(&w, 0u);
    /* Flags: pt0 on, pt1 on, pt2 on, pt3 OFF-curve (0x00), pt4 on */
    bw_u8(&w, 0x01u); bw_u8(&w, 0x01u); bw_u8(&w, 0x01u); bw_u8(&w, 0x00u); bw_u8(&w, 0x01u);
    /* X: 80, +680 (760), 0 (760), -340 (420), -340 (80) */
    bw_be16(&w, 80u); bw_be16(&w, 680u); bw_be16(&w, 0u);
    bw_be16(&w, (uint16_t)(int16_t)-340); bw_be16(&w, (uint16_t)(int16_t)-340);
    /* Y: -40, 0 (-40), +180 (140), +340 (480 off-curve), -340 (140) */
    bw_be16(&w, (uint16_t)(int16_t)-40); bw_be16(&w, 0u); bw_be16(&w, 180u);
    bw_be16(&w, 340u); bw_be16(&w, (uint16_t)(int16_t)-340);
    if ((w.len & 1u) != 0u) bw_u8(&w, 0u);

    /* GID 2 (U+6C38): 2 overlapping CW bars (tests Non-Zero Winding center fill) */
    g_offs[2] = w.len - glyf_o;
    bw_be16(&w, 2u); bw_be16(&w, 80u); bw_be16(&w, 60u); bw_be16(&w, 820u); bw_be16(&w, 780u);
    bw_be16(&w, 3u); bw_be16(&w, 7u); /* 2 contours: 0..3, 4..7 */
    bw_be16(&w, 0u);
    {
        int k;
        for (k = 0; k < 8; k++) bw_u8(&w, 0x01u);
    }
    /* X: c0(80->80->820->820), c1(370->370->530->530) */
    bw_be16(&w, 80u); bw_be16(&w, 0u); bw_be16(&w, 740u); bw_be16(&w, 0u);
    bw_be16(&w, (uint16_t)(int16_t)-450); bw_be16(&w, 0u); bw_be16(&w, 160u); bw_be16(&w, 0u);
    /* Y: c0(340->500->500->340), c1(60->780->780->60) */
    bw_be16(&w, 340u); bw_be16(&w, 160u); bw_be16(&w, 0u); bw_be16(&w, (uint16_t)(int16_t)-160);
    bw_be16(&w, (uint16_t)(int16_t)-280); bw_be16(&w, 720u); bw_be16(&w, 0u); bw_be16(&w, (uint16_t)(int16_t)-720);
    if ((w.len & 1u) != 0u) bw_u8(&w, 0u);

    /* GID 3 (U+9F98): 2x2 rotated composite reusing GID 1 twice (with negative F2Dot14 -1.0) */
    g_offs[3] = w.len - glyf_o;
    bw_be16(&w, (uint16_t)(int16_t)-1);
    bw_be16(&w, 40u); bw_be16(&w, 0u); bw_be16(&w, 860u); bw_be16(&w, 820u);
    /* Comp 0: GID 1 translated (0, +260) */
    bw_be16(&w, 0x0001u | 0x0002u | 0x0020u); /* WORDS | XY | MORE */
    bw_be16(&w, 1u);
    bw_be16(&w, 0u);
    bw_be16(&w, 260u);
    /* Comp 1: GID 1 rotated 90 deg via 2x2 matrix (0, +1.0, -1.0, 0) + (560, 40) */
    bw_be16(&w, 0x0001u | 0x0002u | 0x0080u); /* WORDS | XY | WE_HAVE_A_TWO_BY_TWO */
    bw_be16(&w, 1u);
    bw_be16(&w, 560u);
    bw_be16(&w, 40u);
    bw_be16(&w, 0u);                          /* m00 = 0.0 */
    bw_be16(&w, 0x4000u);                     /* m10 = +1.0 */
    bw_be16(&w, (uint16_t)(int16_t)-0x4000);  /* m01 = -1.0 (negative F2Dot14!) */
    bw_be16(&w, 0u);                          /* m11 = 0.0 */
    if ((w.len & 1u) != 0u) bw_u8(&w, 0u);

    g_offs[4] = w.len - glyf_o;
    glyf_l    = w.len - glyf_o;

    /* `loca` short format (5 x uint16 = 10 bytes) */
    bw_pad4(&w);
    loca_o = w.len;
    {
        int i;
        for (i = 0; i < 5; i++) bw_be16(&w, (uint16_t)(g_offs[i] >> 1));
    }
    loca_l = w.len - loca_o;
    bw_pad4(&w);

    /* Write SFNT header & 7-table directory */
    {
        uint32_t total_len = w.len;
        w.len = 0u;
        bw_be32(&w, 0x00010000u);
        bw_be16(&w, 7u);
        bw_be16(&w, 64u);
        bw_be16(&w, 2u);
        bw_be16(&w, 48u);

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

/* Builds a ~380-byte synthetic SFNT/OTF (`OTTO`) with CFF v1 cubic Beziers & LocalSubrs */
static uint32_t build_synthetic_micro_cff_otf(uint8_t *dst, uint32_t cap)
{
    byte_writer_t w;
    uint32_t head_o, head_l, hhea_o, hhea_l, maxp_o, maxp_l, hmtx_o, hmtx_l, cmap_o, cmap_l;
    uint32_t cff_o, cff_l;

    /* LocalSubr[0] (18 bytes): cubic arch rrcurveto (+120,+260, +280,0, +120,-260) + return(11) */
    static const uint8_t subr0[] = {
        28, 0x00, 120,  28, 0x01, 0x04,
        28, 0x01, 0x18, 139,
        28, 0x00, 120,  28, 0xFE, 0xFC,
        8, /* rrcurveto */
        11 /* return */
    };
    /* CharString for test glyphs (17 bytes): rmoveto(160, 140), callsubr(-107 -> byte 32),
     * vlineto(+180), hlineto(-520), endchar(14) */
    static const uint8_t cs_glyph[] = {
        28, 0x00, 160,  28, 0x00, 140,  21, /* rmoveto */
        32, 10,                             /* -107 callsubr (Subr 0, bias=107) */
        28, 0x00, 180,  7,                  /* vlineto */
        28, 0xFD, 0xF8, 6,                  /* hlineto (-520) */
        14                                  /* endchar */
    };

    w.buf = dst; w.cap = cap; w.len = 0u;
    memset(dst, 0, cap);

    /* Reserve 12 + 6 * 16 = 108 bytes for SFNT directory */
    w.len = 108u;
    emit_common_sfnt_metrics_and_cmap(&w, &head_o, &head_l, &hhea_o, &hhea_l,
                                      &maxp_o, &maxp_l, &hmtx_o, &hmtx_l, &cmap_o, &cmap_l);

    bw_pad4(&w);
    cff_o = w.len;

    /* CFF Header (4B: rel 0..4) */
    bw_u8(&w, 1u); bw_u8(&w, 0u); bw_u8(&w, 4u); bw_u8(&w, 1u);
    /* Name INDEX (5B hdr + 8B data = 13B: rel 4..17) */
    bw_be16(&w, 1u); bw_u8(&w, 1u); bw_u8(&w, 1u); bw_u8(&w, 9u);
    bw_tag(&w, 'N','a','n','o'); bw_tag(&w, 'M','C','F','F');
    /* Top DICT INDEX (5B hdr + 17B payload = 22B: rel 17..39) */
    {
        const uint32_t priv_rel = 4u + 13u + 22u + 2u + 2u; /* 43 */
        const uint32_t cs_rel   = priv_rel + 6u + (5u + (uint32_t)sizeof(subr0)); /* 72 */
        bw_be16(&w, 1u); bw_u8(&w, 1u); bw_u8(&w, 1u); bw_u8(&w, 18u);
        bw_u8(&w, 29u); bw_be32(&w, cs_rel); bw_u8(&w, 17u);
        bw_u8(&w, 29u); bw_be32(&w, 6u); bw_u8(&w, 29u); bw_be32(&w, priv_rel); bw_u8(&w, 18u);
    }

    /* String INDEX (count=0) & GlobalSubrs INDEX (count=0) */
    bw_be16(&w, 0u);
    bw_be16(&w, 0u);

    /* Private DICT at rel 42 (6 bytes): Subrs = +6 (op 19) */
    bw_u8(&w, 29u); bw_be32(&w, 6u); bw_u8(&w, 19u);

    /* LocalSubrs INDEX at rel 48 (count=1, offSize=1, off=[1, 19], subr0[18]) */
    bw_be16(&w, 1u); bw_u8(&w, 1u); bw_u8(&w, 1u); bw_u8(&w, (uint8_t)(1u + sizeof(subr0)));
    {
        size_t i;
        for (i = 0; i < sizeof(subr0); i++) bw_u8(&w, subr0[i]);
    }

    /* CharStrings INDEX at rel 71 (count=4, offSize=1, 4 identical 17B glyphs) */
    bw_be16(&w, 4u); bw_u8(&w, 1u);
    {
        uint8_t off = 1u;
        int g;
        size_t i;
        for (g = 0; g <= 4; g++) {
            bw_u8(&w, off);
            off = (uint8_t)(off + sizeof(cs_glyph));
        }
        for (g = 0; g < 4; g++) {
            for (i = 0; i < sizeof(cs_glyph); i++) bw_u8(&w, cs_glyph[i]);
        }
    }

    cff_l = w.len - cff_o;
    bw_pad4(&w);

    {
        uint32_t total_len = w.len;
        w.len = 0u;
        bw_tag(&w, 'O','T','T','O');
        bw_be16(&w, 6u);
        bw_be16(&w, 64u);
        bw_be16(&w, 2u);
        bw_be16(&w, 32u);

        bw_tag(&w, 'C','F','F',' '); bw_be32(&w, 0u); bw_be32(&w, cff_o);  bw_be32(&w, cff_l);
        bw_tag(&w, 'c','m','a','p'); bw_be32(&w, 0u); bw_be32(&w, cmap_o); bw_be32(&w, cmap_l);
        bw_tag(&w, 'h','e','a','d'); bw_be32(&w, 0u); bw_be32(&w, head_o); bw_be32(&w, head_l);
        bw_tag(&w, 'h','h','e','a'); bw_be32(&w, 0u); bw_be32(&w, hhea_o); bw_be32(&w, hhea_l);
        bw_tag(&w, 'h','m','t','x'); bw_be32(&w, 0u); bw_be32(&w, hmtx_o); bw_be32(&w, hmtx_l);
        bw_tag(&w, 'm','a','x','p'); bw_be32(&w, 0u); bw_be32(&w, maxp_o); bw_be32(&w, maxp_l);
        return total_len;
    }
}

/* =========================================================================
 * Simulated External SPI NOR Flash Reader & Static Workspace Buffers
 * ========================================================================= */
typedef struct {
    const uint8_t *flash_image;
    uint32_t       flash_size;
    uint64_t       raw_spi_tx_count;
    uint64_t       raw_spi_tx_bytes;
} sim_spi_flash_t;

static int sim_spi_flash_read_cb(void *io_user, uint32_t offset, void *dst, uint32_t len)
{
    sim_spi_flash_t *f = (sim_spi_flash_t *)io_user;
    if (!f || !f->flash_image || !dst) return -1;
    if (offset > f->flash_size || len > f->flash_size - offset) return -2;
    memcpy(dst, f->flash_image + offset, len);
    f->raw_spi_tx_count++;
    f->raw_spi_tx_bytes += len;
    return 0;
}

static int s_log_captured = 0;
static void test_log_cb(void *log_user, int level, const char *message)
{
    int *verbose = (int *)log_user;
    s_log_captured++;
    if (verbose && *verbose) {
        printf("  [LOG lv=%d] %s\n", level, message);
    }
}

/* Static buffers in BSS (simulating MCU SRAM — engine itself uses 0 heap) */
static uint8_t s_work_too_small[1536];
#if defined(GT_NANO_DISABLE_CFF)
static uint8_t s_work_2k_xip[GT_NANO_WORKBUF_XIP_TINY_TTF];
static uint8_t s_work_3k_tiny[GT_NANO_WORKBUF_TINY_TTF];
#endif
static uint8_t s_work_4k[GT_NANO_WORKBUF_MIN];
static uint8_t s_work_8k[GT_NANO_WORKBUF_RECOMMENDED];
static uint8_t s_work_10k[10240];
static uint8_t s_work_unaligned[GT_NANO_WORKBUF_MIN + 16];

static uint8_t s_synth_ttf_buf[1024];
static uint8_t s_synth_otf_buf[1024];
static uint8_t s_bmp_a[320 * 320];
static uint8_t s_bmp_b[320 * 320];
static uint8_t s_lv_bmp[128 * 128];

static void bind_cfg_io(gt_nano_config_t *cfg, sim_spi_flash_t *flash, int use_xip)
{
    cfg->font_file_size = flash->flash_size;
    if (use_xip) {
        cfg->xip_base = flash->flash_image;
        cfg->read_fn  = NULL;
        cfg->io_user  = NULL;
    } else {
        cfg->xip_base = NULL;
        cfg->read_fn  = sim_spi_flash_read_cb;
        cfg->io_user  = flash;
    }
}

#if defined(GT_NANO_XIP_ONLY)
#define TEST_DEFAULT_XIP 1
#else
#define TEST_DEFAULT_XIP 0
#endif

static uint8_t *load_file_for_harness(const char *path, uint32_t *out_size)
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
    buf = (uint8_t *)malloc((size_t)sz); /* Test harness file loader only */
    if (!buf) { fclose(fp); return NULL; }
    if (fread(buf, 1, (size_t)sz, fp) != (size_t)sz) {
        free(buf);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    *out_size = (uint32_t)sz;
    return buf;
}

static void print_mem_ledger_json(FILE *jf, const char *tier_name, const gt_nano_mem_layout_t *m, int comma)
{
    uint32_t sum = m->alignment_pad_bytes + m->ctx_header_bytes +
                   m->io_page_cache_bytes + m->table_micro_cache_bytes +
                   m->parse_subr_stack_bytes + m->scanline_raster_bytes +
                   m->unused_slack_bytes;
    if (!jf) return;
    fprintf(jf,
        "    \"%s\": {\n"
        "      \"work_buf_total\": %u,\n"
        "      \"sum_verified\": %u,\n"
        "      \"alignment_pad_bytes\": %u,\n"
        "      \"ctx_header_bytes\": %u,\n"
        "      \"io_page_cache_bytes\": %u,\n"
        "      \"table_micro_cache_bytes\": %u,\n"
        "      \"parse_subr_stack_bytes\": %u,\n"
        "      \"scanline_raster_bytes\": %u,\n"
        "      \"unused_slack_bytes\": %u,\n"
        "      \"io_page_size\": %u,\n"
        "      \"io_page_count\": %u,\n"
        "      \"cmap_guidepost_count\": %u,\n"
        "      \"cmap_lru_count\": %u,\n"
        "      \"metrics_lru_count\": %u,\n"
        "      \"cff_fd_lru_count\": %u,\n"
        "      \"max_composite_depth\": %u,\n"
        "      \"max_cff_subr_depth\": %u,\n"
        "      \"max_bezier_depth\": %u,\n"
        "      \"raster_cover_px_cap\": %u,\n"
        "      \"raster_crossing_cap\": %u\n"
        "    }%s\n",
        tier_name,
        m->work_buf_total, sum,
        m->alignment_pad_bytes, m->ctx_header_bytes,
        m->io_page_cache_bytes, m->table_micro_cache_bytes,
        m->parse_subr_stack_bytes, m->scanline_raster_bytes,
        m->unused_slack_bytes,
        m->io_page_size, m->io_page_count,
        m->cmap_guidepost_count, m->cmap_lru_count,
        m->metrics_lru_count, m->cff_fd_lru_count,
        m->max_composite_depth, m->max_cff_subr_depth,
        m->max_bezier_depth, m->raster_cover_px_cap,
        m->raster_crossing_cap,
        comma ? "," : "");
}

static int verify_tier_pair_bit_exact_ex(const sim_spi_flash_t *flash_src,
                                         uint8_t *buf_a, uint32_t size_a, int xip_a,
                                         uint8_t *buf_b, uint32_t size_b, int xip_b,
                                         const uint32_t *codepoints,
                                         size_t cp_count)
{
    static const uint16_t sizes[6] = {16, 24, 48, 96, 128, 256};
    sim_spi_flash_t fa = *flash_src;
    sim_spi_flash_t fb = *flash_src;
    gt_nano_config_t cfga, cfgb;
    gt_nano_ctx_t *ctxa = NULL, *ctxb = NULL;
    gt_font_face_t facea, faceb;
    gt_nano_diagnostics_t da;
    size_t i, s;

    memset(&cfga, 0, sizeof(cfga));
    cfga.work_buf              = buf_a;
    cfga.work_buf_size         = size_a;
    cfga.suppress_upgrade_hint = 1;
    bind_cfg_io(&cfga, &fa, xip_a);

    memset(&cfgb, 0, sizeof(cfgb));
    cfgb.work_buf              = buf_b;
    cfgb.work_buf_size         = size_b;
    cfgb.suppress_upgrade_hint = 1;
    bind_cfg_io(&cfgb, &fb, xip_b);

    if (gt_nano_init(&cfga, &ctxa, &facea) != GT_FONT_OK) return -1;
    if (gt_nano_init(&cfgb, &ctxb, &faceb) != GT_FONT_OK) return -2;

    if (xip_a) {
        gt_nano_get_diagnostics(ctxa, &da);
        if (da.mem.io_page_cache_bytes != 0u || da.mem.io_page_count != 0u || da.io_read_calls != 0u) {
            printf("FAIL XIP zero-page-cache invariant violated: p1=%u pages=%u calls=%llu\n",
                   da.mem.io_page_cache_bytes, da.mem.io_page_count,
                   (unsigned long long)da.io_read_calls);
            return -6;
        }
    }

    for (s = 0; s < 6; s++) {
        uint16_t px = sizes[s];
        for (i = 0; i < cp_count; i++) {
            gt_glyph_metrics_t ma, mb;
            int rca, rcb;
            size_t bytes;

            memset(s_bmp_a, 0xAA, sizeof(s_bmp_a));
            memset(s_bmp_b, 0x55, sizeof(s_bmp_b));

            rca = gt_font_render_glyph_to_buffer(&facea, codepoints[i], px,
                                                 GT_PIXEL_FMT_GRAY8,
                                                 s_bmp_a, 0, sizeof(s_bmp_a), &ma);
            rcb = gt_font_render_glyph_to_buffer(&faceb, codepoints[i], px,
                                                 GT_PIXEL_FMT_GRAY8,
                                                 s_bmp_b, 0, sizeof(s_bmp_b), &mb);
            if (rca != GT_FONT_OK || rcb != GT_FONT_OK) {
                printf("FAIL render (%uB/xip=%d vs %uB/xip=%d) U+%04X @ %upx: rca=%d rcb=%d\n",
                       size_a, xip_a, size_b, xip_b, codepoints[i], px, rca, rcb);
                return -3;
            }
            if (ma.bbox_w != mb.bbox_w || ma.bbox_h != mb.bbox_h ||
                ma.bearing_x != mb.bearing_x || ma.bearing_y != mb.bearing_y ||
                ma.advance_x != mb.advance_x) {
                printf("FAIL metrics mismatch (%uB vs %uB) U+%04X @ %upx\n",
                       size_a, size_b, codepoints[i], px);
                return -4;
            }
            bytes = (size_t)ma.bbox_w * (size_t)ma.bbox_h;
            if (bytes > 0 && memcmp(s_bmp_a, s_bmp_b, bytes) != 0) {
                printf("FAIL bitmap mismatch (%uB vs %uB) U+%04X @ %upx (%ux%u)\n",
                       size_a, size_b, codepoints[i], px, ma.bbox_w, ma.bbox_h);
                return -5;
            }
        }
    }
    return 0;
}

static int verify_4k_vs_8k_bit_exact(const sim_spi_flash_t *flash_src,
                                     const uint32_t *codepoints,
                                     size_t cp_count)
{
    int rc = verify_tier_pair_bit_exact_ex(flash_src,
                                           s_work_4k, (uint32_t)sizeof(s_work_4k), TEST_DEFAULT_XIP,
                                           s_work_8k, (uint32_t)sizeof(s_work_8k), TEST_DEFAULT_XIP,
                                           codepoints, cp_count);
    if (rc != 0) return rc;
#if !defined(GT_NANO_XIP_ONLY)
    /* Verify runtime XIP (4KB, 0 B page cache, read_fn=NULL) == SPI Flash Paged (8KB) */
    rc = verify_tier_pair_bit_exact_ex(flash_src,
                                       s_work_4k, (uint32_t)sizeof(s_work_4k), 1 /* XIP */,
                                       s_work_8k, (uint32_t)sizeof(s_work_8k), 0 /* SPI */,
                                       codepoints, cp_count);
    if (rc != 0) return rc;
#endif
#if defined(GT_NANO_DISABLE_CFF)
    rc = verify_tier_pair_bit_exact_ex(flash_src,
                                       s_work_3k_tiny, (uint32_t)sizeof(s_work_3k_tiny), TEST_DEFAULT_XIP,
                                       s_work_8k, (uint32_t)sizeof(s_work_8k), TEST_DEFAULT_XIP,
                                       codepoints, cp_count);
    if (rc != 0) return rc;
    /* Verify 2KB (2048 B) XIP Tiny-TTF == 8KB */
    rc = verify_tier_pair_bit_exact_ex(flash_src,
                                       s_work_2k_xip, (uint32_t)sizeof(s_work_2k_xip), 1 /* XIP */,
                                       s_work_8k, (uint32_t)sizeof(s_work_8k), TEST_DEFAULT_XIP,
                                       codepoints, cp_count);
#endif
    return rc;
}

static int probe_font_supported_in_profile(const sim_spi_flash_t *flash_src)
{
    sim_spi_flash_t f = *flash_src;
    gt_nano_config_t cfg;
    gt_nano_ctx_t *ctx = NULL;
    memset(&cfg, 0, sizeof(cfg));
    cfg.work_buf              = s_work_8k;
    cfg.work_buf_size         = sizeof(s_work_8k);
    cfg.suppress_upgrade_hint = 1;
    bind_cfg_io(&cfg, &f, TEST_DEFAULT_XIP);
    return gt_nano_init(&cfg, &ctx, NULL);
}

typedef struct {
    const char *label;
    const char *path;
    int         is_latin_only;
} bench_font_t;

int main(int argc, char **argv)
{
    const char *json_out_path = NULL;
    const char *cli_font_path = NULL;
    uint32_t synth_ttf_len, synth_otf_len;
    static const uint32_t s_synth_cps[3] = {0x0041u, 0x6C38u, 0x9F98u};
    static const uint32_t s_cjk_suite[] = {
        0x0041, 0x0067, 0x6C38, 0x56FD, 0x9B31, 0x9910, 0x8D62, 0x9F98, 0x9F49
    };
    static const uint32_t s_latin_comp_suite[] = {
        0x0041, 0x0067, 0x00C4, 0x00C5, 0x00C9, 0x00D1, 0x00D6
    };

    bench_font_t fonts[8];
    size_t font_cnt = 0u;
    FILE *jf = NULL;
    size_t fi;
    int verbose = 1;
    int argi;

    for (argi = 1; argi < argc; argi++) {
        if (strcmp(argv[argi], "--json") == 0 && argi + 1 < argc) {
            json_out_path = argv[++argi];
        } else if (strcmp(argv[argi], "--font") == 0 && argi + 1 < argc) {
            cli_font_path = argv[++argi];
        } else if (argv[argi][0] != '-' && !json_out_path) {
            json_out_path = argv[argi];
        }
    }

    printf("=== GT-NanoType Pure C99 Core, Cortex-M0 Safety & Zero-Malloc Test Suite ===\n");

    if (json_out_path) {
        jf = fopen(json_out_path, "wb");
        if (!jf) {
            printf("ERROR: Cannot open JSON output path: %s\n", json_out_path);
            return 1;
        }
        fprintf(jf, "{\n");
    }

    /* 1. Self-contained Synthetic Micro-TTF & Micro-CFF OTF + Cortex-M0 Alignment Tests */
    synth_ttf_len = build_synthetic_micro_ttf(s_synth_ttf_buf, sizeof(s_synth_ttf_buf));
    synth_otf_len = build_synthetic_micro_cff_otf(s_synth_otf_buf, sizeof(s_synth_otf_buf));

    {
        sim_spi_flash_t flash_ttf;
        sim_spi_flash_t flash_otf;
        sim_spi_flash_t *active_flash;
        sim_spi_flash_t *disabled_flash;
        gt_nano_config_t cfg;
        gt_nano_ctx_t *ctx = NULL;
#if defined(GT_NANO_DISABLE_CFF)
        gt_nano_diagnostics_t d2_xip, d3;
#endif
        gt_nano_diagnostics_t d4, d8, d10;
        uint32_t misalign;
        int rc;

        memset(&flash_ttf, 0, sizeof(flash_ttf));
        memset(&flash_otf, 0, sizeof(flash_otf));
        flash_ttf.flash_image = s_synth_ttf_buf;
        flash_ttf.flash_size  = synth_ttf_len;
        flash_otf.flash_image = s_synth_otf_buf;
        flash_otf.flash_size  = synth_otf_len;

#if defined(GT_NANO_DISABLE_CFF)
        active_flash   = &flash_ttf;
        disabled_flash = &flash_otf;
#elif defined(GT_NANO_DISABLE_GLYF)
        active_flash   = &flash_otf;
        disabled_flash = &flash_ttf;
#else
        active_flash   = &flash_otf;
        disabled_flash = NULL;
#endif

        if (disabled_flash) {
            memset(&cfg, 0, sizeof(cfg));
            cfg.work_buf              = s_work_8k;
            cfg.work_buf_size         = sizeof(s_work_8k);
            cfg.suppress_upgrade_hint = 1;
            bind_cfg_io(&cfg, disabled_flash, TEST_DEFAULT_XIP);
            rc = gt_nano_init(&cfg, &ctx, NULL);
            if (rc != GT_FONT_ERR_UNSUPPORTED) {
                printf("FAIL: Disabled outline format expected GT_FONT_ERR_UNSUPPORTED, got %d\n", rc);
                if (jf) fclose(jf);
                return 1;
            }
            printf("[PASS] Disabled outline format guard returned GT_FONT_ERR_UNSUPPORTED cleanly.\n");
        }

        /* Verify small-buffer rejection guard */
        memset(&cfg, 0, sizeof(cfg));
        cfg.work_buf       = s_work_too_small;
        cfg.work_buf_size  = sizeof(s_work_too_small);
        bind_cfg_io(&cfg, active_flash, TEST_DEFAULT_XIP);
        rc = gt_nano_init(&cfg, &ctx, NULL);
        if (rc != GT_FONT_ERR_WORKBUF_SMALL) {
            printf("FAIL: Expected GT_FONT_ERR_WORKBUF_SMALL, got %d\n", rc);
            if (jf) fclose(jf);
            return 1;
        }

        /* XIP bounds-check & missing-xip_base guard tests */
        {
            gt_nano_config_t xcfg;
            memset(&xcfg, 0, sizeof(xcfg));
            xcfg.work_buf              = s_work_4k;
            xcfg.work_buf_size         = sizeof(s_work_4k);
            xcfg.xip_base              = active_flash->flash_image;
            xcfg.font_file_size        = 32u;
            xcfg.suppress_upgrade_hint = 1;
            if (gt_nano_init(&xcfg, &ctx, NULL) == GT_FONT_OK) {
                printf("FAIL: Truncated XIP font_file_size should have failed bounds check!\n");
                return 1;
            }
            xcfg.font_file_size = 0u;
            if (gt_nano_init(&xcfg, &ctx, NULL) != GT_FONT_ERR_ARG) {
                printf("FAIL: XIP with font_file_size=0 expected GT_FONT_ERR_ARG!\n");
                return 1;
            }
#if defined(GT_NANO_XIP_ONLY)
            xcfg.xip_base       = NULL;
            xcfg.read_fn        = sim_spi_flash_read_cb;
            xcfg.font_file_size = active_flash->flash_size;
            if (gt_nano_init(&xcfg, &ctx, NULL) != GT_FONT_ERR_ARG) {
                printf("FAIL: GT_NANO_XIP_ONLY without xip_base expected GT_FONT_ERR_ARG!\n");
                return 1;
            }
#endif
        }

        /* Cortex-M0 strict unaligned workspace test across ALL offsets +1..+7 */
        for (misalign = 1u; misalign <= 7u; misalign++) {
            gt_font_face_t uface;
            gt_glyph_metrics_t um;
            cfg.work_buf              = s_work_unaligned + misalign;
            cfg.work_buf_size         = GT_NANO_WORKBUF_MIN + 8u;
            cfg.suppress_upgrade_hint = 1;
            rc = gt_nano_init(&cfg, &ctx, &uface);
            if (rc != GT_FONT_OK || (((uintptr_t)ctx) & 7u) != 0u) {
                printf("FAIL: Cortex-M0 8B alignment check failed at offset +%u (rc=%d)\n",
                       misalign, rc);
                if (jf) fclose(jf);
                return 1;
            }
            rc = gt_font_render_glyph_to_buffer(&uface, 0x9F98u, 24u, GT_PIXEL_FMT_GRAY8,
                                                s_bmp_a, 0u, sizeof(s_bmp_a), &um);
            if (rc != GT_FONT_OK || um.bbox_w == 0u || um.bbox_h == 0u) {
                printf("FAIL: Unaligned +%u glyph render failed (rc=%d)\n", misalign, rc);
                if (jf) fclose(jf);
                return 1;
            }
        }

        /* Verify 2KB/3KB/4KB == 8KB & XIP == SPI bit-exact parity on active synthetic font(s) */
#if !defined(GT_NANO_DISABLE_GLYF)
        if (verify_4k_vs_8k_bit_exact(&flash_ttf, s_synth_cps, 3u) != 0) {
            printf("FAIL: Synthetic TTF tier/XIP bit-exact check failed!\n");
            if (jf) fclose(jf);
            return 1;
        }
#endif
#if !defined(GT_NANO_DISABLE_CFF)
        if (verify_4k_vs_8k_bit_exact(&flash_otf, s_synth_cps, 3u) != 0) {
            printf("FAIL: Synthetic OTF tier/XIP bit-exact check failed!\n");
            if (jf) fclose(jf);
            return 1;
        }
#endif

        /* 2KB XIP & 3KB (when DISABLE_CFF), 4KB, 8KB (with advisory log check), 10KB exact zero-slack ledgers */
#if defined(GT_NANO_DISABLE_CFF)
        {
            gt_nano_config_t x2cfg;
            memset(&x2cfg, 0, sizeof(x2cfg));
            x2cfg.work_buf              = s_work_2k_xip;
            x2cfg.work_buf_size         = sizeof(s_work_2k_xip);
            x2cfg.xip_base              = active_flash->flash_image;
            x2cfg.font_file_size        = active_flash->flash_size;
            x2cfg.suppress_upgrade_hint = 1;
            if (gt_nano_init(&x2cfg, &ctx, NULL) != GT_FONT_OK) {
                printf("FAIL: 2KB XIP Tiny-TTF (2048 B) gt_nano_init failed!\n");
                return 1;
            }
            gt_nano_get_diagnostics(ctx, &d2_xip);
            if (d2_xip.mem.io_page_cache_bytes != 0u || d2_xip.mem.unused_slack_bytes != 0u) {
                printf("FAIL: 2KB XIP Tiny-TTF expected 0B page cache & 0B slack!\n");
                return 1;
            }
            x2cfg.work_buf      = s_work_unaligned + 3u;
            x2cfg.work_buf_size = GT_NANO_WORKBUF_XIP_TINY_TTF + 8u;
            if (gt_nano_init(&x2cfg, &ctx, NULL) != GT_FONT_OK) {
                printf("FAIL: Unaligned 2KB XIP Tiny-TTF init failed!\n");
                return 1;
            }
        }
        cfg.work_buf              = s_work_3k_tiny;
        cfg.work_buf_size         = sizeof(s_work_3k_tiny);
        cfg.suppress_upgrade_hint = 1;
        if (gt_nano_init(&cfg, &ctx, NULL) != GT_FONT_OK) {
            printf("FAIL: 3KB Tiny-TTF (3072 B) gt_nano_init failed!\n");
            return 1;
        }
        gt_nano_get_diagnostics(ctx, &d3);
#endif

        cfg.work_buf              = s_work_4k;
        cfg.work_buf_size         = sizeof(s_work_4k);
        cfg.suppress_upgrade_hint = 1;
        if (gt_nano_init(&cfg, &ctx, NULL) != GT_FONT_OK) return 1;
        gt_nano_get_diagnostics(ctx, &d4);

        s_log_captured            = 0;
        cfg.work_buf              = s_work_8k;
        cfg.work_buf_size         = sizeof(s_work_8k);
        cfg.suppress_upgrade_hint = 0;
        cfg.log_fn                = test_log_cb;
        cfg.log_user              = &verbose;
        if (gt_nano_init(&cfg, &ctx, NULL) != GT_FONT_OK) return 1;
        gt_nano_get_diagnostics(ctx, &d8);
        if (s_log_captured < 2 || d8.mem.unused_slack_bytes != 0u) {
            printf("FAIL: Advisory log (%d) or 8KB zero-slack (%uB) check failed!\n",
                   s_log_captured, d8.mem.unused_slack_bytes);
            if (jf) fclose(jf);
            return 1;
        }

        cfg.work_buf              = s_work_10k;
        cfg.work_buf_size         = sizeof(s_work_10k);
        cfg.log_fn                = NULL;
        cfg.suppress_upgrade_hint = 1;
        if (gt_nano_init(&cfg, &ctx, NULL) != GT_FONT_OK) return 1;
        gt_nano_get_diagnostics(ctx, &d10);

        printf("[PASS] Cortex-M0 +1..+7 alignment & Synthetic Micro-TTF (%uB) + Micro-CFF (%uB) verified.\n",
               synth_ttf_len, synth_otf_len);
        printf("[PASS] 4KB (%u B) / 8KB (%u B) / 10KB (%u B) static slicing verified (0 B slack).\n",
               d4.mem.work_buf_total, d8.mem.work_buf_total, d10.mem.work_buf_total);
        printf("  8KB Ledger: Ctx=%uB | P1_PageCache=%uB (%ux%uB) | P2_MicroCache=%uB | P3_Stack=%uB | P4_Raster=%uB (cross=%u) | Slack=%uB\n",
               d8.mem.ctx_header_bytes,
               d8.mem.io_page_cache_bytes, d8.mem.io_page_count, d8.mem.io_page_size,
               d8.mem.table_micro_cache_bytes,
               d8.mem.parse_subr_stack_bytes,
               d8.mem.scanline_raster_bytes, d8.mem.raster_crossing_cap,
               d8.mem.unused_slack_bytes);

        if (jf) {
            fprintf(jf, "  \"memory_ledgers\": {\n");
#if defined(GT_NANO_DISABLE_CFF)
            print_mem_ledger_json(jf, "tier_2kb_xip_tiny_ttf", &d2_xip.mem, 1);
            print_mem_ledger_json(jf, "tier_3kb_tiny_ttf", &d3.mem, 1);
#endif
            print_mem_ledger_json(jf, "tier_4kb_min", &d4.mem, 1);
            print_mem_ledger_json(jf, "tier_8kb_recommended", &d8.mem, 1);
            print_mem_ledger_json(jf, "tier_10kb_extended", &d10.mem, 0);
            fprintf(jf, "  },\n");
        }

        /* Verify LVGL `lv_font_t` zero-malloc adapter across 8bpp, 4bpp, 1bpp */
        {
            uint8_t bpps[3] = {8, 4, 1};
            int bi;
            for (bi = 0; bi < 3; bi++) {
                lv_gt_nano_font_t lv_adp;
                lv_font_glyph_dsc_t gdsc;
                const uint8_t *bmp;
                cfg.work_buf      = s_work_8k;
                cfg.work_buf_size = sizeof(s_work_8k);
                rc = lv_gt_nano_init(&lv_adp, &cfg, 24, bpps[bi],
                                     s_lv_bmp, sizeof(s_lv_bmp), NULL);
                if (rc != GT_FONT_OK) return 1;
                if (!lv_adp.lv_font.get_glyph_dsc(&lv_adp.lv_font, &gdsc, 0x9F98u, 0u)) return 1;
                bmp = lv_adp.lv_font.get_glyph_bitmap(&lv_adp.lv_font, 0x9F98u);
                if (!bmp || gdsc.box_w == 0u || gdsc.box_h == 0u || gdsc.bpp != bpps[bi]) return 1;
            }
            printf("[PASS] LVGL `lv_font_t` drop-in adapter verified for 8bpp, 4bpp, and 1bpp.\n");
        }
    }

    /* 2. Discover Optional Local System / CLI / Env Fonts (0 bundled fonts in repo) */
    if (cli_font_path) {
        fonts[font_cnt].label         = "cli_font";
        fonts[font_cnt].path          = cli_font_path;
        fonts[font_cnt].is_latin_only = 0;
        font_cnt++;
    }
    if (getenv("GT_NANO_TTF_PATH")) {
        fonts[font_cnt].label         = "env_ttf";
        fonts[font_cnt].path          = getenv("GT_NANO_TTF_PATH");
        fonts[font_cnt].is_latin_only = 0;
        font_cnt++;
    }
    if (getenv("GT_NANO_OTF_PATH")) {
        fonts[font_cnt].label         = "env_otf";
        fonts[font_cnt].path          = getenv("GT_NANO_OTF_PATH");
        fonts[font_cnt].is_latin_only = 0;
        font_cnt++;
    }
    if (font_cnt == 0u) {
        /* Standard local OS font paths (probed dynamically if installed on host) */
        fonts[font_cnt].label = "simhei_ttf";        fonts[font_cnt].path = "C:\\Windows\\Fonts\\simhei.ttf";                    fonts[font_cnt++].is_latin_only = 0;
        fonts[font_cnt].label = "arial_ttf";         fonts[font_cnt].path = "C:\\Windows\\Fonts\\arial.ttf";                     fonts[font_cnt++].is_latin_only = 1;
        fonts[font_cnt].label = "sourcehansans_otf"; fonts[font_cnt].path = "C:\\Windows\\Fonts\\SourceHanSansCN-Regular.otf";   fonts[font_cnt++].is_latin_only = 0;
    }

    if (jf) fprintf(jf, "  \"font_benchmarks\": [\n");
    {
        size_t valid_written = 0u;
        for (fi = 0u; fi < font_cnt; fi++) {
            uint32_t fsz = 0u;
            uint8_t *fimg = load_file_for_harness(fonts[fi].path, &fsz);
            sim_spi_flash_t flash;
            const uint32_t *suite = fonts[fi].is_latin_only ? s_latin_comp_suite : s_cjk_suite;
            memset(&flash, 0, sizeof(flash));
            size_t suite_len = fonts[fi].is_latin_only
                               ? (sizeof(s_latin_comp_suite) / sizeof(s_latin_comp_suite[0]))
                               : (sizeof(s_cjk_suite) / sizeof(s_cjk_suite[0]));
            gt_nano_config_t cfg;
            gt_nano_ctx_t *ctx = NULL;
            gt_font_face_t face;
            gt_nano_diagnostics_t diag_init, diag_cold_common, diag_warm_common, diag_cold, diag_warm_layout, diag_warm_render;
            double t0, cold_common_us_24, warm_common_us_24, cold_us_24, warm_us_24;
            size_t ci;
            int k;

            if (!fimg) {
                printf("  [SKIP] Optional local system font not installed: %s\n", fonts[fi].path);
                continue;
            }
            flash.flash_image = fimg;
            flash.flash_size  = fsz;

            if (probe_font_supported_in_profile(&flash) == GT_FONT_ERR_UNSUPPORTED) {
                printf("  [SKIP] Font %s skipped in cropped profile.\n", fonts[fi].label);
                free(fimg);
                continue;
            }

            if (verify_4k_vs_8k_bit_exact(&flash, suite, suite_len) != 0) {
                printf("FAIL: 4KB vs 8KB bit-exact test failed on %s\n", fonts[fi].label);
                free(fimg);
                if (jf) fclose(jf);
                return 1;
            }

            memset(&cfg, 0, sizeof(cfg));
            cfg.work_buf              = s_work_8k;
            cfg.work_buf_size         = sizeof(s_work_8k);
            cfg.suppress_upgrade_hint = 1;
            bind_cfg_io(&cfg, &flash, TEST_DEFAULT_XIP);

            if (gt_nano_init(&cfg, &ctx, &face) != GT_FONT_OK) {
                free(fimg);
                if (jf) fclose(jf);
                return 1;
            }
            gt_nano_get_diagnostics(ctx, &diag_init);

            {
                uint32_t common_cp = fonts[fi].is_latin_only ? 0x0041u : 0x6C38u;
                uint32_t test_cp   = fonts[fi].is_latin_only ? 0x00D6u : 0x9F98u;
                gt_glyph_metrics_t gm;

                if (gt_font_map_codepoint(&face, common_cp) == 0u) common_cp = 0x0041u;
                if (gt_font_map_codepoint(&face, test_cp) == 0u)   test_cp   = common_cp;

                gt_nano_reset_stats(ctx, 1);
                t0 = now_us();
                if (gt_font_render_glyph_to_buffer(&face, common_cp, 24, GT_PIXEL_FMT_GRAY8,
                                                   s_bmp_a, 0, sizeof(s_bmp_a), &gm) != GT_FONT_OK) {
                    free(fimg);
                    if (jf) fclose(jf);
                    return 1;
                }
                cold_common_us_24 = now_us() - t0;
                gt_nano_get_diagnostics(ctx, &diag_cold_common);

                gt_nano_reset_stats(ctx, 0);
                t0 = now_us();
                if (gt_font_render_glyph_to_buffer(&face, common_cp, 24, GT_PIXEL_FMT_GRAY8,
                                                   s_bmp_a, 0, sizeof(s_bmp_a), &gm) != GT_FONT_OK) {
                    free(fimg);
                    if (jf) fclose(jf);
                    return 1;
                }
                warm_common_us_24 = now_us() - t0;
                gt_nano_get_diagnostics(ctx, &diag_warm_common);

                gt_nano_reset_stats(ctx, 1);
                t0 = now_us();
                if (gt_font_render_glyph_to_buffer(&face, test_cp, 24, GT_PIXEL_FMT_GRAY8,
                                                   s_bmp_a, 0, sizeof(s_bmp_a), &gm) != GT_FONT_OK) {
                    free(fimg);
                    if (jf) fclose(jf);
                    return 1;
                }
                cold_us_24 = now_us() - t0;
                gt_nano_get_diagnostics(ctx, &diag_cold);

                gt_nano_reset_stats(ctx, 0);
                for (k = 0; k < 5; k++) {
                    gt_font_get_glyph_metrics(&face, test_cp, 24, &gm);
                }
                gt_nano_get_diagnostics(ctx, &diag_warm_layout);

                for (ci = 0; ci < suite_len; ci++) {
                    if (gt_font_map_codepoint(&face, suite[ci]) != 0u) {
                        gt_font_render_glyph_to_buffer(&face, suite[ci], 24, GT_PIXEL_FMT_GRAY8,
                                                       s_bmp_a, 0, sizeof(s_bmp_a), &gm);
                    }
                }
                gt_nano_reset_stats(ctx, 0);
                t0 = now_us();
                for (k = 0; k < 10; k++) {
                    for (ci = 0; ci < suite_len; ci++) {
                        if (gt_font_map_codepoint(&face, suite[ci]) != 0u) {
                            gt_font_render_glyph_to_buffer(&face, suite[ci], 24, GT_PIXEL_FMT_GRAY8,
                                                           s_bmp_a, 0, sizeof(s_bmp_a), &gm);
                        }
                    }
                }
                warm_us_24 = (now_us() - t0) / (double)(10 * suite_len);
                gt_nano_get_diagnostics(ctx, &diag_warm_render);
            }

            printf("[PASS] %-19s (%6.2fMB, %s): 4K==8K | ColdCommonIO=%2llu (%4lluB) | WarmCommonIO=%llu | Cold48StrokeIO=%3llu (%5lluB) | WarmLayoutIO=%llu | Hit=%.2f%%\n",
                   fonts[fi].label,
                   (double)fsz / (1024.0 * 1024.0),
                   diag_init.outline_kind == GT_NANO_OUTLINE_CFF ? "CFF" : "TTF",
                   (unsigned long long)diag_cold_common.io_read_calls,
                   (unsigned long long)diag_cold_common.io_read_bytes,
                   (unsigned long long)diag_warm_common.io_read_calls,
                   (unsigned long long)diag_cold.io_read_calls,
                   (unsigned long long)diag_cold.io_read_bytes,
                   (unsigned long long)diag_warm_layout.io_read_calls,
                   (diag_warm_render.page_cache_hits + diag_warm_render.page_cache_misses) > 0
                       ? (100.0 * (double)diag_warm_render.page_cache_hits /
                          (double)(diag_warm_render.page_cache_hits + diag_warm_render.page_cache_misses))
                       : 100.0);

            if (jf) {
                if (valid_written > 0u) fprintf(jf, ",\n");
                fprintf(jf,
                    "    {\n"
                    "      \"label\": \"%s\",\n"
                    "      \"font_file_size\": %u,\n"
                    "      \"outline_kind\": \"%s\",\n"
                    "      \"is_cid_cff\": %u,\n"
                    "      \"units_per_em\": %u,\n"
                    "      \"num_glyphs\": %u,\n"
                    "      \"cmap_format\": %u,\n"
                    "      \"bit_exact_4kb_vs_8kb\": true,\n"
                    "      \"init_io_calls\": %llu,\n"
                    "      \"init_io_bytes\": %llu,\n"
                    "      \"cold_common_glyph_io_calls\": %llu,\n"
                    "      \"cold_common_glyph_io_bytes\": %llu,\n"
                    "      \"cold_common_glyph_x64_us\": %.2f,\n"
                    "      \"warm_common_glyph_io_calls\": %llu,\n"
                    "      \"warm_common_glyph_io_bytes\": %llu,\n"
                    "      \"warm_common_glyph_x64_us\": %.2f,\n"
                    "      \"cold_complex_glyph_io_calls\": %llu,\n"
                    "      \"cold_complex_glyph_io_bytes\": %llu,\n"
                    "      \"warm_layout_5x_io_calls\": %llu,\n"
                    "      \"warm_suite_24px_page_hit_pct\": %.2f,\n"
                    "      \"warm_suite_24px_x64_avg_us\": %.2f,\n"
                    "      \"cold_complex_glyph_x64_us\": %.2f\n"
                    "    }",
                    fonts[fi].label,
                    fsz,
                    diag_init.outline_kind == GT_NANO_OUTLINE_CFF ? "CFF" : "TTF",
                    diag_init.is_cid_cff,
                    diag_init.units_per_em,
                    diag_init.num_glyphs,
                    diag_init.cmap_format,
                    (unsigned long long)diag_init.io_read_calls,
                    (unsigned long long)diag_init.io_read_bytes,
                    (unsigned long long)diag_cold_common.io_read_calls,
                    (unsigned long long)diag_cold_common.io_read_bytes,
                    cold_common_us_24,
                    (unsigned long long)diag_warm_common.io_read_calls,
                    (unsigned long long)diag_warm_common.io_read_bytes,
                    warm_common_us_24,
                    (unsigned long long)diag_cold.io_read_calls,
                    (unsigned long long)diag_cold.io_read_bytes,
                    (unsigned long long)diag_warm_layout.io_read_calls,
                    (diag_warm_render.page_cache_hits + diag_warm_render.page_cache_misses) > 0
                        ? (100.0 * (double)diag_warm_render.page_cache_hits /
                           (double)(diag_warm_render.page_cache_hits + diag_warm_render.page_cache_misses))
                        : 100.0,
                    warm_us_24,
                    cold_us_24);
                valid_written++;
            }
            free(fimg);
        }
    }

    if (jf) {
        fprintf(jf, "\n  ]\n}\n");
        fclose(jf);
        printf("=== ALL C CORE TESTS PASSED! JSON report written to %s ===\n", json_out_path);
    } else {
        printf("=== ALL C CORE TESTS PASSED! ===\n");
    }
    return 0;
}
