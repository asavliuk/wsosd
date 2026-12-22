/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Склейка: заставка + основне відео + кінцева заставка -> один файл.
 * Усі частини декодуються й кодуються заново до спільних розміру й частоти кадрів
 * основного відео (з чорними полями, якщо пропорції різні); звук — AAC 48 кГц стерео,
 * для частин без звуку — тиша. Зі стисненням бюджет рахується на весь ролик. */
#include "wsosd/wsosd.h"
#include "platform.h"
#include "media.h"
#include "enc.h"

#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define JOIN_RATE 48000

typedef struct {
    const wsosd_settings *s;
    char *err;
    size_t errlen;
    volatile int *cancel;
    wsosd_progress_cb cb;
    void *user;

    AVFormatContext *oc;
    AVStream *vst, *ast;
    wsosd_encoder venc;
    int venc_open;
    AVCodecContext *aenc;
    AVPacket *pkt;
    AVFrame *vf, *hwf, *af;
    struct SwsContext *sws;
    SwrContext *swr;
    AVAudioFifo *fifo;
    int W, H;
    AVRational fps;
    int64_t last_slot;          /* номер останнього закодованого кадру */
    int64_t samples_in, samples_out;
    double total_s, done_s, t_start, t_report;
    int64_t frames;

    /* поточна частина */
    wsosd_input in;
    AVCodecContext *adec;
    AVFrame *adf;
    double offset_s, first_t;
    int have_first;

    /* переходи між частинами */
    int trans;                  /* 1 — хоч одна межа має перехід */
    int bnd[8];                 /* перехід між частинами i та i+1: WSOSD_TRANS_* */
    double T;                   /* тривалість переходу, с */
    const double *durs;         /* тривалості частин */
    int part, n_parts;
    double part_start, part_end;    /* межі поточної частини на спільній шкалі, с */
    int64_t cut_slot;           /* «наплив»: кадри від цього слота — у хвіст (-1 — немає) */
    AVFrame **xa, **xb;         /* хвіст попередньої частини / хвіст поточної */
    int nxa, nxb, xcap;
    int64_t xstart_slot;        /* звідки поточна частина змішується з хвостом попередньої */
    AVFrame *tmp;               /* змішаний кадр */
    float *atail[2];            /* звук хвоста попередньої частини (для напливу) */
    int64_t atail_n, atail_cap, acut;   /* acut — номер семпла, де почалась нова частина */
    float *atail_new[2];        /* звук хвоста поточної частини */
    int64_t atail_new_n;
} join_ctx;

static int cancelled(join_ctx *j) { return j->cancel && *j->cancel; }

static void report(join_ctx *j, double t, int force)
{
    if (!j->cb) return;
    double now = wsosd_time_now();
    if (!force && now - j->t_report < 0.2) return;
    j->t_report = now;
    wsosd_progress p;
    memset(&p, 0, sizeof(p));
    p.elapsed = now - j->t_start;
    p.frames_done = j->frames;
    p.fps = p.elapsed > 0 ? j->frames / p.elapsed : 0;
    p.speed = p.elapsed > 0 ? t / p.elapsed : 0;
    p.out_w = j->W;
    p.out_h = j->H;
    p.out_fps = av_q2d(j->fps);
    p.progress = force ? 1.0 : (j->total_s > 0 ? t / j->total_s : 0);
    if (p.progress > 1) p.progress = 1;
    j->cb(j->user, &p);
}

static int write_pkt(join_ctx *j, AVCodecContext *c, AVStream *st)
{
    for (;;) {
        int ret = avcodec_receive_packet(c, j->pkt);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) return 0;
        if (ret < 0) {
            snprintf(j->err, j->errlen, "помилка кодування: %s", av_err2str(ret));
            return -1;
        }
        av_packet_rescale_ts(j->pkt, c->time_base, st->time_base);
        j->pkt->stream_index = st->index;
        if ((ret = av_interleaved_write_frame(j->oc, j->pkt)) < 0) {
            snprintf(j->err, j->errlen, "помилка запису: %s", av_err2str(ret));
            return -1;
        }
    }
}

/* ------------------------------------------------------------------ */
/* звук                                                                */
/* ------------------------------------------------------------------ */

