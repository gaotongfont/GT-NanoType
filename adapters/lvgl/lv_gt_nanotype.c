/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Genitop (高通字库)
 *
 * lv_gt_nanotype.c
 * Zero-Malloc LVGL `lv_font_t` Plugin Implementation for GT-NanoType & Genitop HAL
 */
#include "lv_gt_nanotype.h"
#include <string.h>

static gt_pixel_format_t bpp_to_hal_fmt(uint8_t bpp)
{
    if (bpp == 1u) return GT_PIXEL_FMT_MONO1;
    if (bpp == 4u) return GT_PIXEL_FMT_GRAY4;
    return GT_PIXEL_FMT_GRAY8;
}

static bool lv_gt_get_glyph_dsc_cb(const lv_font_t *font,
                                   lv_font_glyph_dsc_t *dsc_out,
                                   uint32_t unicode_letter,
                                   uint32_t unicode_letter_next)
{
    lv_gt_nano_font_t *adp;
    gt_glyph_metrics_t m;
    int rc;

    (void)unicode_letter_next;
    if (!font || !font->dsc || !dsc_out) return false;
    adp = (lv_gt_nano_font_t *)font->dsc;

    memset(dsc_out, 0, sizeof(*dsc_out));
    rc = gt_font_get_glyph_metrics(&adp->face, unicode_letter, adp->px_size, &m);
    if (rc != GT_FONT_OK) {
        if (font->fallback && font->fallback->get_glyph_dsc) {
            return font->fallback->get_glyph_dsc(font->fallback, dsc_out,
                                                 unicode_letter, unicode_letter_next);
        }
        return false;
    }

    dsc_out->resolved_font = font;
    if (adp->adv_is_fp4) {
        /* LVGL v8 convention: 28.4 fixed-point advance (26.6 >> 2) */
        int32_t fp4 = (m.advance_x_fp6 > 0) ? ((m.advance_x_fp6 + 2) / 4) : 0;
        dsc_out->adv_w = (uint16_t)fp4;
    } else {
        dsc_out->adv_w = (uint16_t)(m.advance_x > 0 ? m.advance_x : 0);
    }
    dsc_out->box_w = m.bbox_w;
    dsc_out->box_h = m.bbox_h;
    dsc_out->ofs_x = m.bearing_x;
    /* LVGL `ofs_y` is bottom edge relative to baseline (`bitmap_top - box_h`) */
    dsc_out->ofs_y = (int16_t)(m.bearing_y - (int16_t)m.bbox_h);
    dsc_out->bpp   = adp->bpp;
    dsc_out->is_placeholder = 0u;
    return true;
}

static const uint8_t *lv_gt_get_glyph_bitmap_cb(const lv_font_t *font,
                                                uint32_t unicode_letter)
{
    lv_gt_nano_font_t *adp;
    gt_glyph_metrics_t m;
    int rc;

    if (!font || !font->dsc) return NULL;
    adp = (lv_gt_nano_font_t *)font->dsc;

    if (adp->cached_bmp_valid && adp->cached_bmp_unicode == unicode_letter) {
        return adp->glyph_bmp_buf;
    }

    rc = gt_font_render_glyph_to_buffer(&adp->face,
                                        unicode_letter,
                                        adp->px_size,
                                        bpp_to_hal_fmt(adp->bpp),
                                        adp->glyph_bmp_buf,
                                        0u, /* Tight packed row stride as expected by LVGL */
                                        adp->glyph_bmp_buf_cap,
                                        &m);
    if (rc != GT_FONT_OK) {
        if (font->fallback && font->fallback->get_glyph_bitmap) {
            return font->fallback->get_glyph_bitmap(font->fallback, unicode_letter);
        }
        return NULL;
    }

    adp->cached_bmp_unicode = unicode_letter;
    adp->cached_bmp_valid   = 1u;
    return adp->glyph_bmp_buf;
}

int lv_gt_nano_bind_face(lv_gt_nano_font_t *adapter,
                         const gt_font_face_t *face,
                         uint16_t px_size,
                         uint8_t bpp,
                         uint8_t *static_glyph_bmp_buf,
                         uint32_t static_glyph_bmp_cap)
{
    gt_line_metrics_t lm;
    int rc;

    if (!adapter || !face || !face->drv || !static_glyph_bmp_buf ||
        static_glyph_bmp_cap == 0u || px_size == 0u) {
        return GT_FONT_ERR_ARG;
    }
    if (bpp != 1u && bpp != 4u && bpp != 8u) {
        return GT_FONT_ERR_ARG;
    }

    memset(adapter, 0, sizeof(*adapter));
    adapter->face              = *face;
    adapter->px_size           = px_size;
    adapter->bpp               = bpp;
    adapter->adv_is_fp4        = 1u; /* LVGL v8 default (1/16 px); caller may set 0 for integer */
    adapter->glyph_bmp_buf     = static_glyph_bmp_buf;
    adapter->glyph_bmp_buf_cap = static_glyph_bmp_cap;

    rc = gt_font_get_line_metrics(face, px_size, &lm);
    if (rc != GT_FONT_OK) return rc;

    adapter->lv_font.get_glyph_dsc       = lv_gt_get_glyph_dsc_cb;
    adapter->lv_font.get_glyph_bitmap    = lv_gt_get_glyph_bitmap_cb;
    adapter->lv_font.line_height         = (lv_coord_t)lm.line_height;
    adapter->lv_font.base_line           = (lv_coord_t)(-lm.descender);
    adapter->lv_font.underline_position  = (int8_t)(-((int32_t)(px_size / 10u) + 1));
    adapter->lv_font.underline_thickness = (int8_t)(px_size / 16u + 1u);
    adapter->lv_font.dsc                 = adapter;
    return GT_FONT_OK;
}

int lv_gt_nano_init(lv_gt_nano_font_t *adapter,
                    const gt_nano_config_t *cfg,
                    uint16_t px_size,
                    uint8_t bpp,
                    uint8_t *static_glyph_bmp_buf,
                    uint32_t static_glyph_bmp_cap,
                    gt_nano_ctx_t **out_ctx)
{
    gt_nano_ctx_t *ctx = NULL;
    gt_font_face_t face;
    int rc = gt_nano_init(cfg, &ctx, &face);
    if (rc != GT_FONT_OK) return rc;
    if (out_ctx) *out_ctx = ctx;

    return lv_gt_nano_bind_face(adapter, &face, px_size, bpp,
                                static_glyph_bmp_buf, static_glyph_bmp_cap);
}
