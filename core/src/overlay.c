/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
#include "overlay.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* точне x/255 для x у [0, 255*255*4] */
static inline unsigned div255(unsigned x) { return (x + 128 + ((x + 128) >> 8)) >> 8; }

/* ------------------------------------------------------------------ */
/* масштабування Lanczos3 (з помноженою альфою)                       */
/* ------------------------------------------------------------------ */

typedef struct {
    int n_out;
    int taps;
    int *first;     /* перший вхідний відлік для кожного вихідного */
    float *w;       /* n_out * taps ваг                     */
} resample_kernel;

static double lanczos3(double x)
{
    x = fabs(x);
    if (x < 1e-8) return 1.0;
    if (x >= 3.0) return 0.0;
    double px = M_PI * x;
    return 3.0 * sin(px) * sin(px / 3.0) / (px * px);
}

static int kernel_init(resample_kernel *k, int n_in, int n_out)
{
    double ratio = (double)n_in / n_out;
    double scale = ratio > 1.0 ? ratio : 1.0;
    double support = 3.0 * scale;
    k->n_out = n_out;
    k->taps = (int)ceil(support) * 2 + 1;
    k->first = (int *)malloc(sizeof(int) * (size_t)n_out);
    k->w = (float *)calloc((size_t)n_out * (size_t)k->taps, sizeof(float));
    if (!k->first || !k->w) return -1;
    for (int i = 0; i < n_out; i++) {
        double center = (i + 0.5) * ratio - 0.5;
        int first = (int)floor(center - support) + 1;
        double sum = 0;
        float *w = k->w + (size_t)i * k->taps;
        for (int t = 0; t < k->taps; t++) {
            double v = lanczos3((first + t - center) / scale);
            w[t] = (float)v;
            sum += v;
        }
        if (sum != 0)
            for (int t = 0; t < k->taps; t++) w[t] = (float)(w[t] / sum);
        k->first[i] = first;
    }
    return 0;
}

static void kernel_free(resample_kernel *k)
{
    free(k->first);
    free(k->w);
}