static int audio_encode_ready(join_ctx *j, int flush)
{
    if (!j->aenc) return 0;
    int fs = j->aenc->frame_size > 0 ? j->aenc->frame_size : 1024;
    while (av_audio_fifo_size(j->fifo) >= fs || (flush && av_audio_fifo_size(j->fifo) > 0)) {
        int n = av_audio_fifo_size(j->fifo);
        if (n > fs) n = fs;
        av_frame_unref(j->af);
        j->af->nb_samples = n;
        j->af->format = j->aenc->sample_fmt;
        j->af->sample_rate = JOIN_RATE;
        av_channel_layout_copy(&j->af->ch_layout, &j->aenc->ch_layout);
        if (av_frame_get_buffer(j->af, 0) < 0) return -1;
        av_audio_fifo_read(j->fifo, (void **)j->af->data, n);
        j->af->pts = j->samples_out;
        j->samples_out += n;
        if (avcodec_send_frame(j->aenc, j->af) < 0) return -1;
        if (write_pkt(j, j->aenc, j->ast) < 0) return -1;
    }
    return 0;
}

static void audio_silence(join_ctx *j, int64_t n)
{
    if (!j->aenc || n <= 0) return;
    AVFrame *z = av_frame_alloc();
    while (z && n > 0) {
        int k = n > 4096 ? 4096 : (int)n;
        av_frame_unref(z);
        z->nb_samples = k;
        z->format = j->aenc->sample_fmt;
        av_channel_layout_copy(&z->ch_layout, &j->aenc->ch_layout);
        if (av_frame_get_buffer(z, 0) < 0) break;
        av_samples_set_silence(z->data, 0, k, j->aenc->ch_layout.nb_channels, j->aenc->sample_fmt);
        av_audio_fifo_write(j->fifo, (void **)z->data, k);
        j->samples_in += k;
        n -= k;
    }
    av_frame_free(&z);
}

/* гучність у точці t для переходу «через колір»: затихання в кінці частини й наростання на початку */
static int is_color(int tr) { return tr == WSOSD_TRANS_BLACK || tr == WSOSD_TRANS_WHITE; }

/* перехід на початку / в кінці поточної частини */
static int tr_in(const join_ctx *j) { return j->part > 0 ? j->bnd[j->part - 1] : WSOSD_TRANS_NONE; }
static int tr_out(const join_ctx *j) { return j->part < j->n_parts - 1 ? j->bnd[j->part] : WSOSD_TRANS_NONE; }

static double fade_gain(const join_ctx *j, double t)
{
    double h = j->T / 2, g = 1.0;
    if (is_color(tr_out(j)) && j->part_end > j->part_start && t > j->part_end - h)
        g = fmax(0.0, (j->part_end - t) / h);
    if (is_color(tr_in(j)) && t < j->part_start + h) g = fmin(g, fmax(0.0, (t - j->part_start) / h));
    return g;
}

/* звук частини -> черга кодера, з переходами: затихання/наростання й «наплив» (змішування з хвостом) */
static void audio_push(join_ctx *j, float **d, int n)
{
    int ch = 2;
    int effects = j->trans != WSOSD_TRANS_NONE && j->aenc && j->aenc->sample_fmt == AV_SAMPLE_FMT_FLTP;
    if (!effects) {
        av_audio_fifo_write(j->fifo, (void **)d, n);
        j->samples_in += n;
        return;
    }
    int keep = n;
    if (j->cut_slot >= 0) {
        /* усе після точки напливу — у хвіст, а не в чергу */
        int64_t cut = llround((double)j->cut_slot / av_q2d(j->fps) * JOIN_RATE);
        int64_t room = cut - j->samples_in;
        if (room < 0) room = 0;
        if (room < keep) {
            int extra = keep - (int)room;
            keep = (int)room;
            if (j->atail_new_n + extra > j->atail_cap) extra = (int)(j->atail_cap - j->atail_new_n);
            for (int c = 0; c < ch && extra > 0; c++)
                memcpy(j->atail_new[c] + j->atail_new_n, d[c] + keep, sizeof(float) * (size_t)extra);
            if (extra > 0) j->atail_new_n += extra;
        }
    }
    for (int i = 0; i < keep; i++) {
        int64_t pos = j->samples_in + i;
        double t = (double)pos / JOIN_RATE;
        double g = fade_gain(j, t);
        int64_t k = pos - j->acut;   /* наплив: змішуємо початок частини зі звуком хвоста попередньої */
        if (j->atail_n > 0 && k >= 0 && k < j->atail_n) {
            double a = (double)k / j->atail_n;
            for (int c = 0; c < ch; c++) d[c][i] = (float)(d[c][i] * a + j->atail[c][k] * (1.0 - a));
        } else if (g < 1.0) {
            for (int c = 0; c < ch; c++) d[c][i] *= (float)g;
        }
    }
    if (keep > 0) {
        av_audio_fifo_write(j->fifo, (void **)d, keep);
        j->samples_in += keep;
    }
}

