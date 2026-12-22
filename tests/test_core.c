/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Юніт-тести парсерів, розкладки та змішування (відео не потрібне). */
#include "wsosd/wsosd.h"
#include "overlay.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("ПОМИЛКА %s:%d: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

static void write_le16(FILE *f, unsigned v) { fputc(v & 255, f); fputc((v >> 8) & 255, f); }
static void write_le32(FILE *f, unsigned v) { for (int i = 0; i < 4; i++) fputc((v >> (8 * i)) & 255, f); }

static void test_osd(const char *dir)
{
    char path[1024];
    wsosd_path_join(path, sizeof(path), dir, "t.osd");
    FILE *f = fopen(path, "wb");
    fwrite("INAV", 1, 4, f);
    for (int i = 0; i < 36; i++) fputc(0, f);
    for (int fr = 0; fr < 3; fr++) {
        write_le32(f, (unsigned)fr * 50);
        for (int c = 0; c < WSOSD_CELLS; c++)
            write_le16(f, c == 0 ? 'A' + fr : (c == 1 ? 0x20 : (c == 2 ? 300 : 0)));
    }
    fwrite("junk", 1, 4, f);   /* обрізаний останній кадр */
    fclose(f);

    wsosd_osd_file o;
    char err[256];
    CHECK(wsosd_osd_load(path, &o, err, sizeof(err)) == 0);
    CHECK(o.fc == WSOSD_FC_INAV);
    CHECK(o.frame_count == 3);
    CHECK(o.frames[2].time_ms == 100);
    CHECK(o.frames[1].cells[0] == 'B');
    CHECK(o.frames[1].cells[1] == 0);     /* пробіл вважається порожнім */
    CHECK(o.frames[1].cells[2] == 300);   /* друга сторінка шрифту */
    CHECK(o.duration_ms == 150);
    wsosd_osd_free(&o);

    /* зведення читає лише перший і останній кадри; обрізаний хвіст не заважає */
    wsosd_flight_info fi;
    wsosd_flight_info_get(NULL, path, NULL, &fi);
    CHECK(fi.duration_s > 0.149 && fi.duration_s < 0.151);
    CHECK(!strcmp(fi.fc, "INAV"));
    CHECK(fi.file_time > 1600000000);   /* після 2020 року */
    remove(path);
}

static void test_srt(const char *dir)
{
    char path[1024];
    wsosd_path_join(path, sizeof(path), dir, "t.srt");
    FILE *f = fopen(path, "wb");
    fputs("\xEF\xBB\xBF" "1\r\n00:00:00,000 --> 00:00:00,100\r\n"
          "Signal:4 CH:7 FlightTime:65 SBat:16.7V GBat:12.5V Delay:25ms Bitrate:25.0Mbps Distance:1500m\r\n\r\n"
          "2\r\n00:00:00,100 --> 00:00:00,200\r\n"
          "CH:1 MCS:3 SP[ 45 152  47 149] Delay:31ms Frame:60\r\n", f);
    fclose(f);
    wsosd_srt_file s;
    char err[256];
    CHECK(wsosd_srt_load(path, &s, err, sizeof(err)) == 0);
    CHECK(s.count == 2);
    CHECK(s.entries[0].signal == 4 && s.entries[0].flight_time_s == 65);
    CHECK(s.entries[0].sky_bat_v > 16.69f && s.entries[0].sky_bat_v < 16.71f);
    CHECK(s.entries[0].distance_m == 1500);
    CHECK(s.entries[1].signal == 3 && s.entries[1].latency_ms == 31);   /* налагоджувальний формат */
    char text[256];
    wsosd_srt_format(&s.entries[0], WSOSD_SRT_TIME | WSOSD_SRT_DISTANCE, text, sizeof(text));
    CHECK(strcmp(text, "TIME:1:05  DISTANCE:1.50KM") == 0);
    wsosd_srt_free(&s);

    wsosd_flight_info fi;
    wsosd_flight_info_get(NULL, NULL, path, &fi);
    CHECK(fi.max_distance_m == 1500 && fi.max_flight_time_s == 65);
    CHECK(fi.min_sky_v > 16.69f && fi.min_sky_v < 16.71f);
    CHECK(fi.duration_s > 0.19 && fi.duration_s < 0.21);
    remove(path);
}

