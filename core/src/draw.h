/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Усе потрібне, щоб малювати OSD + SRT на кадрах одного вихідного розміру. */
#ifndef WSOSD_DRAW_H
#define WSOSD_DRAW_H

#include "overlay.h"

typedef struct {
    wsosd_settings s;
    const wsosd_osd_file *osd;
    const wsosd_srt_file *srt;
    int w, h;
    wsosd_yuv_matrix m;
    wsosd_layout layout;
    int have_font;
    wsosd_atlas osd_at, srt_at;
    char font_used[1024];
    /* стан останнього намальованого кадру, щоб помічати зміни */
    int64_t last_osd_idx;
    int64_t last_srt_idx;
    /* лого */
    wsosd_atlas logo_at;
    int logo_n;             /* кадрів лого (0 = немає) */
    int *logo_delay;        /* мс на кадр для анімованого GIF */
    int logo_cycle_ms;
    int logo_x, logo_y;
    int last_logo_idx;
} wsosd_draw;

/* Завантажує лого як «шрифт» з кадрами 1..n (0 — порожній). */
int wsosd_logo_load(const char *path, int target_h, wsosd_font *out, int **delays_ms, char *err, size_t errlen);

int  wsosd_draw_init(wsosd_draw *d, int w, int h, const wsosd_yuv_matrix *m,
                     const wsosd_settings *s, const wsosd_osd_file *osd,
                     const wsosd_srt_file *srt, const char *font_path,
                     char *err, size_t errlen);
void wsosd_draw_free(wsosd_draw *d);

/* Номер кадру OSD / запису SRT, видимого в момент t (секунди), -1 якщо немає. */
int64_t wsosd_draw_osd_index(const wsosd_draw *d, double t);
int64_t wsosd_draw_srt_index(const wsosd_draw *d, double t);

/* Повертає 1, якщо намальоване в момент t відрізняється від попереднього виклику. */
int  wsosd_draw_changed(wsosd_draw *d, double t);

void wsosd_draw_frame(wsosd_draw *d, double t, wsosd_yuv_frame *yuv, wsosd_rgba_frame *rgba);

/* Матриця кольору для заданих колірного простору/діапазону/висоти. */
void wsosd_matrix_for(wsosd_yuv_matrix *m, int colorspace, int full_range, int height);

#endif