static void audio_decoded(join_ctx *j)
{
    while (avcodec_receive_frame(j->adec, j->adf) == 0) {
        if (!j->swr) {
            AVChannelLayout in_l;
            if (j->adf->ch_layout.nb_channels > 0) av_channel_layout_copy(&in_l, &j->adf->ch_layout);
            else av_channel_layout_default(&in_l, 2);
            if (swr_alloc_set_opts2(&j->swr, &j->aenc->ch_layout, j->aenc->sample_fmt, JOIN_RATE, &in_l,
                                    (enum AVSampleFormat)j->adf->format, j->adf->sample_rate, 0, NULL) < 0 ||
                swr_init(j->swr) < 0) {
                swr_free(&j->swr);
                av_channel_layout_uninit(&in_l);
                av_frame_unref(j->adf);
                continue;
            }
            av_channel_layout_uninit(&in_l);
        }
        int cap = swr_get_out_samples(j->swr, j->adf->nb_samples);
        AVFrame *o = av_frame_alloc();
        if (o && cap > 0) {
            o->nb_samples = cap;
            o->format = j->aenc->sample_fmt;
            av_channel_layout_copy(&o->ch_layout, &j->aenc->ch_layout);
            if (av_frame_get_buffer(o, 0) == 0) {
                int got = swr_convert(j->swr, o->data, cap, (const uint8_t **)j->adf->extended_data, j->adf->nb_samples);
                if (got > 0) audio_push(j, (float **)o->data, got);
            }
        }
        av_frame_free(&o);
        av_frame_unref(j->adf);
    }
}

static void on_audio(void *user, AVPacket *pkt)
{
    join_ctx *j = (join_ctx *)user;
    if (!j->adec || !j->aenc) return;
    if (avcodec_send_packet(j->adec, pkt) == 0) audio_decoded(j);
}

/* ------------------------------------------------------------------ */
/* відео                                                               */
/* ------------------------------------------------------------------ */

static int encode_video(join_ctx *j, AVFrame *f)
{
    AVFrame *x = f;
    if (f && j->venc.hw_frames) {
        av_frame_unref(j->hwf);
        if (av_hwframe_get_buffer(j->venc.hw_frames, j->hwf, 0) < 0 || av_hwframe_transfer_data(j->hwf, f, 0) < 0) {
            snprintf(j->err, j->errlen, "не вдалося передати кадр на GPU");
            return -1;
        }
        j->hwf->pts = f->pts;
        x = j->hwf;
    }
    int ret = avcodec_send_frame(j->venc.ctx, x);
    if (ret < 0 && ret != AVERROR_EOF) {
        snprintf(j->err, j->errlen, "кодер не прийняв кадр: %s", av_err2str(ret));
        return -1;
    }
    return write_pkt(j, j->venc.ctx, j->vst);
}

