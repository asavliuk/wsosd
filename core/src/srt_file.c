/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Телеметрія .srt від Walksnail. Текстові рядки містять пари "Ключ:Значення", напр.
 *   Signal:4 CH:7 FlightTime:0 SBat:16.7V GBat:12.5V Delay:25ms Bitrate:25.0Mbps Distance:1m
 * Порядок і набір полів залежать від версії прошивки, тож парсер шукає ключі,
 * а не один фіксований формат рядка. */
#include "wsosd/wsosd.h"
#include "platform.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static int parse_timestamp(const char *s, double *out)
{
    int h, m, sec, ms;
    if (sscanf(s, "%d:%d:%d%*[,.]%d", &h, &m, &sec, &ms) != 4) return -1;
    *out = h * 3600.0 + m * 60.0 + sec + ms / 1000.0;
    return 0;
}

/* шукає "Ключ:" як окреме слово (на початку або після не літери/цифри) */
static const char *find_key(const char *line, const char *key)
{
    size_t kl = strlen(key);
    const char *p = line;
    while ((p = strstr(p, key)) != NULL) {
        if ((p == line || !isalnum((unsigned char)p[-1])) && p[kl] == ':') return p + kl + 1;
        p += kl;
    }
    return NULL;
}

static int get_int(const char *line, const char *key, int *out)
{
    const char *v = find_key(line, key);
    if (!v) return 0;
    *out = (int)strtol(v, NULL, 10);
    return 1;
}

static int get_float(const char *line, const char *key, float *out)
{
    const char *v = find_key(line, key);
    if (!v) return 0;
    char *end = NULL;
    double d = strtod(v, &end);
    if (end && (*end == 'K' || *end == 'k') && !strncmp(key, "Bitrate", 7)) d /= 1000.0;
    *out = (float)d;
    return 1;
}

static void parse_text(wsosd_srt_entry *e, const char *line)
{
    int got = 0;
    got += get_int(line, "Signal", &e->signal);
    if (!got) got += get_int(line, "MCS", &e->signal);
    got += get_int(line, "CH", &e->channel);
    got += get_int(line, "FlightTime", &e->flight_time_s);
    got += get_float(line, "SBat", &e->sky_bat_v);
    got += get_float(line, "GBat", &e->ground_bat_v);
    got += get_int(line, "Delay", &e->latency_ms);
    got += get_float(line, "Bitrate", &e->bitrate_mbps);
    got += get_int(line, "Distance", &e->distance_m);
    if (got) e->has_data = 1;
}

int wsosd_srt_load(const char *path, wsosd_srt_file *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof(*out));
    size_t size;
    char *data = (char *)wsosd_read_file(path, &size);
    if (!data) {
        snprintf(err, errlen, "не вдалося прочитати файл SRT '%s'", path);
        return -1;
    }

    size_t cap = 256;
    out->entries = (wsosd_srt_entry *)calloc(cap, sizeof(wsosd_srt_entry));
    if (!out->entries) { free(data); snprintf(err, errlen, "бракує пам'яті"); return -1; }

    char *p = data;
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;

    wsosd_srt_entry cur;
    int have_time = 0;
    while (*p) {
        char *eol = p;
        while (*eol && *eol != '\n') eol++;
        char save = *eol;
        *eol = 0;
        size_t l = strlen(p);
        if (l && p[l - 1] == '\r') p[l - 1] = 0;

        char *arrow = strstr(p, "-->");
        if (arrow) {
            memset(&cur, 0, sizeof(cur));
            if (parse_timestamp(p, &cur.start_s) == 0 && parse_timestamp(arrow + 3 + strspn(arrow + 3, " "), &cur.end_s) == 0)
                have_time = 1;
        } else if (*p == 0) {
            /* порожній рядок завершує блок */
            if (have_time) {
                if (out->count == cap) {
                    cap *= 2;
                    wsosd_srt_entry *n = (wsosd_srt_entry *)realloc(out->entries, cap * sizeof(*n));
                    if (!n) break;
                    out->entries = n;
                }
                out->entries[out->count++] = cur;
                have_time = 0;
            }
        } else if (have_time) {
            parse_text(&cur, p);
        }

        *eol = save;
        p = save ? eol + 1 : eol;
    }
    if (have_time) {
        if (out->count == cap) {
            wsosd_srt_entry *n = (wsosd_srt_entry *)realloc(out->entries, (cap + 1) * sizeof(*n));
            if (n) out->entries = n;
            else goto done;
        }
        out->entries[out->count++] = cur;
    }
done:
    free(data);
    if (out->count == 0) {
        wsosd_srt_free(out);
        snprintf(err, errlen, "у файлі SRT '%s' немає записів", path);
        return -1;
    }
    return 0;
}

void wsosd_srt_free(wsosd_srt_file *f)
{
    if (!f) return;
    free(f->entries);
    memset(f, 0, sizeof(*f));
}

size_t wsosd_srt_format(const wsosd_srt_entry *e, unsigned fields, char *buf, size_t buflen)
{
    size_t n = 0;
    buf[0] = 0;
    if (!e || !e->has_data) return 0;
#define APPEND(...) do { if (n < buflen) n += (size_t)snprintf(buf + n, buflen - n, __VA_ARGS__); } while (0)
    if (fields & WSOSD_SRT_TIME)
        APPEND("TIME:%d:%02d  ", e->flight_time_s / 60, e->flight_time_s % 60);
    if (fields & WSOSD_SRT_SBAT)
        APPEND("SBAT:%4.1fV  ", e->sky_bat_v);
    if (fields & WSOSD_SRT_GBAT)
        APPEND("GBAT:%4.1fV  ", e->ground_bat_v);
    if (fields & WSOSD_SRT_SIGNAL)
        APPEND("SIGNAL:%d  ", e->signal);
    if (fields & WSOSD_SRT_LATENCY)
        APPEND("LATENCY:%3dMS  ", e->latency_ms);
    if (fields & WSOSD_SRT_BITRATE)
        APPEND("BITRATE:%4.1fMBPS  ", e->bitrate_mbps);
    if (fields & WSOSD_SRT_DISTANCE) {
        if (e->distance_m > 999) APPEND("DISTANCE:%.2fKM", e->distance_m / 1000.0);
        else APPEND("DISTANCE:%3dM", e->distance_m);
    }
#undef APPEND
    if (n >= buflen) n = buflen - 1;
    /* прибираємо пробіли в кінці */
    while (n > 0 && buf[n - 1] == ' ') buf[--n] = 0;
    return n;
}
