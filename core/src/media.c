/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
#include "media.h"

#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
#include <string.h>
#include <stdio.h>

static enum AVPixelFormat get_hw_format(AVCodecContext *ctx, const enum AVPixelFormat *fmts)
{
    const wsosd_input *in = (const wsosd_input *)ctx->opaque;
    for (const enum AVPixelFormat *p = fmts; *p != AV_PIX_FMT_NONE; p++)
        if (in && *p == in->hw_fmt) return *p;
    /* для цього потоку апаратного шляху немає: переходимо на програмне декодування */
    for (const enum AVPixelFormat *p = fmts; *p != AV_PIX_FMT_NONE; p++) {
        const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(*p);
        if (d && !(d->flags & AV_PIX_FMT_FLAG_HWACCEL)) return *p;
    }
    return fmts[0];
}

static int try_hw(wsosd_input *in, const AVCodec *codec)
{
    static const enum AVHWDeviceType types[] = {
        AV_HWDEVICE_TYPE_D3D11VA, AV_HWDEVICE_TYPE_CUDA, AV_HWDEVICE_TYPE_DXVA2,
        AV_HWDEVICE_TYPE_NONE
    };
    for (int t = 0; types[t] != AV_HWDEVICE_TYPE_NONE; t++) {
        enum AVPixelFormat fmt = AV_PIX_FMT_NONE;
        for (int i = 0;; i++) {
            const AVCodecHWConfig *cfg = avcodec_get_hw_config(codec, i);
            if (!cfg) break;
            if ((cfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) && cfg->device_type == types[t]) {
                fmt = cfg->pix_fmt;
                break;
            }
        }
        if (fmt == AV_PIX_FMT_NONE) continue;
        AVBufferRef *dev = NULL;
        int lvl = av_log_get_level();
        av_log_set_level(AV_LOG_QUIET);   /* відсутні драйвери — це нормально */
        int ret = av_hwdevice_ctx_create(&dev, types[t], NULL, NULL, 0);
        av_log_set_level(lvl);
        if (ret < 0) continue;
        in->hw_dev = dev;
        in->hw_fmt = fmt;
        in->hw_name = av_hwdevice_get_type_name(types[t]);
        return 1;
    }
    return 0;
}