/* вписує кадр у W×H зі збереженням пропорцій (чорні поля) */
static int convert_frame(join_ctx *j, const AVFrame *f)
{
    if (av_frame_make_writable(j->vf) < 0) return -1;
    enum AVPixelFormat fmt = (enum AVPixelFormat)j->vf->format;
    int dw = j->W, dh = j->H;
    double sa = (double)f->width / f->height * av_q2d(f->sample_aspect_ratio.num ? f->sample_aspect_ratio : (AVRational){1, 1});
    double da = (double)j->W / j->H;
    int letterbox = fmt == AV_PIX_FMT_YUV420P || fmt == AV_PIX_FMT_NV12;
    if (letterbox && fabs(sa - da) > 0.01) {
        if (sa > da) dh = ((int)lrint(j->W / sa)) & ~1;
        else dw = ((int)lrint(j->H * sa)) & ~1;
        if (dw < 2) dw = 2;
        if (dh < 2) dh = 2;
    }
    int x0 = ((j->W - dw) / 2) & ~1, y0 = ((j->H - dh) / 2) & ~1;
    if (dw != j->W || dh != j->H) {
        ptrdiff_t ls[4] = {j->vf->linesize[0], j->vf->linesize[1], j->vf->linesize[2], j->vf->linesize[3]};
        av_image_fill_black(j->vf->data, ls, fmt, AVCOL_RANGE_MPEG, j->W, j->H);
    }
    j->sws = sws_getCachedContext(j->sws, f->width, f->height, (enum AVPixelFormat)f->format, dw, dh, fmt,
                                  SWS_BICUBIC, NULL, NULL, NULL);
    if (!j->sws) {
        snprintf(j->err, j->errlen, "непідтримуваний формат кадру заставки");
        return -1;
    }
    uint8_t *dst[4] = {j->vf->data[0] + (size_t)y0 * j->vf->linesize[0] + x0, NULL, NULL, NULL};
    if (fmt == AV_PIX_FMT_NV12) {
        dst[1] = j->vf->data[1] + (size_t)(y0 / 2) * j->vf->linesize[1] + x0;
    } else if (fmt == AV_PIX_FMT_YUV420P) {
        dst[1] = j->vf->data[1] + (size_t)(y0 / 2) * j->vf->linesize[1] + x0 / 2;
        dst[2] = j->vf->data[2] + (size_t)(y0 / 2) * j->vf->linesize[2] + x0 / 2;
    } else {
        for (int i = 1; i < 4; i++) dst[i] = j->vf->data[i];
    }
    sws_scale(j->sws, (const uint8_t *const *)f->data, f->linesize, 0, f->height, dst, j->vf->linesize);
    return 0;
}

/* змішує кадр dst з кадром src (a — частка src) або з кольором (src == NULL; Y = cy) */
static void blend_frame(AVFrame *dst, const AVFrame *src, double a, int cy)
{
    enum AVPixelFormat fmt = (enum AVPixelFormat)dst->format;
    int planes = fmt == AV_PIX_FMT_NV12 ? 2 : 3;
    int ia = (int)lrint(a * 256.0), ib = 256 - ia;
    for (int p = 0; p < planes; p++) {
        int w = p == 0 ? dst->width : (fmt == AV_PIX_FMT_NV12 ? dst->width : dst->width / 2);
        int h = p == 0 ? dst->height : dst->height / 2;
        int c = p == 0 ? cy : 128;
        for (int y = 0; y < h; y++) {
            uint8_t *d = dst->data[p] + (size_t)y * dst->linesize[p];
            if (src) {
                const uint8_t *s = src->data[p] + (size_t)y * src->linesize[p];
                for (int x = 0; x < w; x++) d[x] = (uint8_t)((d[x] * ib + s[x] * ia + 128) >> 8);
            } else {
                int add = c * ia + 128;
                for (int x = 0; x < w; x++) d[x] = (uint8_t)((d[x] * ib + add) >> 8);
            }
        }
    }
}

static AVFrame *frame_copy_new(const AVFrame *f)
{
    AVFrame *c = av_frame_alloc();
    if (!c) return NULL;
    c->format = f->format;
    c->width = f->width;
    c->height = f->height;
    if (av_frame_get_buffer(c, 0) < 0 || av_frame_copy(c, f) < 0) av_frame_free(&c);
    return c;
}

/* один вихідний кадр (слот s) з урахуванням переходів */
static int emit_slot(join_ctx *j, int64_t s)
{
    enum AVPixelFormat fmt = (enum AVPixelFormat)j->vf->format;
    int can = j->trans != WSOSD_TRANS_NONE && (fmt == AV_PIX_FMT_YUV420P || fmt == AV_PIX_FMT_NV12);
    if (can && j->cut_slot >= 0 && s >= j->cut_slot) {
        /* «наплив»: кінець частини відкладаємо, щоб змішати з початком наступної */
        if (j->nxb < j->xcap) {
            AVFrame *c = frame_copy_new(j->vf);
            if (!c) return -1;
            j->xb[j->nxb++] = c;
        }
        return 0;
    }
    AVFrame *out = j->vf;
    if (can) {
        double t = (double)s / av_q2d(j->fps);
        int64_t k = s - j->xstart_slot;
        if (j->nxa > 0 && k >= 0 && k < j->nxa) {
            if (av_frame_make_writable(j->tmp) < 0 || av_frame_copy(j->tmp, j->xa[k]) < 0) return -1;
            blend_frame(j->tmp, j->vf, (k + 1.0) / (j->nxa + 1.0), 0);
            out = j->tmp;
        } else {
            /* «через колір»: затемнення/засвітлення в кінці частини і поява на початку */
            double h = j->T / 2, a = 0;
            int col = 16;
            if (is_color(tr_out(j)) && j->part_end > j->part_start && t > j->part_end - h) {
                a = (t - (j->part_end - h)) / h;
                col = tr_out(j) == WSOSD_TRANS_WHITE ? 235 : 16;
            }
            if (is_color(tr_in(j)) && t < j->part_start + h) {
                double b = 1.0 - (t - j->part_start) / h;
                if (b > a) {
                    a = b;
                    col = tr_in(j) == WSOSD_TRANS_WHITE ? 235 : 16;
                }
            }
            if (a > 0) {
                if (a > 1) a = 1;
                if (av_frame_make_writable(j->tmp) < 0 || av_frame_copy(j->tmp, j->vf) < 0) return -1;
                blend_frame(j->tmp, NULL, a, col);
                out = j->tmp;
            }
        }
    }
    out->pts = s;
    if (encode_video(j, out) < 0) return -1;
    j->frames++;
    return 0;
}