/* src: RGBA sw*sh зі звичайною альфою; dst: RGBA dw*dh зі звичайною альфою */
static void resample_rgba(const uint8_t *src, int sw, int sh, uint8_t *dst, int dw, int dh,
                          const resample_kernel *kx, const resample_kernel *ky, float *tmp_in, float *tmp_h)
{
    /* множимо на альфу і переводимо у float */
    for (int i = 0; i < sw * sh; i++) {
        float a = src[i * 4 + 3] / 255.0f;
        tmp_in[i * 4 + 0] = src[i * 4 + 0] * a;
        tmp_in[i * 4 + 1] = src[i * 4 + 1] * a;
        tmp_in[i * 4 + 2] = src[i * 4 + 2] * a;
        tmp_in[i * 4 + 3] = src[i * 4 + 3];
    }
    /* по горизонталі: sw*sh -> dw*sh */
    for (int y = 0; y < sh; y++) {
        for (int x = 0; x < dw; x++) {
            const float *w = kx->w + (size_t)x * kx->taps;
            float acc[4] = {0, 0, 0, 0};
            for (int t = 0; t < kx->taps; t++) {
                if (w[t] == 0.0f) continue;
                int sx = clampi(kx->first[x] + t, 0, sw - 1);
                const float *p = tmp_in + ((size_t)y * sw + sx) * 4;
                acc[0] += p[0] * w[t]; acc[1] += p[1] * w[t];
                acc[2] += p[2] * w[t]; acc[3] += p[3] * w[t];
            }
            memcpy(tmp_h + ((size_t)y * dw + x) * 4, acc, sizeof(acc));
        }
    }
    /* по вертикалі: dw*sh -> dw*dh, ділимо назад на альфу */
    for (int y = 0; y < dh; y++) {
        const float *w = ky->w + (size_t)y * ky->taps;
        for (int x = 0; x < dw; x++) {
            float acc[4] = {0, 0, 0, 0};
            for (int t = 0; t < ky->taps; t++) {
                if (w[t] == 0.0f) continue;
                int sy = clampi(ky->first[y] + t, 0, sh - 1);
                const float *p = tmp_h + ((size_t)sy * dw + x) * 4;
                acc[0] += p[0] * w[t]; acc[1] += p[1] * w[t];
                acc[2] += p[2] * w[t]; acc[3] += p[3] * w[t];
            }
            uint8_t *o = dst + ((size_t)y * dw + x) * 4;
            float a = acc[3];
            if (a < 0.5f) {
                o[0] = o[1] = o[2] = o[3] = 0;
            } else {
                float inv = 255.0f / a;
                o[0] = (uint8_t)clampi((int)lrintf(acc[0] * inv), 0, 255);
                o[1] = (uint8_t)clampi((int)lrintf(acc[1] * inv), 0, 255);
                o[2] = (uint8_t)clampi((int)lrintf(acc[2] * inv), 0, 255);
                o[3] = (uint8_t)clampi((int)lrintf(a), 0, 255);
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* колір                                                               */
/* ------------------------------------------------------------------ */

void wsosd_rgb_to_yuv(const wsosd_yuv_matrix *m, int r, int g, int b, int *y, int *u, int *v)
{
    double R = r / 255.0, G = g / 255.0, B = b / 255.0;
    double kr = m->kr, kb = m->kb, kg = 1.0 - kr - kb;
    double Y = kr * R + kg * G + kb * B;
    double Cb = (B - Y) / (2.0 * (1.0 - kb));
    double Cr = (R - Y) / (2.0 * (1.0 - kr));
    if (m->full_range) {
        *y = clampi((int)lrint(Y * 255.0), 0, 255);
        *u = clampi((int)lrint(128.0 + Cb * 255.0), 0, 255);
        *v = clampi((int)lrint(128.0 + Cr * 255.0), 0, 255);
    } else {
        *y = clampi((int)lrint(16.0 + Y * 219.0), 0, 255);
        *u = clampi((int)lrint(128.0 + Cb * 224.0), 0, 255);
        *v = clampi((int)lrint(128.0 + Cr * 224.0), 0, 255);
    }
}

void wsosd_yuv_fill(wsosd_yuv_frame *f, const wsosd_yuv_matrix *m, const uint8_t rgb[3])
{
    int y, u, v;
    wsosd_rgb_to_yuv(m, rgb[0], rgb[1], rgb[2], &y, &u, &v);
    for (int r = 0; r < f->h; r++) memset(f->data[0] + (size_t)r * f->linesize[0], y, (size_t)f->w);
    int cw = (f->w + 1) / 2, chh = (f->h + 1) / 2;
    for (int r = 0; r < chh; r++) {
        if (f->nv12) {
            uint8_t *p = f->data[1] + (size_t)r * f->linesize[1];
            for (int x = 0; x < cw; x++) { p[2 * x] = (uint8_t)u; p[2 * x + 1] = (uint8_t)v; }
        } else {
            memset(f->data[1] + (size_t)r * f->linesize[1], u, (size_t)cw);
            memset(f->data[2] + (size_t)r * f->linesize[2], v, (size_t)cw);
        }
    }
}

/* ------------------------------------------------------------------ */
/* атлас символів                                                      */
/* ------------------------------------------------------------------ */

int wsosd_atlas_build(wsosd_atlas *at, const wsosd_font *font, int cw, int ch, const wsosd_yuv_matrix *m)
{
    memset(at, 0, sizeof(*at));
    if (cw < 2 || ch < 2) return -1;
    at->cw = cw;
    at->ch = ch;
    at->count = font->count;
    size_t px = (size_t)cw * ch, n = (size_t)font->count;
    at->a = (uint8_t *)malloc(px * n);
    at->y = (uint8_t *)malloc(px * n);
    at->pu = (uint16_t *)malloc(px * n * sizeof(uint16_t));
    at->pv = (uint16_t *)malloc(px * n * sizeof(uint16_t));
    at->rgba = (uint8_t *)malloc(px * n * 4);
    at->bbox = (int16_t *)malloc(n * 4 * sizeof(int16_t));
    if (!at->a || !at->y || !at->pu || !at->pv || !at->rgba || !at->bbox) {
        wsosd_atlas_free(at);
        return -1;
    }

    int same = (cw == font->char_w && ch == font->char_h);
    resample_kernel kx, ky;
    float *tmp_in = NULL, *tmp_h = NULL;
    memset(&kx, 0, sizeof(kx));
    memset(&ky, 0, sizeof(ky));
    if (!same) {
        if (kernel_init(&kx, font->char_w, cw) || kernel_init(&ky, font->char_h, ch)) {
            kernel_free(&kx);
            kernel_free(&ky);
            wsosd_atlas_free(at);
            return -1;
        }
        tmp_in = (float *)malloc(sizeof(float) * 4 * (size_t)font->char_w * font->char_h);
        tmp_h = (float *)malloc(sizeof(float) * 4 * (size_t)cw * font->char_h);
    }

    size_t src_gsz = (size_t)font->char_w * font->char_h * 4;
    for (int g = 0; g < font->count; g++) {
        uint8_t *rgba = at->rgba + px * 4 * (size_t)g;
        const uint8_t *src = font->rgba + src_gsz * (size_t)g;
        if (same) memcpy(rgba, src, px * 4);
        else resample_rgba(src, font->char_w, font->char_h, rgba, cw, ch, &kx, &ky, tmp_in, tmp_h);

        int x0 = cw, y0 = ch, x1 = 0, y1 = 0;
        for (int yy = 0; yy < ch; yy++) {
            for (int xx = 0; xx < cw; xx++) {
                size_t i = (size_t)yy * cw + xx;
                const uint8_t *p = rgba + i * 4;
                int Y, U, V;
                wsosd_rgb_to_yuv(m, p[0], p[1], p[2], &Y, &U, &V);
                size_t o = px * (size_t)g + i;
                at->a[o] = p[3];
                at->y[o] = (uint8_t)Y;
                at->pu[o] = (uint16_t)(U * p[3]);
                at->pv[o] = (uint16_t)(V * p[3]);
                if (p[3]) {
                    if (xx < x0) x0 = xx;
                    if (yy < y0) y0 = yy;
                    if (xx + 1 > x1) x1 = xx + 1;
                    if (yy + 1 > y1) y1 = yy + 1;
                }
            }
        }
        int16_t *bb = at->bbox + g * 4;
        bb[0] = (int16_t)x0; bb[1] = (int16_t)y0; bb[2] = (int16_t)x1; bb[3] = (int16_t)y1;
    }

    free(tmp_in);
    free(tmp_h);
    kernel_free(&kx);
    kernel_free(&ky);
    return 0;
}

void wsosd_atlas_free(wsosd_atlas *at)
{
    free(at->a);
    free(at->y);
    free(at->pu);
    free(at->pv);
    free(at->rgba);
    free(at->bbox);
    memset(at, 0, sizeof(*at));
}

/* ------------------------------------------------------------------ */
/* розкладка                                                           */
/* ------------------------------------------------------------------ */

void wsosd_layout_compute(int w, int h, const wsosd_settings *s, wsosd_layout *l)
{
    float scale = s->osd_scale > 0.05f ? s->osd_scale : 1.0f;
    /* рідні розміри Walksnail — рівно висота/20 x (висота/20)*2/3 */
    int ch = (int)lrintf((float)h / WSOSD_GRID_H * scale);
    int cw = (int)lrintf(ch * 2.0f / 3.0f);
    /* записи 4:3: вміщаємо 53 стовпці в ширину */
    if (cw * WSOSD_GRID_W > w && scale <= 1.0f) {
        cw = w / WSOSD_GRID_W;
        ch = (int)lrintf(cw * 1.5f);
    }
    if (cw < 2) cw = 2;
    if (ch < 3) ch = 3;
    l->cw = cw;
    l->ch = ch;
    l->ox = (w - cw * WSOSD_GRID_W) / 2 + s->osd_offset_x;
    l->oy = (h - ch * WSOSD_GRID_H) / 2 + s->osd_offset_y;
}

void wsosd_srt_cell(const wsosd_layout *l, const wsosd_settings *s, int *cw, int *ch)
{
    float k = s->srt_scale > 0.1f ? s->srt_scale : 0.6f;
    *ch = (int)lrintf(l->ch * k);
    *cw = (int)lrintf(l->cw * k);
    if (*ch < 3) *ch = 3;
    if (*cw < 2) *cw = 2;
}

/* ------------------------------------------------------------------ */
/* змішування                                                          */
/* ------------------------------------------------------------------ */

void wsosd_blend_glyph_yuv(const wsosd_atlas *at, int g, int gx, int gy, wsosd_yuv_frame *f)
{
    if (g <= 0 || g >= at->count) return;
    const int16_t *bb = at->bbox + g * 4;
    if (bb[0] >= bb[2]) return;
    const int cw = at->cw;
    const size_t base = (size_t)cw * at->ch * (size_t)g;
    const uint8_t *A = at->a + base;
    const uint8_t *Yg = at->y + base;
    const uint16_t *PU = at->pu + base, *PV = at->pv + base;

    /* яскравість, обрізана межами кадру */
    int x0 = gx + bb[0], x1 = gx + bb[2], y0 = gy + bb[1], y1 = gy + bb[3];
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > f->w) x1 = f->w;
    if (y1 > f->h) y1 = f->h;
    if (x0 >= x1 || y0 >= y1) return;

    for (int y = y0; y < y1; y++) {
        uint8_t *d = f->data[0] + (size_t)y * f->linesize[0] + x0;
        const uint8_t *a = A + (size_t)(y - gy) * cw + (x0 - gx);
        const uint8_t *s = Yg + (size_t)(y - gy) * cw + (x0 - gx);
        const int n = x1 - x0;
        for (int i = 0; i < n; i++) {
            unsigned al = a[i];
            if (!al) continue;
            d[i] = (uint8_t)div255(d[i] * (255u - al) + s[i] * al);
        }
    }

    /* колір: кожен відлік покриває блок яскравості 2x2; усереднюємо покриття
       символом по блоку, щоб працювала будь-яка (і непарна) позиція */
    int cx0 = x0 >> 1, cx1 = (x1 + 1) >> 1, cy0 = y0 >> 1, cy1 = (y1 + 1) >> 1;
    for (int cy = cy0; cy < cy1; cy++) {
        uint8_t *du, *dv;
        int step;
        if (f->nv12) {
            du = f->data[1] + (size_t)cy * f->linesize[1];
            dv = du + 1;
            step = 2;
        } else {
            du = f->data[1] + (size_t)cy * f->linesize[1];
            dv = f->data[2] + (size_t)cy * f->linesize[2];
            step = 1;
        }
        for (int cx = cx0; cx < cx1; cx++) {
            unsigned asum = 0, usum = 0, vsum = 0;
            for (int dy = 0; dy < 2; dy++) {
                int ly = cy * 2 + dy;
                if (ly < y0 || ly >= y1) continue;
                size_t row = (size_t)(ly - gy) * cw;
                for (int dx = 0; dx < 2; dx++) {
                    int lx = cx * 2 + dx;
                    if (lx < x0 || lx >= x1) continue;
                    size_t i = row + (size_t)(lx - gx);
                    asum += A[i];
                    usum += PU[i];
                    vsum += PV[i];
                }
            }
            if (!asum) continue;
            /* asum = сума 4 альф (0..1020), usum = сума(Cg*a):
               C' = (C*(1020 - asum) + usum) / 1020 */
            unsigned keep = 1020u - asum;
            uint8_t *pu = du + (size_t)cx * step, *pv = dv + (size_t)cx * step;
            *pu = (uint8_t)((*pu * keep + usum + 510u) / 1020u);
            *pv = (uint8_t)((*pv * keep + vsum + 510u) / 1020u);
        }
    }
}

void wsosd_blend_glyph_rgba(const wsosd_atlas *at, int g, int gx, int gy, wsosd_rgba_frame *f)
{
    if (g <= 0 || g >= at->count) return;
    const int16_t *bb = at->bbox + g * 4;
    if (bb[0] >= bb[2]) return;
    const int cw = at->cw;
    const uint8_t *G = at->rgba + (size_t)cw * at->ch * 4 * (size_t)g;
    int x0 = gx + bb[0], x1 = gx + bb[2], y0 = gy + bb[1], y1 = gy + bb[3];
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > f->w) x1 = f->w;
    if (y1 > f->h) y1 = f->h;
    for (int y = y0; y < y1; y++) {
        uint8_t *d = f->data + (size_t)y * f->linesize;
        const uint8_t *s = G + ((size_t)(y - gy) * cw) * 4;
        for (int x = x0; x < x1; x++) {
            const uint8_t *p = s + (size_t)(x - gx) * 4;
            unsigned sa = p[3];
            if (!sa) continue;
            uint8_t *q = d + (size_t)x * 4;
            unsigned da = q[3];
            if (sa == 255 || da == 0) {
                q[0] = p[0]; q[1] = p[1]; q[2] = p[2]; q[3] = (uint8_t)sa;
                continue;
            }
            /* накладання «over» зі звичайною альфою */
            unsigned dw = div255(da * (255u - sa));
            unsigned oa = sa + dw;
            for (int c = 0; c < 3; c++)
                q[c] = (uint8_t)((p[c] * sa + q[c] * dw + oa / 2) / oa);
            q[3] = (uint8_t)oa;
        }
    }
}

void wsosd_draw_osd(const wsosd_atlas *at, const wsosd_layout *l, const wsosd_osd_frame *of,
                    const uint8_t *mask, wsosd_yuv_frame *yuv, wsosd_rgba_frame *rgba)
{
    for (int r = 0; r < WSOSD_GRID_H; r++) {
        for (int c = 0; c < WSOSD_GRID_W; c++) {
            int i = r * WSOSD_GRID_W + c;
            int g = of->cells[i];
            if (!g || (mask && mask[i])) continue;
            int x = l->ox + c * l->cw, y = l->oy + r * l->ch;
            if (yuv) wsosd_blend_glyph_yuv(at, g, x, y, yuv);
            else wsosd_blend_glyph_rgba(at, g, x, y, rgba);
        }
    }
}

void wsosd_draw_text(const wsosd_atlas *at, int x, int y, const char *text,
                     wsosd_yuv_frame *yuv, wsosd_rgba_frame *rgba)
{
    for (const unsigned char *p = (const unsigned char *)text; *p; p++, x += at->cw) {
        int g = *p;
        if (g >= 'a' && g <= 'z') g -= 32;   /* шрифти OSD містять лише великі літери */
        if (g == ' ' || g >= 128) continue;
        if (yuv) wsosd_blend_glyph_yuv(at, g, x, y, yuv);
        else wsosd_blend_glyph_rgba(at, g, x, y, rgba);
    }
}