static void test_layout(void)
{
    wsosd_settings s;
    wsosd_settings_default(&s);
    wsosd_layout l;
    wsosd_layout_compute(1920, 1080, &s, &l);
    CHECK(l.cw == 36 && l.ch == 54 && l.ox == 6 && l.oy == 0);
    wsosd_layout_compute(1280, 720, &s, &l);
    CHECK(l.cw == 24 && l.ch == 36);
    wsosd_layout_compute(1440, 1080, &s, &l);   /* 4:3 — має вміститися в ширину */
    CHECK(l.cw * WSOSD_GRID_W <= 1440 && l.ox >= 0);
}

static void test_blend(void)
{
    /* шрифт 4x6; символ 1 — повністю непрозорий білий, символ 2 — напівпрозорий */
    wsosd_font font;
    memset(&font, 0, sizeof(font));
    font.char_w = 4; font.char_h = 6; font.pages = 1; font.per_page = 256; font.count = 256;
    font.rgba = (uint8_t *)calloc(256 * 4 * 6 * 4, 1);
    for (int i = 0; i < 24; i++) {
        uint8_t *p1 = font.rgba + (1 * 24 + i) * 4, *p2 = font.rgba + (2 * 24 + i) * 4;
        p1[0] = p1[1] = p1[2] = 255; p1[3] = 255;
        p2[0] = p2[1] = p2[2] = 255; p2[3] = 128;
    }
    wsosd_yuv_matrix m = {0.2126f, 0.0722f, 0};
    wsosd_atlas at;
    CHECK(wsosd_atlas_build(&at, &font, 4, 6, &m) == 0);

    enum { W = 16, H = 12 };
    uint8_t Y[W * H], U[W / 2 * H / 2], V[W / 2 * H / 2];
    memset(Y, 16, sizeof(Y)); memset(U, 128, sizeof(U)); memset(V, 128, sizeof(V));
    wsosd_yuv_frame f = {{Y, U, V}, {W, W / 2, W / 2}, W, H, 0};

    wsosd_blend_glyph_yuv(&at, 1, 2, 2, &f);
    CHECK(Y[2 * W + 2] == 235 && Y[7 * W + 5] == 235);   /* усередині символу -> білий */
    CHECK(Y[2 * W + 1] == 16 && Y[8 * W + 2] == 16);     /* поза символом без змін */
    CHECK(U[1 * (W / 2) + 1] == 128);                    /* у білого нейтральний колір */

    wsosd_blend_glyph_yuv(&at, 2, 10, 0, &f);
    int y = Y[0 * W + 10];
    CHECK(y > 120 && y < 130);                            /* ~50% між 16 і 235 */

    /* обрізання: символ частково за кадром не має ні падати, ні переноситися */
    wsosd_blend_glyph_yuv(&at, 1, -2, -3, &f);
    wsosd_blend_glyph_yuv(&at, 1, W - 1, H - 1, &f);
    CHECK(Y[0] == 235 && Y[(H - 1) * W + (W - 1)] == 235);

    /* RGBA поверх прозорого зберігає альфу символу */
    uint8_t rgba[W * H * 4];
    memset(rgba, 0, sizeof(rgba));
    wsosd_rgba_frame rf = {rgba, W * 4, W, H};
    wsosd_blend_glyph_rgba(&at, 2, 0, 0, &rf);
    CHECK(rgba[3] == 128 && rgba[0] == 255);

    wsosd_atlas_free(&at);
    wsosd_font_free(&font);
}

