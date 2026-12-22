/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Аркуш шрифту — це PNG, де символи йдуть стовпцем по 256 (або кратно);
 * додаткові стовпці («сторінки») містять символи 256..1023. */
#include "wsosd/wsosd.h"
#include "platform.h"

#include <stdlib.h>
#include <string.h>

#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_GIF
#define STBI_ONLY_PSD
#define STBI_ONLY_BMP
#define STBI_ONLY_TGA
#define STBI_NO_STDIO
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

static const int k_sizes[][2] = {
    {18, 27}, {24, 36}, {36, 54}, {48, 72}, {72, 108}
};

static int detect_layout(int w, int h, wsosd_font *f)
{
    /* У стовпці завжди рівно 256 символів, тож висота символу = h / 256.
     * Без цієї умови аркуш 72x13824 (36x54, 2 сторінки) збігався б і з
     * 18x27 на 4 сторінки по 512 символів — і символи бралися б не ті. */
    for (size_t i = 0; i < sizeof(k_sizes) / sizeof(k_sizes[0]); i++) {
        int cw = k_sizes[i][0], ch = k_sizes[i][1];
        if (h != ch * 256) continue;
        for (int pages = 1; pages <= 4; pages++) {
            if (w == cw * pages) {
                f->char_w = cw;
                f->char_h = ch;
                f->pages = pages;
                f->per_page = 256;
                return 0;
            }
        }
    }
    /* загальний випадок: 256 символів у стовпці, пропорції ~2:3 */
    if (h % 256 == 0) {
        int ch = h / 256;
        int cw_guess = (ch * 2 + 1) / 3;
        for (int pages = 1; pages <= 4; pages++) {
            if (w % pages) continue;
            int cw = w / pages;
            if (cw >= cw_guess - 2 && cw <= cw_guess + 2) {
                f->char_w = cw;
                f->char_h = ch;
                f->pages = pages;
                f->per_page = 256;
                return 0;
            }
        }
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* вбудовані шрифти (builtin_fonts.c генерується під час збірки)       */
/* ------------------------------------------------------------------ */

typedef struct { const char *key; int char_w; const uint8_t *data; size_t size; } wsosd_builtin_font;
extern const wsosd_builtin_font wsosd_builtin_fonts[];
extern const int wsosd_builtin_font_count;

static const struct { const char *name, *key, *title; } k_aliases[] = {
    {"betaflight", "btfl", "Betaflight"}, {"btfl", "btfl", "Betaflight"},
    {"inav", "inav", "INAV"},
    {"ardupilot", "ardu", "ArduPilot"}, {"ardu", "ardu", "ArduPilot"},
    {"kiss", "ultr", "KISS"}, {"ultr", "ultr", "KISS"},
    /* інші прошивки: їхній OSD через MSP DisplayPort використовує таблицю символів Betaflight
       (EmuFlight, Rotorflight, Quicksilver — форки чи сумісні; PX4 — модуль msp_osd),
       KISS / FETtec — таблицю KISS; dRehmFlight і LibrePilot / Tau Labs не мають власної —
       для них найближча загальна */
    {"px4", "btfl", "PX4"}, {"emuflight", "btfl", "EmuFlight"}, {"quicksilver", "btfl", "Quicksilver"},
    {"rotorflight", "btfl", "Rotorflight"}, {"fettec", "ultr", "KISS / FETtec"},
    {"drehmflight", "btfl", "dRehmFlight"}, {"librepilot", "btfl", "LibrePilot / Tau Labs"},
    {"taulabs", "btfl", "LibrePilot / Tau Labs"},
    {"generic", "generic", "Generic"},
};

static const char *key_for_fc(wsosd_fc fc)
{
    switch (fc) {
    case WSOSD_FC_INAV:       return "inav";
    case WSOSD_FC_ARDUPILOT:  return "ardu";
    case WSOSD_FC_KISS:
    case WSOSD_FC_KISS_ULTRA: return "ultr";
    default:                  return "btfl";   /* Betaflight — найпоширеніший */
    }
}

int wsosd_font_is_builtin(const char *path)
{
    return !path || !*path || !strncmp(path, "builtin:", 8);
}

static const wsosd_builtin_font *builtin_find(const char *key, int char_w)
{
    for (int i = 0; i < wsosd_builtin_font_count; i++)
        if (!strcmp(wsosd_builtin_fonts[i].key, key) && wsosd_builtin_fonts[i].char_w == char_w)
            return &wsosd_builtin_fonts[i];
    return NULL;
}

/* "builtin:auto" + тип ПК + потрібна висота -> "builtin:btfl:36" */
static int builtin_resolve(const char *path, int target_char_h, wsosd_fc fc, char *out, size_t outlen)
{
    const char *name = (path && *path) ? path + 8 : "auto";
    const char *key = NULL;
    if (!strcmp(name, "auto") || !*name) key = key_for_fc(fc);
    for (size_t i = 0; !key && i < sizeof(k_aliases) / sizeof(k_aliases[0]); i++)
        if (!wsosd_strcasecmp(name, k_aliases[i].name)) key = k_aliases[i].key;
    if (!key) {
        char k2[16];   /* уже розв'язаний "btfl:36" */
        int w;
        if (sscanf(name, "%15[a-z]:%d", k2, &w) == 2 && builtin_find(k2, w)) {
            wsosd_strlcpy(out, path, outlen);
            return 0;
        }
        return -1;
    }
    /* найменший >= потрібного, інакше найбільший (як і для папки) */
    int best = 0;
    for (int i = 0; i < wsosd_builtin_font_count; i++) {
        const wsosd_builtin_font *f = &wsosd_builtin_fonts[i];
        if (strcmp(f->key, key)) continue;
        int ch = f->char_w * 3 / 2, bh = best * 3 / 2;
        int better;
        if (!best) better = 1;
        else if (ch >= target_char_h && bh >= target_char_h) better = ch < bh;
        else if (ch >= target_char_h) better = 1;
        else if (bh >= target_char_h) better = 0;
        else better = ch > bh;
        if (better) best = f->char_w;
    }
    if (!best) return -1;
    snprintf(out, outlen, "builtin:%s:%d", key, best);
    return 0;
}

void wsosd_font_describe(const char *resolved, char *out, size_t outlen)
{
    char key[16];
    int w;
    if (resolved && sscanf(resolved, "builtin:%15[a-z]:%d", key, &w) == 2) {
        const char *title = key;
        for (size_t i = 0; i < sizeof(k_aliases) / sizeof(k_aliases[0]); i++)
            if (!strcmp(k_aliases[i].key, key)) { title = k_aliases[i].title; break; }
        snprintf(out, outlen, "%s %d×%d", title, w, w * 3 / 2);
        return;
    }
    wsosd_strlcpy(out, resolved ? wsosd_path_basename(resolved) : "", outlen);
}

static int font_load_mem(const uint8_t *file, size_t size, const char *path, wsosd_font *out, char *err, size_t errlen);

int wsosd_font_load(const char *path, wsosd_font *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof(*out));
    if (path && !strncmp(path, "builtin:", 8)) {
        char key[16];
        int w;
        const wsosd_builtin_font *f = NULL;
        if (sscanf(path + 8, "%15[a-z]:%d", key, &w) == 2) f = builtin_find(key, w);
        if (!f) {
            snprintf(err, errlen, "немає вбудованого шрифту '%s'", path);
            return -1;
        }
        return font_load_mem(f->data, f->size, path, out, err, errlen);
    }
    size_t size;
    uint8_t *file = wsosd_read_file(path, &size);
    if (!file) {
        snprintf(err, errlen, "не вдалося прочитати шрифт '%s'", path);
        return -1;
    }
    int r = font_load_mem(file, size, path, out, err, errlen);
    free(file);
    return r;
}

static int font_load_mem(const uint8_t *file, size_t size, const char *path, wsosd_font *out, char *err, size_t errlen)
{
    int w, h, comp;
    uint8_t *img = stbi_load_from_memory(file, (int)size, &w, &h, &comp, 4);
    if (!img) {
        snprintf(err, errlen, "шрифт '%s' не є коректним PNG: %s", path, stbi_failure_reason());
        return -1;
    }
    if (detect_layout(w, h, out) != 0) {
        stbi_image_free(img);
        snprintf(err, errlen, "шрифт '%s': непідтримуваний розмір аркуша %dx%d", path, w, h);
        return -1;
    }
    out->count = out->pages * out->per_page;
    size_t gsz = (size_t)out->char_w * out->char_h * 4;
    out->rgba = (uint8_t *)malloc(gsz * (size_t)out->count);
    if (!out->rgba) {
        stbi_image_free(img);
        snprintf(err, errlen, "бракує пам'яті");
        return -1;
    }
    /* перевпорядковуємо: номер символу = сторінка * per_page + рядок */
    for (int p = 0; p < out->pages; p++) {
        for (int r = 0; r < out->per_page; r++) {
            uint8_t *dst = out->rgba + gsz * (size_t)(p * out->per_page + r);
            for (int y = 0; y < out->char_h; y++) {
                const uint8_t *src = img + ((size_t)(r * out->char_h + y) * w + (size_t)p * out->char_w) * 4;
                memcpy(dst + (size_t)y * out->char_w * 4, src, (size_t)out->char_w * 4);
            }
        }
    }
    stbi_image_free(img);
    return 0;
}

void wsosd_font_free(wsosd_font *f)
{
    if (!f) return;
    free(f->rgba);
    memset(f, 0, sizeof(*f));
}

typedef struct {
    const char *dir;
    int target;
    int best_h;
    char best[1024];
} resolve_ctx;

static int resolve_cb(void *user, const char *name, int is_dir)
{
    resolve_ctx *c = (resolve_ctx *)user;
    if (is_dir || wsosd_strcasecmp(wsosd_path_ext(name), ".png") != 0) return 0;
    char full[1024];
    wsosd_path_join(full, sizeof(full), c->dir, name);
    size_t size;
    uint8_t *file = wsosd_read_file(full, &size);
    if (!file) return 0;
    int w, h, comp;
    int ok = stbi_info_from_memory(file, (int)size, &w, &h, &comp);
    free(file);
    if (!ok) return 0;
    wsosd_font tmp;
    if (detect_layout(w, h, &tmp) != 0) return 0;
    int ch = tmp.char_h;
    /* беремо найменший аркуш >= потрібного (зменшення виглядає найкраще),
       а якщо такого немає — найбільший */
    int better;
    if (c->best_h == 0) better = 1;
    else if (ch >= c->target && c->best_h >= c->target) better = ch < c->best_h;
    else if (ch >= c->target) better = 1;
    else if (c->best_h >= c->target) better = 0;
    else better = ch > c->best_h;
    if (better) {
        c->best_h = ch;
        wsosd_strlcpy(c->best, full, sizeof(c->best));
    }
    return 0;
}

int wsosd_font_resolve(const char *path, int target_char_h, char *out, size_t outlen)
{
    return wsosd_font_resolve_fc(path, target_char_h, WSOSD_FC_UNKNOWN, out, outlen);
}

int wsosd_font_resolve_fc(const char *path, int target_char_h, wsosd_fc fc, char *out, size_t outlen)
{
    if (wsosd_font_is_builtin(path)) return builtin_resolve(path, target_char_h, fc, out, outlen);
    if (!wsosd_is_dir(path)) {
        wsosd_strlcpy(out, path, outlen);
        return wsosd_file_exists(path) ? 0 : -1;
    }
    resolve_ctx c;
    memset(&c, 0, sizeof(c));
    c.dir = path;
    c.target = target_char_h;
    wsosd_list_dir(path, resolve_cb, &c);
    if (!c.best_h) return -1;
    wsosd_strlcpy(out, c.best, outlen);
    return 0;
}

/* ------------------------------------------------------------------ */
/* таблиця символів: ArduPilot з MSP_OPTIONS «шрифти Betaflight» пише в .osd мітку ARDU,
 * але номери символів — як у Betaflight. Тоді частина вживаних символів у шрифті
 * ArduPilot порожня (напр. значок зв'язку), а в Betaflight — ні. Рахуємо такі символи. */
/* ------------------------------------------------------------------ */

static uint8_t g_empty[2][512];   /* [0] — ArduPilot, [1] — Betaflight: 1 = символ порожній */
static volatile int g_empty_ready;

static void empties_init(void)
{
    static const char *spec[2] = {"builtin:ardu:24", "builtin:btfl:24"};
    for (int k = 0; k < 2; k++) {
        wsosd_font f;
        char err[128];
        memset(g_empty[k], 1, sizeof(g_empty[k]));
        if (wsosd_font_load(spec[k], &f, err, sizeof(err)) != 0) continue;
        size_t gsz = (size_t)f.char_w * f.char_h;
        for (int g = 0; g < 512 && g < f.count; g++) {
            const uint8_t *p = f.rgba + gsz * 4 * (size_t)g;
            int empty = 1;
            for (size_t i = 0; i < gsz && empty; i++) if (p[i * 4 + 3] > 40) empty = 0;
            g_empty[k][g] = (uint8_t)empty;
        }
        wsosd_font_free(&f);
    }
    g_empty_ready = 1;
}

wsosd_fc wsosd_osd_detect_symbols(const wsosd_osd_file *o)
{
    if (!o || o->fc != WSOSD_FC_ARDUPILOT || !o->frame_count) return o ? o->fc : WSOSD_FC_UNKNOWN;
    uint8_t used[512];   /* локально: рендери можуть іти паралельно */
    memset(used, 0, sizeof(used));
    uint32_t step = o->frame_count > 3000 ? o->frame_count / 3000 : 1;   /* для довгих записів — вибірка */
    for (uint32_t i = 0; i < o->frame_count; i += step)
        for (int c = 0; c < WSOSD_CELLS; c++) {
            uint16_t g = o->frames[i].cells[c];
            if (g && g < 512) used[g] = 1;
        }
    if (!g_empty_ready) empties_init();
    int miss_ardu = 0, miss_btfl = 0;
    for (int g = 1; g < 512; g++) {
        if (!used[g]) continue;
        if (g_empty[0][g] && !g_empty[1][g]) miss_ardu++;
        if (g_empty[1][g] && !g_empty[0][g]) miss_btfl++;
    }
    return miss_ardu > miss_btfl ? WSOSD_FC_BETAFLIGHT : WSOSD_FC_ARDUPILOT;
}
