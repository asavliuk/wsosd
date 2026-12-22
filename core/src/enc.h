/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Налаштування кодера — спільне для рендеру і перевірки кодерів. */
#ifndef WSOSD_ENC_H
#define WSOSD_ENC_H

#include "wsosd/wsosd.h"

#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixfmt.h>

typedef struct {
    AVCodecContext *ctx;
    enum AVPixelFormat sw_fmt;   /* формат, у якому треба подавати кадри    */
    AVBufferRef *hw_device;      /* задано, якщо кадри треба вивантажувати на GPU */
    AVBufferRef *hw_frames;
} wsosd_encoder;

typedef struct {
    int w, h;
    AVRational time_base;
    AVRational frame_rate;
    int alpha;                          /* потрібен формат з альфа-каналом  */
    enum AVPixelFormat prefer;          /* формат, який хочемо подавати     */
    enum AVColorPrimaries primaries;
    enum AVColorTransferCharacteristic trc;
    enum AVColorSpace colorspace;
    enum AVColorRange range;
    int global_header;                  /* мультиплексору потрібні extradata */
} wsosd_enc_params;

int  wsosd_enc_open(wsosd_encoder *e, const char *name, const wsosd_enc_params *p,
                    const wsosd_settings *s, char *err, size_t errlen);
void wsosd_enc_close(wsosd_encoder *e);

/* Список форматів пікселів кодера (закінчується AV_PIX_FMT_NONE) або NULL. */
const enum AVPixelFormat *wsosd_codec_pix_fmts(const AVCodec *c);

/* Типове розширення контейнера для кодера ("mp4", "mov", "mkv", "webm"). */
const char *wsosd_enc_default_ext(const char *name, int alpha);

#endif