/* мінімальний PNG без стиснення (RGBA, усе прозоре) заданого розміру */
static void write_blank_png(const char *path, int w, int h)
{
    /* zlib «stored» блоки + CRC32/Adler32, щоб не тягнути бібліотеку в тест */
    static uint32_t crc_tab[256];
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_tab[n] = c;
    }
    size_t raw_len = (size_t)h * (1 + (size_t)w * 4);
    uint8_t *raw = (uint8_t *)calloc(raw_len, 1);   /* фільтр 0 + нулі */
    size_t nblk = (raw_len + 65534) / 65535;
    size_t z_len = 2 + raw_len + nblk * 5 + 4;
    uint8_t *z = (uint8_t *)malloc(z_len), *q = z;
    *q++ = 0x78; *q++ = 0x01;
    uint32_t a1 = 1, a2 = 0;
    for (size_t off = 0; off < raw_len;) {
        size_t n = raw_len - off > 65535 ? 65535 : raw_len - off;
        *q++ = off + n == raw_len;
        *q++ = (uint8_t)n; *q++ = (uint8_t)(n >> 8); *q++ = (uint8_t)~n; *q++ = (uint8_t)(~n >> 8);
        memcpy(q, raw + off, n);
        for (size_t i = 0; i < n; i++) { a1 = (a1 + raw[off + i]) % 65521; a2 = (a2 + a1) % 65521; }
        q += n; off += n;
    }
    uint32_t ad = (a2 << 16) | a1;
    *q++ = (uint8_t)(ad >> 24); *q++ = (uint8_t)(ad >> 16); *q++ = (uint8_t)(ad >> 8); *q++ = (uint8_t)ad;
    FILE *f = fopen(path, "wb");
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    fwrite(sig, 1, 8, f);
    uint8_t ihdr[13] = {0};
    ihdr[0] = (uint8_t)(w >> 24); ihdr[1] = (uint8_t)(w >> 16); ihdr[2] = (uint8_t)(w >> 8); ihdr[3] = (uint8_t)w;
    ihdr[4] = (uint8_t)(h >> 24); ihdr[5] = (uint8_t)(h >> 16); ihdr[6] = (uint8_t)(h >> 8); ihdr[7] = (uint8_t)h;
    ihdr[8] = 8; ihdr[9] = 6;
    struct { const char *t; const uint8_t *d; size_t n; } ch[3] = {{"IHDR", ihdr, 13}, {"IDAT", z, (size_t)(q - z)}, {"IEND", NULL, 0}};
    for (int i = 0; i < 3; i++) {
        uint8_t len[4] = {(uint8_t)(ch[i].n >> 24), (uint8_t)(ch[i].n >> 16), (uint8_t)(ch[i].n >> 8), (uint8_t)ch[i].n};
        fwrite(len, 1, 4, f);
        fwrite(ch[i].t, 1, 4, f);
        if (ch[i].n) fwrite(ch[i].d, 1, ch[i].n, f);
        uint32_t c = 0xFFFFFFFFu;
        for (int k = 0; k < 4; k++) c = crc_tab[(c ^ (uint8_t)ch[i].t[k]) & 255] ^ (c >> 8);
        for (size_t k = 0; k < ch[i].n; k++) c = crc_tab[(c ^ ch[i].d[k]) & 255] ^ (c >> 8);
        c ^= 0xFFFFFFFFu;
        uint8_t cb[4] = {(uint8_t)(c >> 24), (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c};
        fwrite(cb, 1, 4, f);
    }
    fclose(f);
    free(raw);
    free(z);
}

