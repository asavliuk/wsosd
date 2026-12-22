/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Зведення про політ для черги: дата, тривалість, відстань, напруга. */
#include "wsosd/wsosd.h"
#include "platform.h"

#include <libavformat/avformat.h>
#include <string.h>

#define OSD_HEADER_BYTES 40
#define OSD_FRAME_BYTES (4 + WSOSD_CELLS * 2)

static uint32_t rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Тривалість .osd за першою та останньою мітками часу, без читання всього файлу. */
static double osd_duration(const char *path, char *fc, size_t fclen)
{
    int64_t size = wsosd_file_size(path);
    if (size < OSD_HEADER_BYTES + OSD_FRAME_BYTES) return 0;
    uint8_t hdr[4], a[4], b[4];
    if (wsosd_read_at(path, 0, hdr, 4) == 4) {
        static const struct { const char *tag, *name; } k[] = {
            {"BTFL", "Betaflight"}, {"INAV", "INAV"}, {"ARDU", "ArduPilot"}, {"KISS", "KISS"}, {"ULTR", "KISS Ultra"},
            {"EMUF", "EmuFlight"}, {"RTFL", "Rotorflight"}, {"QUIC", "Quicksilver"}, {"PX4 ", "PX4"}};
        for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++)
            if (!memcmp(hdr, k[i].tag, 4)) wsosd_strlcpy(fc, k[i].name, fclen);
    }
    int64_t n = (size - OSD_HEADER_BYTES) / OSD_FRAME_BYTES;
    if (wsosd_read_at(path, OSD_HEADER_BYTES, a, 4) != 4) return 0;
    if (wsosd_read_at(path, OSD_HEADER_BYTES + (n - 1) * OSD_FRAME_BYTES, b, 4) != 4) return 0;
    uint32_t t0 = rd_u32(a), t1 = rd_u32(b);
    if (t1 < t0) return 0;
    double interval = n > 1 ? (double)(t1 - t0) / (double)(n - 1) : 100.0;
    return (t1 + interval) / 1000.0;
}

static double video_duration(const char *path)
{
    AVFormatContext *ic = NULL;
    if (avformat_open_input(&ic, path, NULL, NULL) < 0) return 0;
    double d = 0;
    /* у MP4 тривалість є в заголовку — find_stream_info не потрібен */
    if (ic->duration > 0) d = ic->duration / (double)AV_TIME_BASE;
    avformat_close_input(&ic);
    return d;
}

void wsosd_flight_info_get(const char *video, const char *osd, const char *srt, wsosd_flight_info *out)
{
    memset(out, 0, sizeof(*out));
    out->max_distance_m = -1;
    out->max_flight_time_s = -1;
    const char *ref = (video && *video) ? video : ((osd && *osd) ? osd : srt);
    if (ref && *ref) out->file_time = wsosd_file_mtime(ref);

    if (srt && *srt) {
        wsosd_srt_file f;
        char err[256];
        if (wsosd_srt_load(srt, &f, err, sizeof(err)) == 0) {
            out->duration_s = f.entries[f.count - 1].end_s;
            for (size_t i = 0; i < f.count; i++) {
                const wsosd_srt_entry *e = &f.entries[i];
                if (!e->has_data) continue;
                if (e->distance_m > out->max_distance_m) out->max_distance_m = e->distance_m;
                if (e->flight_time_s > out->max_flight_time_s) out->max_flight_time_s = e->flight_time_s;
                if (e->sky_bat_v > 1.0f && (out->min_sky_v == 0 || e->sky_bat_v < out->min_sky_v))
                    out->min_sky_v = e->sky_bat_v;
            }
            wsosd_srt_free(&f);
        }
    }
    if (osd && *osd) {
        double d = osd_duration(osd, out->fc, sizeof(out->fc));
        if (out->duration_s <= 0) out->duration_s = d;
    }
    /* тривалість — саме відео (відрізки й шкала підрізки рахуються в часі відео) */
    if (video && *video) {
        double vd = video_duration(video);
        if (vd > 0) out->duration_s = vd;
    }
}

/* ------------------------------------------------------------------ */
/* опис готового файлу                                                 */
/* ------------------------------------------------------------------ */

