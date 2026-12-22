/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Демультиплексування і декодування відео DVR, за можливості апаратне.
 * Кадри завжди повертаються в оперативній пам'яті. */
#ifndef WSOSD_MEDIA_H
#define WSOSD_MEDIA_H

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>

typedef void (*wsosd_packet_cb)(void *user, AVPacket *pkt);

typedef struct {
    AVFormatContext *ic;
    int vidx, aidx;
    AVStream *vst, *ast;
    AVCodecContext *dec;
    AVBufferRef *hw_dev;
    enum AVPixelFormat hw_fmt;
    const char *hw_name;
    int hw_active;          /* кадри справді прийшли з апаратного декодера */
    AVPacket *pkt;
    AVFrame *frame, *sw;
    int draining, finished;
    double duration;        /* секунди, 0 якщо невідомо */
    AVRational fps;
    int64_t origin_us;      /* початок шкали часу (час старту контейнера) */
} wsosd_input;

int  wsosd_input_open(wsosd_input *in, const char *path, int hw_decode, char *err, size_t errlen);
void wsosd_input_close(wsosd_input *in);

/* 0 = кадр у *out (належить `in`), 1 = кінець потоку, <0 = помилка.
 * Пакети звукового потоку передаються в on_packet (може бути NULL). */
int  wsosd_input_next(wsosd_input *in, AVFrame **out, wsosd_packet_cb on_packet, void *user,
                      char *err, size_t errlen);

int  wsosd_input_seek(wsosd_input *in, double t);

/* час кадру в секундах від початку шкали часу */
double wsosd_input_frame_time(const wsosd_input *in, const AVFrame *f);

#endif