/* вбудовані шрифти: «Авто» за типом ПК, вибір розміру, завантаження з пам'яті */
static void test_builtin_fonts(void)
{
    /* ArduPilot із символами Betaflight: мітка ARDU, але вжито символ, порожній у шрифті ArduPilot */
    {
        wsosd_osd_frame fr;
        memset(&fr, 0, sizeof(fr));
        wsosd_osd_file o;
        memset(&o, 0, sizeof(o));
        o.fc = WSOSD_FC_ARDUPILOT;
        o.frames = &fr;
        o.frame_count = 1;
        fr.cells[0] = 'A';
        fr.cells[1] = 158;   /* є лише в Betaflight */
        CHECK(wsosd_osd_detect_symbols(&o) == WSOSD_FC_BETAFLIGHT);
        fr.cells[1] = 160;   /* є лише в ArduPilot */
        CHECK(wsosd_osd_detect_symbols(&o) == WSOSD_FC_ARDUPILOT);
        o.fc = WSOSD_FC_INAV;
        CHECK(wsosd_osd_detect_symbols(&o) == WSOSD_FC_INAV);
    }
    char r[256], d[96], err[256];
    CHECK(wsosd_font_resolve_fc(WSOSD_FONT_AUTO, 54, WSOSD_FC_INAV, r, sizeof(r)) == 0 && !strcmp(r, "builtin:inav:36"));
    CHECK(wsosd_font_resolve_fc("", 36, WSOSD_FC_ARDUPILOT, r, sizeof(r)) == 0 && !strcmp(r, "builtin:ardu:24"));
    CHECK(wsosd_font_resolve_fc("builtin:auto", 54, WSOSD_FC_UNKNOWN, r, sizeof(r)) == 0 && !strcmp(r, "builtin:btfl:36"));
    CHECK(wsosd_font_resolve_fc("builtin:kiss", 80, WSOSD_FC_UNKNOWN, r, sizeof(r)) == 0 && !strcmp(r, "builtin:ultr:36"));
    CHECK(wsosd_font_resolve_fc("builtin:nonsense", 54, WSOSD_FC_UNKNOWN, r, sizeof(r)) != 0);
    wsosd_font_describe("builtin:inav:36", d, sizeof(d));
    CHECK(!strcmp(d, "INAV 36×54"));
    static const char *all[] = {"builtin:btfl:36", "builtin:btfl:24", "builtin:inav:36", "builtin:inav:24",
                                "builtin:ardu:36", "builtin:ardu:24", "builtin:ultr:36", "builtin:ultr:24"};
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        wsosd_font f;
        int ok = wsosd_font_load(all[i], &f, err, sizeof(err)) == 0;
        CHECK(ok);
        if (!ok) { printf("  %s: %s\n", all[i], err); continue; }
        CHECK(f.char_w == (all[i][strlen(all[i]) - 2] == '3' ? 36 : 24) && f.count >= 256);
        wsosd_font_free(&f);
    }
}

static void test_font_layout(const char *dir)
{
    char path[1024];
    wsosd_path_join(path, sizeof(path), dir, "t_font.png");
    char err[256];
    wsosd_font f;
    /* 72x13824: це 36x54 на 2 сторінки, а НЕ 18x27 на 4 сторінки по 512 */
    write_blank_png(path, 72, 13824);
    CHECK(wsosd_font_load(path, &f, err, sizeof(err)) == 0);
    CHECK(f.char_w == 36 && f.char_h == 54 && f.pages == 2 && f.count == 512);
    wsosd_font_free(&f);
    /* 24x9216: 24x36, одна сторінка */
    write_blank_png(path, 24, 9216);
    CHECK(wsosd_font_load(path, &f, err, sizeof(err)) == 0);
    CHECK(f.char_w == 24 && f.char_h == 36 && f.pages == 1 && f.count == 256);
    wsosd_font_free(&f);
    remove(path);
}