static void free_tail(AVFrame **x, int *n)
{
    for (int i = 0; i < *n; i++) av_frame_free(&x[i]);
    *n = 0;
}

/* одна частина ролику */
static int join_part(join_ctx *j, const char *path)
{
    /* межі частини і точка напливу */
    double fpsd0 = av_q2d(j->fps), dur = j->durs ? j->durs[j->part] : 0;
    j->part_start = j->offset_s;
    j->part_end = dur > 0 ? j->offset_s + dur : 0;
    j->cut_slot = -1;
    if (tr_out(j) == WSOSD_TRANS_DISSOLVE && dur > 2 * j->T &&
        j->durs[j->part + 1] > 2 * j->T)
        j->cut_slot = llround((j->offset_s + dur - j->T) * fpsd0);
    j->nxb = 0;
    j->atail_new_n = 0;
    memset(&j->in, 0, sizeof(j->in));
    if (wsosd_input_open(&j->in, path, 0, j->err, j->errlen) != 0) return -1;
    int rc = 0;
    j->have_first = 0;
    swr_free(&j->swr);
    if (j->aenc && j->in.ast) {
        const AVCodec *dc = avcodec_find_decoder(j->in.ast->codecpar->codec_id);
        j->adec = dc ? avcodec_alloc_context3(dc) : NULL;
        if (j->adec && (avcodec_parameters_to_context(j->adec, j->in.ast->codecpar) < 0 ||
                        avcodec_open2(j->adec, dc, NULL) < 0))
            avcodec_free_context(&j->adec);
    }
    double fpsd = av_q2d(j->fps);
    for (;;) {
        if (cancelled(j)) {
            snprintf(j->err, j->errlen, "скасовано");
            rc = -1;
            break;
        }
        AVFrame *f;
        int r = wsosd_input_next(&j->in, &f, on_audio, j, j->err, j->errlen);
        if (r < 0) { rc = -1; break; }
        if (r == 1) break;
        double ft = wsosd_input_frame_time(&j->in, f);
        if (!j->have_first) { j->first_t = ft; j->have_first = 1; }
        double t = j->offset_s + (ft - j->first_t);
        int64_t slot = llround(t * fpsd);
        if (slot <= j->last_slot) continue;   /* частота вища — проріджуємо */
        if (convert_frame(j, f) < 0) { rc = -1; break; }
        for (int64_t s = j->last_slot + 1; s <= slot; s++) {   /* нижча — повторюємо кадр */
            if (emit_slot(j, s) < 0) { rc = -1; break; }
        }
        if (rc) break;
        j->last_slot = slot;
        if (audio_encode_ready(j, 0) < 0) { rc = -1; break; }
        report(j, j->done_s + (ft - j->first_t), 0);
    }
    if (j->adec) {
        avcodec_send_packet(j->adec, NULL);
        audio_decoded(j);
        avcodec_free_context(&j->adec);
    }
    /* наступна частина починається одразу після останнього кадру цієї */
    if (j->cut_slot >= 0 && j->nxb > 0) j->last_slot = j->cut_slot - 1;   /* хвіст піде в наплив */
    /* недозмішаний хвіст попередньої частини (якщо ця була коротшою) — просто відкидаємо */
    free_tail(j->xa, &j->nxa);
    {
        AVFrame **t = j->xa;
        j->xa = j->xb;
        j->xb = t;
        j->nxa = j->nxb;
        j->nxb = 0;
        j->xstart_slot = j->last_slot + 1;
        float *a0 = j->atail[0], *a1 = j->atail[1];
        j->atail[0] = j->atail_new[0];
        j->atail[1] = j->atail_new[1];
        j->atail_new[0] = a0;
        j->atail_new[1] = a1;
        j->atail_n = j->atail_new_n;
        j->atail_new_n = 0;
    }
    j->offset_s = (j->last_slot + 1) / fpsd;
    j->done_s = j->offset_s;
    j->acut = llround(j->offset_s * JOIN_RATE);
    j->part++;
    if (j->aenc) {
        int64_t want = llround(j->offset_s * JOIN_RATE);
        if (j->samples_in < want) audio_silence(j, want - j->samples_in);
        if (rc == 0 && audio_encode_ready(j, 0) < 0) rc = -1;
    }
    wsosd_input_close(&j->in);
    return rc;
}

