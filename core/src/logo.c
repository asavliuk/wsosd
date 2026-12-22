/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Лого поверх відео: PNG, JPG, GIF (і анімований), PSD, BMP, TGA — через stb_image,
 * SVG — через nanosvg. Прозорість зберігається. Результат — «шрифт», де кожен
 * символ є кадром лого (символ 0 порожній), тож малюється тим самим кодом, що й OSD. */
#include "wsosd/wsosd.h"
#include "platform.h"
#include "draw.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STBI_NO_STDIO
#include "stb_image.h"   /* реалізація — у font.c */

#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#include "nanosvg.h"
#include "nanosvgrast.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#define LOGO_MAX_SIDE 8192
#define LOGO_MAX_FRAMES 2000

static int is_svg(const char *path, const uint8_t *data, size_t size)
{
    if (!wsosd_strcasecmp(wsosd_path_ext(path), ".svg")) return 1;
    for (size_t i = 0; i < size && i < 256; i++) {
        if (isspace(data[i]) || data[i] == 0xEF || data[i] == 0xBB || data[i] == 0xBF) continue;
        return data[i] == '<' && (strstr((const char *)data, "<svg") != NULL);
    }
    return 0;
}

/* кадри лого (count = кадрів + 1, символ 0 порожній); delays — мс на кадр або NULL */
static int to_font(uint8_t *frames, int w, int h, int n, wsosd_font *out)
{
    size_t fsz = (size_t)w * h * 4;
    uint8_t *rgba = (uint8_t *)calloc((size_t)(n + 1), fsz);
    if (!rgba) return -1;
    memcpy(rgba + fsz, frames, fsz * (size_t)n);
    out->char_w = w;
    out->char_h = h;
    out->pages = 1;
    out->per_page = n + 1;
    out->count = n + 1;
    out->rgba = rgba;
    return 0;
}

int wsosd_logo_load(const char *path, int target_h, wsosd_font *out, int **delays_ms, char *err, size_t errlen)
{
    memset(out, 0, sizeof(*out));
    *delays_ms = NULL;
    size_t size;
    uint8_t *data = wsosd_read_file(path, &size);
    if (!data) {
        snprintf(err, errlen, "не вдалося прочитати лого '%s'", path);
        return -1;
    }
    int rc = -1;
    if (is_svg(path, data, size)) {
        /* nanosvg змінює рядок під час розбору, потрібен завершальний нуль */
        char *text = (char *)malloc(size + 1);
        NSVGimage *img = NULL;
        if (text) {
            memcpy(text, data, size);
            text[size] = 0;
            img = nsvgParse(text, "px", 96.0f);
        }
        if (img && img->width > 0 && img->height > 0) {
            if (target_h < 8) target_h = 8;
            float scale = (float)target_h / img->height;
            int w = (int)ceilf(img->width * scale), h = target_h;
            if (w > LOGO_MAX_SIDE) w = LOGO_MAX_SIDE;
            uint8_t *px = (uint8_t *)calloc((size_t)w * h, 4);
            NSVGrasterizer *ras = nsvgCreateRasterizer();
            if (px && ras) {
                nsvgRasterize(ras, img, 0, 0, scale, px, w, h, w * 4);
                rc = to_font(px, w, h, 1, out);
            }
            nsvgDeleteRasterizer(ras);
            free(px);
        } else {
            snprintf(err, errlen, "не вдалося розібрати SVG '%s'", wsosd_path_basename(path));
        }
        if (img) nsvgDelete(img);
        free(text);
        if (rc != 0 && !err[0]) snprintf(err, errlen, "бракує пам'яті для лого");
    } else {
        int w = 0, h = 0, comp = 0, n = 1;
        int *delays = NULL;
        uint8_t *px = NULL;
        if (size >= 6 && !memcmp(data, "GIF", 3))
            px = stbi_load_gif_from_memory(data, (int)size, &delays, &w, &h, &n, &comp, 4);
        else
            px = stbi_load_from_memory(data, (int)size, &w, &h, &comp, 4);
        if (!px) {
            snprintf(err, errlen, "не вдалося відкрити лого '%s': %s", wsosd_path_basename(path),
                     stbi_failure_reason() ? stbi_failure_reason() : "невідомий формат");
        } else if (w > LOGO_MAX_SIDE || h > LOGO_MAX_SIDE || n < 1 || n > LOGO_MAX_FRAMES) {
            snprintf(err, errlen, "лого '%s' завелике", wsosd_path_basename(path));
        } else if (to_font(px, w, h, n, out) == 0) {
            rc = 0;
            if (n > 1 && delays) {
                *delays_ms = delays;
                delays = NULL;
            }
        }
        stbi_image_free(px);
        free(delays);
    }
    free(data);
    return rc;
}
