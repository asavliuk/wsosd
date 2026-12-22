/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Атлас символів, підготовлений під конкретні розмір і колірний простір виходу,
 * та функції змішування, що малюють його в кадри YUV 4:2:0 або RGBA. */
#ifndef WSOSD_OVERLAY_H
#define WSOSD_OVERLAY_H

#include "wsosd/wsosd.h"

typedef struct {
    float kr, kb;        /* коефіцієнти яскравості */
    int full_range;
} wsosd_yuv_matrix;

typedef struct {
    int cw, ch, count;
    uint8_t  *a;         /* альфа, count * cw * ch              */
    uint8_t  *y;         /* яскравість                          */
    uint16_t *pu, *pv;   /* колір, помножений на альфу         */
    uint8_t  *rgba;      /* RGBA зі звичайною альфою (для прозорого виходу) */
    int16_t  *bbox;      /* x0,y0,x1,y1 для кожного символу; порожній: x0>=x1 */
} wsosd_atlas;

typedef struct {
    uint8_t *data[3];
    int linesize[3];
    int w, h;
    int nv12;            /* 1: площина 1 — перемежовані U та V  */
} wsosd_yuv_frame;

typedef struct {
    uint8_t *data;
    int linesize;
    int w, h;
} wsosd_rgba_frame;

typedef struct {
    int cw, ch;          /* розмір комірки у вихідних пікселях */
    int ox, oy;          /* лівий верхній кут сітки           */
} wsosd_layout;

/* Будує атлас, масштабуючи шрифт (Lanczos3, один раз). */
int  wsosd_atlas_build(wsosd_atlas *at, const wsosd_font *font, int cw, int ch,
                       const wsosd_yuv_matrix *m);
void wsosd_atlas_free(wsosd_atlas *at);

void wsosd_layout_compute(int w, int h, const wsosd_settings *s, wsosd_layout *l);
void wsosd_srt_cell(const wsosd_layout *l, const wsosd_settings *s, int *cw, int *ch);

void wsosd_rgb_to_yuv(const wsosd_yuv_matrix *m, int r, int g, int b, int *y, int *u, int *v);
void wsosd_yuv_fill(wsosd_yuv_frame *f, const wsosd_yuv_matrix *m, const uint8_t rgb[3]);

void wsosd_blend_glyph_yuv(const wsosd_atlas *at, int g, int x, int y, wsosd_yuv_frame *f);
void wsosd_blend_glyph_rgba(const wsosd_atlas *at, int g, int x, int y, wsosd_rgba_frame *f);

/* Малює повний кадр OSD / рядок тексту SRT. Використовується або yuv, або rgba. */
void wsosd_draw_osd(const wsosd_atlas *at, const wsosd_layout *l, const wsosd_osd_frame *of,
                    const uint8_t *mask, wsosd_yuv_frame *yuv, wsosd_rgba_frame *rgba);
void wsosd_draw_text(const wsosd_atlas *at, int x, int y, const char *text,
                     wsosd_yuv_frame *yuv, wsosd_rgba_frame *rgba);

#endif