/* ------------------------------------------------------------------ */
/* загальне                                                            */
/* ------------------------------------------------------------------ */

static const char *pick_encoder(const wsosd_settings *s)
{
    if (s->target_kb > 0 && avcodec_find_encoder_by_name("libx264")) return "libx264";
    if (strcmp(s->encoder, "auto") && s->encoder[0]) return s->encoder;
    const char *e = wsosd_encoder_pick(s->device, s->codec, 1);
    return e ? e : "libx264";
}

static void join_free(join_ctx *j)
{
    if (j->xa) free_tail(j->xa, &j->nxa);
    if (j->xb) free_tail(j->xb, &j->nxb);
    free(j->xa);
    free(j->xb);
    av_frame_free(&j->tmp);
    for (int c = 0; c < 2; c++) {
        free(j->atail[c]);
        free(j->atail_new[c]);
    }
    if (j->venc_open) wsosd_enc_close(&j->venc);
    avcodec_free_context(&j->aenc);
    avcodec_free_context(&j->adec);
    av_frame_free(&j->vf);
    av_frame_free(&j->hwf);
    av_frame_free(&j->af);
    av_frame_free(&j->adf);
    av_packet_free(&j->pkt);
    sws_freeContext(j->sws);
    swr_free(&j->swr);
    if (j->fifo) av_audio_fifo_free(j->fifo);
    if (j->oc) {
        if (j->oc->pb) avio_closep(&j->oc->pb);
        avformat_free_context(j->oc);
    }
    memset(j, 0, sizeof(*j));
}