static void test_settings(const char *dir)
{
    char path[1024];
    wsosd_path_join(path, sizeof(path), dir, "t.ini");
    wsosd_settings a, b;
    wsosd_settings_default(&a);
    strcpy(a.encoder, "hevc_nvenc");
    a.quality = 19; a.osd_offset_x = -12; a.srt_enable = 1; a.mask[100] = 1; a.mode = WSOSD_MODE_ALPHA;
    CHECK(wsosd_settings_save(&a, path) == 0);
    wsosd_settings_default(&b);
    CHECK(wsosd_settings_load(&b, path) == 0);
    CHECK(!strcmp(b.encoder, "hevc_nvenc") && b.quality == 19 && b.osd_offset_x == -12);
    CHECK(b.srt_enable == 1 && b.mask[100] == 1 && b.mask[99] == 0 && b.mode == WSOSD_MODE_ALPHA);
    remove(path);
}


static const unsigned char k_zip[] = {80,75,3,4,20,0,0,0,0,0,110,138,122,93,0,0,0,0,0,0,0,0,0,0,0,0,6,0,0,0,80,107,103,45,49,47,80,75,3,4,20,0,0,0,8,0,0,0,33,0,244,54,239,2,53,0,0,0,236,19,0,0,15,0,0,0,80,107,103,45,49,47,97,112,112,47,97,46,116,120,116,237,200,49,13,0,32,12,0,48,43,136,225,231,192,16,65,4,66,184,248,176,176,57,66,7,73,123,54,110,142,56,177,115,229,44,173,215,18,66,8,33,132,16,66,8,33,132,16,66,136,31,227,1,80,75,3,4,20,0,0,0,0,0,0,0,33,0,243,134,53,135,6,0,0,0,6,0,0,0,16,0,0,0,80,107,103,45,49,47,82,69,65,68,77,69,46,116,120,116,114,101,97,100,109,101,80,75,1,2,20,3,20,0,0,0,0,0,110,138,122,93,0,0,0,0,0,0,0,0,0,0,0,0,6,0,0,0,0,0,0,0,0,0,16,0,253,65,0,0,0,0,80,107,103,45,49,47,80,75,1,2,20,3,20,0,0,0,8,0,0,0,33,0,244,54,239,2,53,0,0,0,236,19,0,0,15,0,0,0,0,0,0,0,0,0,0,0,128,1,36,0,0,0,80,107,103,45,49,47,97,112,112,47,97,46,116,120,116,80,75,1,2,20,3,20,0,0,0,0,0,0,0,33,0,243,134,53,135,6,0,0,0,6,0,0,0,16,0,0,0,0,0,0,0,0,0,0,0,128,1,134,0,0,0,80,107,103,45,49,47,82,69,65,68,77,69,46,116,120,116,80,75,5,6,0,0,0,0,3,0,3,0,175,0,0,0,186,0,0,0,0,0};

static void test_unzip(const char *dir)
{
    char zp[1024], dst[1024], f1[1200], f2[1200], err[256] = "";
    wsosd_path_join(zp, sizeof(zp), dir, "t_update.zip");
    wsosd_path_join(dst, sizeof(dst), dir, "t_unzip");
    FILE *f = fopen(zp, "wb");
    CHECK(f && fwrite(k_zip, 1, sizeof(k_zip), f) == sizeof(k_zip));
    if (f) fclose(f);
    CHECK(wsosd_unzip(zp, dst, 1, err, sizeof(err)) == 0);
    wsosd_path_join(f1, sizeof(f1), dst, "app\\a.txt");
    wsosd_path_join(f2, sizeof(f2), dst, "README.txt");
    CHECK(wsosd_file_size(f1) == 5100);
    CHECK(wsosd_file_size(f2) == 6);
    CHECK(wsosd_version_code("v0.4.10") > wsosd_version_code("0.4.9"));
    CHECK(wsosd_version_code("v1.0.0") > wsosd_version_code("v0.9.99"));
    remove(f1);
    remove(f2);
    remove(zp);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    test_osd(dir);
    test_srt(dir);
    test_layout();
    test_blend();
    test_settings(dir);
    test_font_layout(dir);
    test_builtin_fonts();
    test_unzip(dir);
    printf(g_fail ? "не пройдено перевірок: %d\n" : "усі тести пройдено\n", g_fail);
    return g_fail ? 1 : 0;
}