int wsosd_media_summary(const char *path, char *summary, size_t n, char *params, size_t pn)
{
    if (summary && n) summary[0] = 0;
    if (params && pn) params[0] = 0;
    int64_t size = wsosd_file_size(path);
    if (size < 0) return -1;
    AVFormatContext *ic = NULL;
    if (avformat_open_input(&ic, path, NULL, NULL) < 0) {
        snprintf(summary, n, "%.2f МБ", size / 1e6);
        return 0;
    }
    avformat_find_stream_info(ic, NULL);
    int vi = av_find_best_stream(ic, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    char v[128] = "";
    if (vi >= 0) {
        AVStream *st = ic->streams[vi];
        double fps = st->avg_frame_rate.num ? av_q2d(st->avg_frame_rate) : av_q2d(st->r_frame_rate);
        const char *codec = avcodec_get_name(st->codecpar->codec_id);
        if (!strcmp(codec, "h264")) codec = "H.264";
        else if (!strcmp(codec, "hevc")) codec = "H.265";
        else if (!strcmp(codec, "av1")) codec = "AV1";
        snprintf(v, sizeof(v), "%d×%d, %.3g к/с, %s, ", st->codecpar->width, st->codecpar->height, fps, codec);
    }
    double d = ic->duration > 0 ? ic->duration / (double)AV_TIME_BASE : 0;
    int m = (int)(d / 60), sec = (int)(d - m * 60);
    snprintf(summary, n, "%s%d:%02d, %.2f МБ", v, m, sec, size / 1e6);
    const AVDictionaryEntry *e = av_dict_get(ic->metadata, "comment", NULL, 0);
    if (e && params && !strncmp(e->value, "wsosd", 5)) wsosd_strlcpy(params, e->value, pn);
    avformat_close_input(&ic);
    return 0;
}

/* ------------------------------------------------------------------ */
/* метадані файлу — для пункту меню «Метадані…»                        */
/* ------------------------------------------------------------------ */

#include <libavcodec/avcodec.h>
#include <libavutil/pixdesc.h>
#include <time.h>

static void fmt_dur(double s, char *b, size_t n)
{
    if (s < 0) s = 0;
    int h = (int)(s / 3600), m = (int)(s / 60) % 60;
    double sec = s - h * 3600 - m * 60;
    if (h) snprintf(b, n, "%d:%02d:%04.1f", h, m, sec);
    else snprintf(b, n, "%d:%04.1f", m, sec);
}

#define ADD(...)                                                                 \
    do {                                                                         \
        if (len < n) len += snprintf(out + len, n - len, __VA_ARGS__);           \
    } while (0)

int wsosd_media_info(const char *path, char *out, size_t n)
{
    size_t len = 0;
    out[0] = 0;
    int64_t size = wsosd_file_size(path);
    if (size < 0) {
        ADD("файл не знайдено");
        return -1;
    }
    ADD("%s\n", wsosd_path_basename(path));
    ADD("Розмір: %.2f МБ (%lld байт)\n", size / 1e6, (long long)size);
    time_t mt = (time_t)wsosd_file_mtime(path);
    struct tm *lt = mt > 0 ? localtime(&mt) : NULL;
    if (lt) {
        char d[64];
        strftime(d, sizeof(d), "%d.%m.%Y %H:%M:%S", lt);
        ADD("Змінено: %s\n", d);
    }
    AVFormatContext *ic = NULL;
    if (avformat_open_input(&ic, path, NULL, NULL) < 0) {
        ADD("\nНе вдалося прочитати як відео.");
        return 0;
    }
    avformat_find_stream_info(ic, NULL);
    char d[32];
    fmt_dur(ic->duration > 0 ? ic->duration / (double)AV_TIME_BASE : 0, d, sizeof(d));
    ADD("\nКонтейнер: %s · тривалість %s", ic->iformat ? ic->iformat->name : "?", d);
    if (ic->bit_rate > 0) ADD(" · %.1f Мбіт/с", ic->bit_rate / 1e6);
    ADD("\n");
    for (unsigned i = 0; i < ic->nb_streams; i++) {
        AVStream *st = ic->streams[i];
        AVCodecParameters *p = st->codecpar;
        const AVCodecDescriptor *cd = avcodec_descriptor_get(p->codec_id);
        const char *cn = cd ? cd->name : "?";
        if (p->codec_type == AVMEDIA_TYPE_VIDEO) {
            if (st->disposition & AV_DISPOSITION_ATTACHED_PIC) continue;
            double fps = st->avg_frame_rate.num > 0 ? av_q2d(st->avg_frame_rate) : av_q2d(st->r_frame_rate);
            const char *prof = avcodec_profile_name(p->codec_id, p->profile);
            const char *pf = av_get_pix_fmt_name((enum AVPixelFormat)p->format);
            ADD("Відео: %s%s%s%s, %d×%d, %.3g к/с", cn, prof ? " (" : "", prof ? prof : "", prof ? ")" : "",
                p->width, p->height, fps);
            if (pf) ADD(", %s", pf);
            if (p->color_primaries != AVCOL_PRI_UNSPECIFIED) ADD(", %s", av_color_primaries_name(p->color_primaries));
            if (p->bit_rate > 0) ADD(", %.1f Мбіт/с", p->bit_rate / 1e6);
            if (st->nb_frames > 0) ADD(", кадрів %lld", (long long)st->nb_frames);
            ADD("\n");
        } else if (p->codec_type == AVMEDIA_TYPE_AUDIO) {
            ADD("Звук: %s, %.1f кГц, каналів %d", cn, p->sample_rate / 1000.0, p->ch_layout.nb_channels);
            if (p->bit_rate > 0) ADD(", %lld кбіт/с", (long long)(p->bit_rate / 1000));
            ADD("\n");
        } else if (p->codec_type == AVMEDIA_TYPE_DATA || p->codec_type == AVMEDIA_TYPE_SUBTITLE) {
            ADD("Інший потік: %s\n", cn);
        }
    }
    /* теги файлу й потоків */
    int head = 0;
    const AVDictionaryEntry *e = NULL;
    while ((e = av_dict_iterate(ic->metadata, e)) != NULL) {
        if (!head++) ADD("\nТеги:\n");
        ADD("  %s: %.300s\n", e->key, e->value);
    }
    for (unsigned i = 0; i < ic->nb_streams; i++) {
        e = NULL;
        while ((e = av_dict_iterate(ic->streams[i]->metadata, e)) != NULL) {
            if (!strcmp(e->key, "handler_name") || !strcmp(e->key, "vendor_id") || !strcmp(e->key, "language")) continue;
            if (!head++) ADD("\nТеги:\n");
            ADD("  [%u] %s: %.200s\n", i, e->key, e->value);
        }
    }
    avformat_close_input(&ic);
    return 0;
}