static int join_once(const char *const *inputs, int n, int main_idx, const char *out, const wsosd_settings *s,
                     const double *durs, int video_kbps, int audio_kbps, int W, int H, AVRational fps, double total_s,
                     wsosd_progress_cb cb, void *user, volatile int *cancel, char *err, size_t errlen)
{
    join_ctx j;
    memset(&j, 0, sizeof(j));
    j.s = s;
    j.err = err;
    j.errlen = errlen;
    j.cancel = cancel;
    j.cb = cb;
    j.user = user;
    j.W = W;
    j.H = H;
    j.fps = fps;
    j.last_slot = -1;
    j.total_s = total_s;
    j.t_start = wsosd_time_now();
    /* переходи: заставка на початку -> відео (join_transition), відео -> заставка в кінці
       (join_transition_out) */
    for (int i = 0; i < n - 1 && i < 8; i++)
        j.bnd[i] = i < main_idx ? s->join_transition : s->join_transition_out;
    j.trans = 0;
    for (int i = 0; i < n - 1 && i < 8; i++) j.trans |= j.bnd[i] != WSOSD_TRANS_NONE;
    j.T = s->join_transition_s > 0.05f ? s->join_transition_s : 0.5;
    if (j.T > 3) j.T = 3;
    j.durs = durs;
    j.n_parts = n;
    j.cut_slot = -1;

    int rc = -1;
    if (avformat_alloc_output_context2(&j.oc, NULL, NULL, out) < 0 || !j.oc) {
        snprintf(err, errlen, "не вдалося створити '%s'", out);
        goto done;
    }
    wsosd_settings es = *s;
    if (video_kbps > 0) {
        es.rate_mode = WSOSD_RATE_BITRATE;
        es.bitrate_kbps = video_kbps;
    }
    const char *name = pick_encoder(s);
    wsosd_enc_params ep;
    memset(&ep, 0, sizeof(ep));
    ep.w = W;
    ep.h = H;
    ep.time_base = av_inv_q(fps);
    ep.frame_rate = fps;
    ep.prefer = AV_PIX_FMT_YUV420P;
    ep.primaries = AVCOL_PRI_BT709;
    ep.trc = AVCOL_TRC_BT709;
    ep.colorspace = AVCOL_SPC_BT709;
    ep.range = AVCOL_RANGE_MPEG;
    ep.global_header = (j.oc->oformat->flags & AVFMT_GLOBALHEADER) != 0;
    if (wsosd_enc_open(&j.venc, name, &ep, &es, err, errlen) != 0) goto done;
    j.venc_open = 1;
    j.vst = avformat_new_stream(j.oc, NULL);
    avcodec_parameters_from_context(j.vst->codecpar, j.venc.ctx);
    j.vst->time_base = j.venc.ctx->time_base;
    j.vst->avg_frame_rate = fps;
    if (j.vst->codecpar->codec_id == AV_CODEC_ID_HEVC &&
        (!strcmp(j.oc->oformat->name, "mp4") || !strcmp(j.oc->oformat->name, "mov")))
        j.vst->codecpar->codec_tag = MKTAG('h', 'v', 'c', '1');

    if (s->copy_audio) {
        const AVCodec *ac = avcodec_find_encoder(AV_CODEC_ID_AAC);
        j.aenc = ac ? avcodec_alloc_context3(ac) : NULL;
        if (j.aenc) {
            j.aenc->sample_rate = JOIN_RATE;
            av_channel_layout_default(&j.aenc->ch_layout, 2);
            j.aenc->sample_fmt = AV_SAMPLE_FMT_FLTP;
            j.aenc->bit_rate = (int64_t)audio_kbps * 1000;
            j.aenc->time_base = (AVRational){1, JOIN_RATE};
            if (ep.global_header) j.aenc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
            if (avcodec_open2(j.aenc, ac, NULL) < 0) avcodec_free_context(&j.aenc);
        }
        if (j.aenc) {
            j.ast = avformat_new_stream(j.oc, NULL);
            avcodec_parameters_from_context(j.ast->codecpar, j.aenc);
            j.ast->time_base = j.aenc->time_base;
            j.fifo = av_audio_fifo_alloc(AV_SAMPLE_FMT_FLTP, 2, JOIN_RATE);
        }
    }

    char meta[256];
    snprintf(meta, sizeof(meta), "wsosd %s; склейка %d частин; кодер %s; %d×%d; %.3g к/с%s", WSOSD_VERSION_STRING, n,
             name, W, H, av_q2d(fps), s->target_kb > 0 ? "; стиснення" : "");
    av_dict_set(&j.oc->metadata, "comment", meta, 0);
    if (avio_open2(&j.oc->pb, out, AVIO_FLAG_WRITE, NULL, NULL) < 0) {
        snprintf(err, errlen, "не вдалося відкрити '%s' для запису", out);
        goto done;
    }
    AVDictionary *mo = NULL;
    av_dict_set(&mo, "movflags", "+faststart", 0);
    int hr = avformat_write_header(j.oc, &mo);
    av_dict_free(&mo);
    if (hr < 0) {
        snprintf(err, errlen, "не вдалося записати заголовок файлу");
        goto done;
    }

    j.pkt = av_packet_alloc();
    j.hwf = av_frame_alloc();
    j.af = av_frame_alloc();
    j.adf = av_frame_alloc();
    j.vf = av_frame_alloc();
    j.vf->format = j.venc.sw_fmt;
    j.vf->width = W;
    j.vf->height = H;
    j.vf->color_range = AVCOL_RANGE_MPEG;
    j.vf->colorspace = AVCOL_SPC_BT709;
    if (av_frame_get_buffer(j.vf, 0) < 0) goto done;
    if (j.trans != WSOSD_TRANS_NONE) {
        j.tmp = av_frame_alloc();
        j.tmp->format = j.vf->format;
        j.tmp->width = W;
        j.tmp->height = H;
        if (av_frame_get_buffer(j.tmp, 0) < 0) goto done;
        j.xcap = (int)ceil(j.T * av_q2d(fps)) + 2;
        j.xa = (AVFrame **)calloc((size_t)j.xcap, sizeof(AVFrame *));
        j.xb = (AVFrame **)calloc((size_t)j.xcap, sizeof(AVFrame *));
        j.atail_cap = (int64_t)(j.T * JOIN_RATE) + JOIN_RATE / 10;
        for (int c = 0; c < 2; c++) {
            j.atail[c] = (float *)calloc((size_t)j.atail_cap, sizeof(float));
            j.atail_new[c] = (float *)calloc((size_t)j.atail_cap, sizeof(float));
        }
        if (!j.xa || !j.xb || !j.atail[0] || !j.atail[1] || !j.atail_new[0] || !j.atail_new[1]) goto done;
    }

    for (int i = 0; i < n; i++)
        if (join_part(&j, inputs[i]) != 0) goto done;

    if (audio_encode_ready(&j, 1) < 0) goto done;
    if (encode_video(&j, NULL) < 0) goto done;
    if (j.aenc) {
        avcodec_send_frame(j.aenc, NULL);
        if (write_pkt(&j, j.aenc, j.ast) < 0) goto done;
    }
    if (av_write_trailer(j.oc) < 0) {
        snprintf(err, errlen, "не вдалося завершити файл");
        goto done;
    }
    report(&j, total_s, 1);
    rc = 0;
done:
    join_free(&j);
    if (rc != 0) wsosd_remove(out);
    return rc;
}