int wsosd_input_open(wsosd_input *in, const char *path, int hw_decode, char *err, size_t errlen)
{
    memset(in, 0, sizeof(*in));
    in->vidx = in->aidx = -1;
    in->hw_fmt = AV_PIX_FMT_NONE;
    int ret = avformat_open_input(&in->ic, path, NULL, NULL);
    if (ret < 0) {
        snprintf(err, errlen, "не вдалося відкрити відео '%s': %s", path, av_err2str(ret));
        return -1;
    }
    if ((ret = avformat_find_stream_info(in->ic, NULL)) < 0) {
        snprintf(err, errlen, "не вдалося прочитати параметри потоків: %s", av_err2str(ret));
        wsosd_input_close(in);
        return -1;
    }
    const AVCodec *codec = NULL;
    in->vidx = av_find_best_stream(in->ic, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (in->vidx < 0 || !codec) {
        snprintf(err, errlen, "у '%s' немає відеопотоку, який можна декодувати", path);
        wsosd_input_close(in);
        return -1;
    }
    in->vst = in->ic->streams[in->vidx];
    in->aidx = av_find_best_stream(in->ic, AVMEDIA_TYPE_AUDIO, -1, in->vidx, NULL, 0);
    if (in->aidx >= 0) in->ast = in->ic->streams[in->aidx];
    else in->aidx = -1;

    /* потрібне лише відео (+ звук для копіювання) */
    for (unsigned i = 0; i < in->ic->nb_streams; i++)
        if ((int)i != in->vidx && (int)i != in->aidx) in->ic->streams[i]->discard = AVDISCARD_ALL;

    in->dec = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(in->dec, in->vst->codecpar);
    in->dec->pkt_timebase = in->vst->time_base;
    in->dec->thread_count = 0;
    in->dec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    in->dec->opaque = in;
    if (hw_decode && try_hw(in, codec)) {
        in->dec->hw_device_ctx = av_buffer_ref(in->hw_dev);
        in->dec->get_format = get_hw_format;
    }
    if ((ret = avcodec_open2(in->dec, codec, NULL)) < 0) {
        snprintf(err, errlen, "не вдалося запустити декодер: %s", av_err2str(ret));
        wsosd_input_close(in);
        return -1;
    }

    in->pkt = av_packet_alloc();
    in->frame = av_frame_alloc();
    in->sw = av_frame_alloc();

    in->fps = av_guess_frame_rate(in->ic, in->vst, NULL);
    if (in->fps.num <= 0 || in->fps.den <= 0) in->fps = (AVRational){60, 1};
    if (in->vst->duration > 0) in->duration = in->vst->duration * av_q2d(in->vst->time_base);
    else if (in->ic->duration > 0) in->duration = in->ic->duration / (double)AV_TIME_BASE;
    in->origin_us = in->ic->start_time != AV_NOPTS_VALUE ? in->ic->start_time : 0;
    return 0;
}

void wsosd_input_close(wsosd_input *in)
{
    if (in->dec) avcodec_free_context(&in->dec);
    if (in->ic) avformat_close_input(&in->ic);
    av_buffer_unref(&in->hw_dev);
    av_packet_free(&in->pkt);
    av_frame_free(&in->frame);
    av_frame_free(&in->sw);
}

static int receive(wsosd_input *in, AVFrame **out, char *err, size_t errlen)
{
    int ret = avcodec_receive_frame(in->dec, in->frame);
    if (ret == AVERROR(EAGAIN)) return 2;
    if (ret == AVERROR_EOF) { in->finished = 1; return 1; }
    if (ret < 0) {
        snprintf(err, errlen, "помилка декодування: %s", av_err2str(ret));
        return -1;
    }
    if (in->frame->format == in->hw_fmt && in->hw_fmt != AV_PIX_FMT_NONE) {
        in->hw_active = 1;
        av_frame_unref(in->sw);
        if ((ret = av_hwframe_transfer_data(in->sw, in->frame, 0)) < 0) {
            snprintf(err, errlen, "не вдалося забрати кадр з GPU: %s", av_err2str(ret));
            return -1;
        }
        av_frame_copy_props(in->sw, in->frame);
        av_frame_unref(in->frame);
        *out = in->sw;
    } else {
        *out = in->frame;
    }
    return 0;
}

int wsosd_input_next(wsosd_input *in, AVFrame **out, wsosd_packet_cb on_packet, void *user,
                     char *err, size_t errlen)
{
    if (in->finished) return 1;
    for (;;) {
        int r = receive(in, out, err, errlen);
        if (r != 2) return r;
        if (in->draining) { in->finished = 1; return 1; }

        int ret = av_read_frame(in->ic, in->pkt);
        if (ret < 0) {
            /* кінець файлу (або помилка читання): дочитуємо декодер */
            avcodec_send_packet(in->dec, NULL);
            in->draining = 1;
            continue;
        }
        if (in->pkt->stream_index == in->vidx) {
            ret = avcodec_send_packet(in->dec, in->pkt);
            av_packet_unref(in->pkt);
            if (ret < 0 && ret != AVERROR(EAGAIN) && ret != AVERROR_INVALIDDATA) {
                snprintf(err, errlen, "помилка декодування: %s", av_err2str(ret));
                return -1;
            }
        } else {
            if (in->pkt->stream_index == in->aidx && on_packet) on_packet(user, in->pkt);
            av_packet_unref(in->pkt);
        }
    }
}

int wsosd_input_seek(wsosd_input *in, double t)
{
    int64_t ts = in->origin_us + (int64_t)(t * AV_TIME_BASE);
    int ret = avformat_seek_file(in->ic, -1, INT64_MIN, ts, ts, AVSEEK_FLAG_BACKWARD);
    avcodec_flush_buffers(in->dec);
    in->draining = 0;
    in->finished = 0;
    return ret;
}

double wsosd_input_frame_time(const wsosd_input *in, const AVFrame *f)
{
    int64_t pts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
    if (pts == AV_NOPTS_VALUE) return 0;
    return pts * av_q2d(in->vst->time_base) - in->origin_us / (double)AV_TIME_BASE;
}
