/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
#include "draw.h"
#include "platform.h"

#include <libavutil/pixfmt.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

void wsosd_matrix_for(wsosd_yuv_matrix *m, int colorspace, int full_range, int height)
{
    switch (colorspace) {
    case AVCOL_SPC_BT709:
        m->kr = 0.2126f; m->kb = 0.0722f; break;
    case AVCOL_SPC_BT470BG:
    case AVCOL_SPC_SMPTE170M:
        m->kr = 0.299f; m->kb = 0.114f; break;
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL:
        m->kr = 0.2627f; m->kb = 0.0593f; break;
    default:
        if (height >= 720) { m->kr = 0.2126f; m->kb = 0.0722f; }
        else { m->kr = 0.299f; m->kb = 0.114f; }
        break;
    }
    m->full_range = full_range;
}

/* лого: завантажити, масштабувати до потрібної висоти, врахувати прозорість і позицію */
static int logo_init(wsosd_draw *d, char *err, size_t errlen)
{
    const wsosd_settings *s = &d->s;
    int size = s->logo_size < 1 ? 1 : (s->logo_size > 100 ? 100 : s->logo_size);
    int th = d->h * size / 100;
    if (th < 8) th = 8;
    wsosd_font f;
    int *delays = NULL;
    if (wsosd_logo_load(s->logo_path, th, &f, &delays, err, errlen) != 0) return -1;
    int tw = (int)lrint((double)f.char_w * th / f.char_h);
    if (tw > d->w) {   /* дуже широке лого — вміщаємо по ширині */
        tw = d->w;
        th = (int)lrint((double)f.char_h * tw / f.char_w);
    }
    if (tw < 2) tw = 2;
    if (th < 2) th = 2;
    /* непрозорість: множимо альфу всіх кадрів */
    int op = s->logo_opacity < 0 ? 0 : (s->logo_opacity > 100 ? 100 : s->logo_opacity);
    if (op < 100) {
        size_t npx = (size_t)f.char_w * f.char_h * (size_t)f.count;
        for (size_t i = 0; i < npx; i++) f.rgba[i * 4 + 3] = (uint8_t)((f.rgba[i * 4 + 3] * op + 50) / 100);
    }
    int ok = wsosd_atlas_build(&d->logo_at, &f, tw, th, &d->m) == 0;
    d->logo_n = ok ? f.count - 1 : 0;
    wsosd_font_free(&f);
    if (!ok) {
        free(delays);
        snprintf(err, errlen, "не вдалося підготувати лого (бракує пам'яті?)");
        return -1;
    }
    d->logo_delay = delays;
    d->logo_cycle_ms = 0;
    for (int i = 0; delays && i < d->logo_n; i++) {
        if (d->logo_delay[i] < 20) d->logo_delay[i] = 100;   /* як у браузерах */
        d->logo_cycle_ms += d->logo_delay[i];
    }
    int m = d->h * (s->logo_margin < 0 ? 0 : s->logo_margin) / 100;
    switch (s->logo_pos) {
    case WSOSD_LOGO_TL: d->logo_x = m; d->logo_y = m; break;
    case WSOSD_LOGO_BL: d->logo_x = m; d->logo_y = d->h - th - m; break;
    case WSOSD_LOGO_BR: d->logo_x = d->w - tw - m; d->logo_y = d->h - th - m; break;
    case WSOSD_LOGO_CENTER: d->logo_x = (d->w - tw) / 2; d->logo_y = (d->h - th) / 2; break;
    default: d->logo_x = d->w - tw - m; d->logo_y = m; break;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* режими накладання лого: рахуємо в RGB, блоками 2×2 (як кольорова площина 4:2:0) */
/* ------------------------------------------------------------------ */

static float blend1(int mode, float a, float b)   /* a — кадр, b — лого, 0..1 */
{
    switch (mode) {
    case WSOSD_BLEND_MULTIPLY:   return a * b;
    case WSOSD_BLEND_SCREEN:     return 1.0f - (1.0f - a) * (1.0f - b);
    case WSOSD_BLEND_OVERLAY:    return a < 0.5f ? 2.0f * a * b : 1.0f - 2.0f * (1.0f - a) * (1.0f - b);
    case WSOSD_BLEND_DIFFERENCE: return fabsf(a - b);
    case WSOSD_BLEND_INVERT:     return 1.0f - a;   /* лого — лише маска: інвертує кадр під собою */
    case WSOSD_BLEND_LIGHTEN:    return a > b ? a : b;
    case WSOSD_BLEND_DARKEN:     return a < b ? a : b;
    case WSOSD_BLEND_ADD:        { float c = a + b; return c > 1.0f ? 1.0f : c; }
    default:                     return b;
    }
}

static float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

static void logo_blend_yuv(const wsosd_draw *d, int g, wsosd_yuv_frame *f)
{
    const wsosd_atlas *at = &d->logo_at;
    const int cw = at->cw, ch = at->ch, mode = d->s.logo_blend;
    const uint8_t *G = at->rgba + (size_t)cw * ch * 4 * (size_t)g;
    const float kr = d->m.kr, kb = d->m.kb, kg = 1.0f - kr - kb;
    const int full = d->m.full_range;
    const float ys = full ? 255.0f : 219.0f, yo = full ? 0.0f : 16.0f, cs = full ? 255.0f : 224.0f;
    int x0 = d->logo_x & ~1, y0 = d->logo_y & ~1;
    int x1 = d->logo_x + cw, y1 = d->logo_y + ch;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > f->w) x1 = f->w;
    if (y1 > f->h) y1 = f->h;
    for (int by = y0; by < y1; by += 2) {
        for (int bx = x0; bx < x1; bx += 2) {
            uint8_t *pu, *pv;
            if (f->nv12) {
                pu = f->data[1] + (size_t)(by / 2) * f->linesize[1] + bx;
                pv = pu + 1;
            } else {
                pu = f->data[1] + (size_t)(by / 2) * f->linesize[1] + bx / 2;
                pv = f->data[2] + (size_t)(by / 2) * f->linesize[2] + bx / 2;
            }
            float cb = (*pu - 128.0f) / cs, cr = (*pv - 128.0f) / cs;
            float su = 0, sv = 0, sa = 0;
            for (int k = 0; k < 4; k++) {
                int x = bx + (k & 1), y = by + (k >> 1);
                if (x >= x1 || y >= y1) continue;
                int lx = x - d->logo_x, ly = y - d->logo_y;
                if (lx < 0 || ly < 0 || lx >= cw || ly >= ch) continue;
                const uint8_t *L = G + ((size_t)ly * cw + lx) * 4;
                if (!L[3]) continue;
                float a = L[3] / 255.0f;
                uint8_t *py = f->data[0] + (size_t)y * f->linesize[0] + x;
                float Y = (*py - yo) / ys;
                float R = clamp01(Y + 2.0f * (1.0f - kr) * cr), B = clamp01(Y + 2.0f * (1.0f - kb) * cb);
                float Gc = clamp01((Y - kr * R - kb * B) / kg);
                float r2 = blend1(mode, R, L[0] / 255.0f), g2 = blend1(mode, Gc, L[1] / 255.0f),
                      b2 = blend1(mode, B, L[2] / 255.0f);
                r2 = R + (r2 - R) * a;
                g2 = Gc + (g2 - Gc) * a;
                b2 = B + (b2 - B) * a;
                float Y2 = kr * r2 + kg * g2 + kb * b2;
                int yv = (int)lrintf(yo + Y2 * ys);
                *py = (uint8_t)(yv < 0 ? 0 : (yv > 255 ? 255 : yv));
                su += ((b2 - Y2) / (2.0f * (1.0f - kb)) - cb) * a;
                sv += ((r2 - Y2) / (2.0f * (1.0f - kr)) - cr) * a;
                sa += 1;
            }
            if (sa > 0) {   /* колір блоку: середня зміна по чотирьох пікселях */
                int u = (int)lrintf(128.0f + (cb + su / 4.0f) * cs), v = (int)lrintf(128.0f + (cr + sv / 4.0f) * cs);
                *pu = (uint8_t)(u < 0 ? 0 : (u > 255 ? 255 : u));
                *pv = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* розмиття відео в прихованих комірках (вшитий OSD з аналогового відео) */
/* ------------------------------------------------------------------ */

/* коробкове розмиття прямокутника однієї площини; step — 1 або 2 (перемежовані U/V у NV12) */
static void box_blur(uint8_t *p, int ls, int step, int x0, int y0, int x1, int y1, int r, uint8_t *tmp)
{
    int w = x1 - x0, h = y1 - y0;
    if (w <= 1 || h <= 1 || r < 1) return;
    for (int pass = 0; pass < 3; pass++) {   /* три проходи ≈ гаусове розмиття */
        for (int y = y0; y < y1; y++) {      /* по горизонталі */
            uint8_t *row = p + (size_t)y * ls;
            int sum = 0, n = 0;
            for (int k = -r; k <= r; k++) {
                int x = x0 + k;
                if (x < x0 || x >= x1) continue;
                sum += row[x * step];
                n++;
            }
            for (int x = x0; x < x1; x++) {
                tmp[x - x0] = (uint8_t)(sum / n);
                int xo = x - r, xi = x + r + 1;
                if (xo >= x0) { sum -= row[xo * step]; n--; }
                if (xi < x1) { sum += row[xi * step]; n++; }
            }
            for (int x = x0; x < x1; x++) row[x * step] = tmp[x - x0];
        }
        for (int x = x0; x < x1; x++) {      /* по вертикалі */
            int sum = 0, n = 0;
            for (int k = -r; k <= r; k++) {
                int y = y0 + k;
                if (y < y0 || y >= y1) continue;
                sum += p[(size_t)y * ls + x * step];
                n++;
            }
            for (int y = y0; y < y1; y++) {
                tmp[y - y0] = (uint8_t)(sum / n);
                int yo = y - r, yi = y + r + 1;
                if (yo >= y0) { sum -= p[(size_t)yo * ls + x * step]; n--; }
                if (yi < y1) { sum += p[(size_t)yi * ls + x * step]; n++; }
            }
            for (int y = y0; y < y1; y++) p[(size_t)y * ls + x * step] = tmp[y - y0];
        }
    }
}

static void mask_blur_yuv(const wsosd_draw *d, wsosd_yuv_frame *f)
{
    const wsosd_layout *l = &d->layout;
    if (l->cw < 2 || l->ch < 2) return;
    uint8_t *tmp = (uint8_t *)malloc((size_t)(f->w > f->h ? f->w : f->h) + 16);
    if (!tmp) return;
    int r = l->ch / 2 > 2 ? l->ch / 2 : 2;
    for (int row = 0; row < WSOSD_GRID_H; row++) {
        for (int c = 0; c < WSOSD_GRID_W; c++) {
            if (!d->s.mask[row * WSOSD_GRID_W + c]) continue;
            int c1 = c;   /* сусідні приховані комірки в рядку — одним прямокутником, без швів */
            while (c1 + 1 < WSOSD_GRID_W && d->s.mask[row * WSOSD_GRID_W + c1 + 1]) c1++;
            int x0 = l->ox + c * l->cw, x1 = l->ox + (c1 + 1) * l->cw;
            int y0 = l->oy + row * l->ch, y1 = y0 + l->ch;
            x0 = x0 < 0 ? 0 : x0 & ~1;
            y0 = y0 < 0 ? 0 : y0 & ~1;
            if (x1 > f->w) x1 = f->w;
            if (y1 > f->h) y1 = f->h;
            if (x1 > x0 && y1 > y0) {
                box_blur(f->data[0], f->linesize[0], 1, x0, y0, x1, y1, r, tmp);
                int cx0 = x0 / 2, cx1 = (x1 + 1) / 2, cy0 = y0 / 2, cy1 = (y1 + 1) / 2, cr = r / 2 > 1 ? r / 2 : 1;
                if (f->nv12) {
                    box_blur(f->data[1], f->linesize[1], 2, cx0, cy0, cx1, cy1, cr, tmp);
                    box_blur(f->data[1] + 1, f->linesize[1], 2, cx0, cy0, cx1, cy1, cr, tmp);
                } else {
                    box_blur(f->data[1], f->linesize[1], 1, cx0, cy0, cx1, cy1, cr, tmp);
                    box_blur(f->data[2], f->linesize[2], 1, cx0, cy0, cx1, cy1, cr, tmp);
                }
            }
            c = c1;
        }
    }
    free(tmp);
}

static int logo_index(const wsosd_draw *d, double t)
{
    if (!d->logo_n) return -1;
    if (d->logo_n == 1 || !d->logo_delay || d->logo_cycle_ms <= 0) return 1;
    long long ms = (long long)(t * 1000.0);
    if (ms < 0) ms = 0;
    ms %= d->logo_cycle_ms;
    for (int i = 0; i < d->logo_n; i++) {
        if (ms < d->logo_delay[i]) return i + 1;
        ms -= d->logo_delay[i];
    }
    return d->logo_n;
}

int wsosd_draw_init(wsosd_draw *d, int w, int h, const wsosd_yuv_matrix *m,
                    const wsosd_settings *s, const wsosd_osd_file *osd,
                    const wsosd_srt_file *srt, const char *font_path,
                    char *err, size_t errlen)
{
    memset(d, 0, sizeof(*d));
    d->s = *s;
    d->osd = (s->osd_enable && osd && osd->frame_count) ? osd : NULL;
    d->srt = (s->srt_enable && srt && srt->count) ? srt : NULL;
    d->w = w;
    d->h = h;
    d->m = *m;
    d->last_osd_idx = -2;
    d->last_srt_idx = -2;
    d->last_logo_idx = -2;
    wsosd_layout_compute(w, h, s, &d->layout);

    if (s->logo_enable && s->logo_path[0] && logo_init(d, err, errlen) != 0) return -1;
    if (!d->osd && !d->srt) return 0;
    char resolved[1024];
    wsosd_fc fc = osd ? osd->symbols : WSOSD_FC_UNKNOWN;   /* для «Авто»: справжня таблиця символів */
    if (wsosd_font_resolve_fc(font_path, d->layout.ch, fc, resolved, sizeof(resolved)) != 0) {
        snprintf(err, errlen, "у '%s' не знайдено придатного шрифту", font_path);
        return -1;
    }
    wsosd_font font;
    if (wsosd_font_load(resolved, &font, err, errlen) != 0) return -1;
    wsosd_strlcpy(d->font_used, resolved, sizeof(d->font_used));

    int ok = wsosd_atlas_build(&d->osd_at, &font, d->layout.cw, d->layout.ch, m) == 0;
    if (ok && d->srt) {
        int cw, ch;
        wsosd_srt_cell(&d->layout, s, &cw, &ch);
        ok = wsosd_atlas_build(&d->srt_at, &font, cw, ch, m) == 0;
    }
    wsosd_font_free(&font);
    if (!ok) {
        wsosd_draw_free(d);
        snprintf(err, errlen, "не вдалося підготувати символи шрифту (бракує пам'яті?)");
        return -1;
    }
    d->have_font = 1;
    return 0;
}

void wsosd_draw_free(wsosd_draw *d)
{
    wsosd_atlas_free(&d->osd_at);
    wsosd_atlas_free(&d->srt_at);
    wsosd_atlas_free(&d->logo_at);
    free(d->logo_delay);
    d->logo_delay = NULL;
    d->logo_n = 0;
    d->have_font = 0;
}

int64_t wsosd_draw_osd_index(const wsosd_draw *d, double t)
{
    if (!d->osd) return -1;
    double speed = d->s.osd_speed > 0 ? d->s.osd_speed : 1.0;
    double tms = t * 1000.0 - d->s.osd_time_offset_ms;
    const wsosd_osd_frame *f = d->osd->frames;
    int64_t n = d->osd->frame_count;
    if (tms < f[0].time_ms * speed) return 0;  /* перший кадр показуємо від самого початку */
    int64_t lo = 0, hi = n - 1;
    while (lo < hi) {
        int64_t mid = (lo + hi + 1) / 2;
        if (f[mid].time_ms * speed <= tms) lo = mid;
        else hi = mid - 1;
    }
    return lo;
}

int64_t wsosd_draw_srt_index(const wsosd_draw *d, double t)
{
    if (!d->srt) return -1;
    const wsosd_srt_entry *e = d->srt->entries;
    int64_t n = (int64_t)d->srt->count;
    if (t < e[0].start_s) return -1;
    int64_t lo = 0, hi = n - 1;
    while (lo < hi) {
        int64_t mid = (lo + hi + 1) / 2;
        if (e[mid].start_s <= t) lo = mid;
        else hi = mid - 1;
    }
    /* записи зазвичай ідуть впритул; невеликі проміжки допускаємо */
    if (t > e[lo].end_s + 1.0) return -1;
    return lo;
}

int wsosd_draw_changed(wsosd_draw *d, double t)
{
    int64_t oi = wsosd_draw_osd_index(d, t), si = wsosd_draw_srt_index(d, t);
    int li = logo_index(d, t);
    int changed = oi != d->last_osd_idx || si != d->last_srt_idx || li != d->last_logo_idx;
    d->last_logo_idx = li;
    d->last_osd_idx = oi;
    d->last_srt_idx = si;
    return changed;
}

void wsosd_draw_frame(wsosd_draw *d, double t, wsosd_yuv_frame *yuv, wsosd_rgba_frame *rgba)
{
    /* вшитий у відео OSD: розмиваємо приховані комірки */
    if (yuv && d->s.mask_blur && d->s.mode == WSOSD_MODE_OVERLAY) mask_blur_yuv(d, yuv);
    /* лого під OSD */
    int li = logo_index(d, t);
    if (li > 0) {
        if (yuv && d->s.logo_blend > WSOSD_BLEND_NORMAL && d->s.logo_blend < WSOSD_BLEND_COUNT)
            logo_blend_yuv(d, li, yuv);
        else if (yuv) wsosd_blend_glyph_yuv(&d->logo_at, li, d->logo_x, d->logo_y, yuv);
        if (rgba) wsosd_blend_glyph_rgba(&d->logo_at, li, d->logo_x, d->logo_y, rgba);
    }
    if (!d->have_font) return;
    int64_t oi = wsosd_draw_osd_index(d, t);
    if (oi >= 0)
        wsosd_draw_osd(&d->osd_at, &d->layout, &d->osd->frames[oi], d->s.mask, yuv, rgba);

    int64_t si = wsosd_draw_srt_index(d, t);
    if (si >= 0) {
        char text[256];
        if (wsosd_srt_format(&d->srt->entries[si], d->s.srt_fields, text, sizeof(text)) > 0) {
            int x = (int)lrintf(d->s.srt_x / 100.0f * d->w);
            int y = (int)lrintf(d->s.srt_y / 100.0f * d->h) - d->srt_at.ch / 2;
            /* не даємо рядку вийти за межі кадру */
            int tw = (int)strlen(text) * d->srt_at.cw;
            if (d->s.srt_align == WSOSD_ALIGN_CENTER) x -= tw / 2;      /* X — середина рядка */
            else if (d->s.srt_align == WSOSD_ALIGN_RIGHT) x -= tw;      /* X — правий край   */
            if (x + tw > d->w) x = d->w - tw;
            if (x < 0) x = 0;
            if (y + d->srt_at.ch > d->h) y = d->h - d->srt_at.ch;
            if (y < 0) y = 0;
            /* приховані комірки ховають і символи SRT, що в них потрапляють (за центром символу) */
            const wsosd_layout *l = &d->layout;
            if (l->cw > 0 && l->ch > 0) {
                int cy = y + d->srt_at.ch / 2;
                int row = cy >= l->oy ? (cy - l->oy) / l->ch : -1;
                for (int i = 0; text[i] && row >= 0 && row < WSOSD_GRID_H; i++) {
                    int cx = x + i * d->srt_at.cw + d->srt_at.cw / 2;
                    int col = cx >= l->ox ? (cx - l->ox) / l->cw : -1;
                    if (col >= 0 && col < WSOSD_GRID_W && d->s.mask[row * WSOSD_GRID_W + col]) text[i] = ' ';
                }
            }
            wsosd_draw_text(&d->srt_at, x, y, text, yuv, rgba);
        }
    }
}