static const int k_heights[] = {2160, 1440, 1080, 720, 540, 480, 360};

int wsosd_join(const char *const *inputs, int n, int main_idx, const char *out, const wsosd_settings *s,
               wsosd_progress_cb cb, void *user, volatile int *cancel, char *err, size_t errlen)
{
    if (n < 1 || main_idx < 0 || main_idx >= n) {
        snprintf(err, errlen, "нічого склеювати");
        return -1;
    }
    /* розмір і частота — від основного відео; загальна тривалість — для стиснення */
    double total = 0, durs[8] = {0};
    int W = 0, H = 0;
    if (n > 8) n = 8;
    AVRational fps = {30, 1};
    for (int i = 0; i < n; i++) {
        wsosd_input in;
        memset(&in, 0, sizeof(in));
        if (wsosd_input_open(&in, inputs[i], 0, err, errlen) != 0) return -1;
        total += in.duration;
        durs[i] = in.duration;
        if (i == main_idx) {
            W = in.vst->codecpar->width & ~1;
            H = in.vst->codecpar->height & ~1;
            if (in.fps.num > 0 && in.fps.den > 0) fps = in.fps;
        }
        wsosd_input_close(&in);
    }
    if (W < 16 || H < 16) {
        snprintf(err, errlen, "не вдалося визначити розмір основного відео");
        return -1;
    }
    if (s->max_fps > 0 && av_q2d(fps) > s->max_fps + 0.5) fps = (AVRational){s->max_fps, 1};

    int video_k = 0, audio_k = 128;
    if (s->target_kb > 0 && total > 0) {
        double budget = s->target_kb * 8.0 / total * 0.95;   /* кбіт/с на все */
        audio_k = budget > 1500 ? 128 : (budget > 500 ? 96 : 48);
        if (!s->copy_audio) audio_k = 0;
        video_k = (int)(budget - audio_k);
        if (video_k < 80) video_k = 80;
        /* мало бітів на піксель — зменшуємо частоту, потім висоту */
        double bpp = video_k * 1000.0 / ((double)W * H * av_q2d(fps));
        if (bpp < 0.06 && av_q2d(fps) > 31) {
            fps = (AVRational){30, 1};
            bpp = video_k * 1000.0 / ((double)W * H * 30);
        }
        for (size_t i = 0; bpp < 0.06 && i < sizeof(k_heights) / sizeof(k_heights[0]); i++) {
            if (k_heights[i] >= H) continue;
            int nh = k_heights[i];
            W = ((int)lrint((double)W * nh / H)) & ~1;
            H = nh;
            bpp = video_k * 1000.0 / ((double)W * H * av_q2d(fps));
        }
    }
    for (int attempt = 1; attempt <= 3; attempt++) {
        if (join_once(inputs, n, main_idx, out, s, durs, video_k, audio_k, W, H, fps, total, cb, user, cancel, err,
                      errlen) != 0)
            return -1;
        if (s->target_kb <= 0) return 0;
        int64_t size = wsosd_file_size(out);
        double limit = s->target_kb * 1000.0;
        if (size <= limit) return 0;
        video_k = (int)(video_k * limit / size * 0.95);   /* не вмістилося — ще раз, з меншим бітрейтом */
        if (video_k < 60) return 0;
    }
    return 0;
}
