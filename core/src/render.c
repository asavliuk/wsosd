/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Конвеєр рендеру: демукс/декодування -> (масштаб) -> OSD у YUV -> кодування -> мукс.
 * Усе працює всередині процесу через libav*, без pipe і без перетворення в RGB. */
#include "wsosd/wsosd.h"
#include "platform.h"
#include "media.h"
#include "enc.h"
#include "draw.h"

#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const wsosd_job *job;
    wsosd_settings s;
    char *err;
    size_t errlen;

    wsosd_input in;
    int have_input;
    wsosd_osd_file osd;
    int have_osd;
    wsosd_srt_file srt;
    int have_srt;

    AVFormatContext *oc;
    AVStream *ovst, *oast;
    int header_written;
    int created;
    AVPacket **audio_q;
    int audio_qn, audio_qcap;
    int64_t a_origin;
    int64_t a_end;          /* > 0: звук після цієї мітки не пишемо (кінець відрізка) */

    wsosd_encoder enc;
    int enc_open;
    char enc_name[32];
    wsosd_draw draw;

    struct SwsContext *sws_in, *sws_out;
    AVFrame *work, *encf, *hwf;
    AVPacket *opkt;
    int out_w, out_h;
    enum AVPixelFormat work_fmt;
    int64_t v_origin;
    int64_t last_pts;

    double t_start, t_last_report;
    double busy[3];   /* декодування, накладання, кодування */
    double budget_scale;   /* поправка бюджету бітів при повторному кодуванні */
    int attempt;
    double out_fps;        /* > 0: проріджувати кадри до цієї частоти */
    double t0;             /* початок відрізка, секунди відео (0 = з початку) */
    int64_t last_slot;     /* номер «слота» останнього пропущеного далі кадру */
    int64_t frames_done, frames_total;
    double media_duration;
} render_ctx;

static int is_cancelled(const render_ctx *r)
{
    return r->job->cancel && *r->job->cancel;
}

static void report(render_ctx *r, double media_t, int force)
{
    if (!r->job->progress) return;
    double now = wsosd_time_now();
    if (!force && now - r->t_last_report < 0.2) return;
    r->t_last_report = now;
    wsosd_progress p;
    memset(&p, 0, sizeof(p));
    double el = now - r->t_start;
    p.frames_done = r->frames_done;
    p.frames_total = r->frames_total;
    p.fps = el > 0 ? r->frames_done / el : 0;
    p.speed = el > 0 ? media_t / el : 0;
    p.elapsed = el;
    p.busy_decode = r->busy[0];
    p.busy_overlay = r->busy[1];
    p.busy_encode = r->busy[2];
    p.out_w = r->out_w;
    p.out_h = r->out_h;
    p.out_fps = r->out_fps > 0 ? r->out_fps : (r->have_input ? av_q2d(r->in.fps) : r->s.alpha_fps);
    p.video_kbps = r->s.rate_mode == WSOSD_RATE_BITRATE ? r->s.bitrate_kbps : 0;
    p.attempt = r->attempt;
    snprintf(p.encoder, sizeof(p.encoder), "%s", r->enc_name);
    if (force) p.progress = 1.0;
    else if (r->media_duration > 0) p.progress = media_t / r->media_duration;
    else if (r->frames_total > 0) p.progress = (double)r->frames_done / r->frames_total;
    if (p.progress > 1.0) p.progress = 1.0;
    r->job->progress(r->job->user, &p);
}

/* ------------------------------------------------------------------ */
/* вихідний файл                                                       */
/* ------------------------------------------------------------------ */

static int write_packet(render_ctx *r, AVPacket *pkt)
{
    int ret = av_interleaved_write_frame(r->oc, pkt);
    if (ret < 0) {
        snprintf(r->err, r->errlen, "помилка запису: %s", av_err2str(ret));
        return -1;
    }
    return 0;
}

static int write_audio(render_ctx *r, AVPacket *pkt)
{
    /* звук поза відрізком відкидаємо */
    if (pkt->pts != AV_NOPTS_VALUE && pkt->pts < r->a_origin) return 0;
    if (r->a_end > 0 && pkt->pts != AV_NOPTS_VALUE && pkt->pts >= r->a_end) return 0;
    if (pkt->pts != AV_NOPTS_VALUE) pkt->pts -= r->a_origin;
    if (pkt->dts != AV_NOPTS_VALUE) pkt->dts -= r->a_origin;
    av_packet_rescale_ts(pkt, r->in.ast->time_base, r->oast->time_base);
    pkt->stream_index = r->oast->index;
    pkt->pos = -1;
    return write_packet(r, pkt);
}

static void on_audio_packet(void *user, AVPacket *pkt)
{
    render_ctx *r = (render_ctx *)user;
    if (!r->oast) return;
    if (!r->header_written) {
        if (r->audio_qn == r->audio_qcap) {
            int cap = r->audio_qcap ? r->audio_qcap * 2 : 64;
            AVPacket **q = (AVPacket **)realloc(r->audio_q, sizeof(AVPacket *) * (size_t)cap);
            if (!q) return;
            r->audio_q = q;
            r->audio_qcap = cap;
        }
        r->audio_q[r->audio_qn++] = av_packet_clone(pkt);
        return;
    }
    write_audio(r, pkt);
}

static int encode(render_ctx *r, AVFrame *f)
{
    int ret = avcodec_send_frame(r->enc.ctx, f);
    if (ret < 0 && ret != AVERROR_EOF) {
        snprintf(r->err, r->errlen, "кодер не прийняв кадр: %s", av_err2str(ret));
        return -1;
    }
    for (;;) {
        ret = avcodec_receive_packet(r->enc.ctx, r->opkt);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) return 0;
        if (ret < 0) {
            snprintf(r->err, r->errlen, "помилка кодування: %s", av_err2str(ret));
            return -1;
        }
        av_packet_rescale_ts(r->opkt, r->enc.ctx->time_base, r->ovst->time_base);
        r->opkt->stream_index = r->ovst->index;
        if (write_packet(r, r->opkt) < 0) return -1;
    }
}

/* Передає `src` на GPU, якщо цього потребує кодер, і відправляє з pts. */
static int submit(render_ctx *r, AVFrame *src, int64_t pts)
{
    if (pts <= r->last_pts) pts = r->last_pts + 1;
    r->last_pts = pts;

    AVFrame *f = src;   /* уже у форматі пікселів кодера (етап накладання) */
    if (r->enc.hw_frames) {
        av_frame_unref(r->hwf);
        int ret = av_hwframe_get_buffer(r->enc.hw_frames, r->hwf, 0);
        if (ret >= 0) ret = av_hwframe_transfer_data(r->hwf, f, 0);
        if (ret < 0) {
            snprintf(r->err, r->errlen, "не вдалося передати кадр на GPU: %s", av_err2str(ret));
            return -1;
        }
        f = r->hwf;
    }
    f->pts = pts;
    f->pict_type = AV_PICTURE_TYPE_NONE;
    return encode(r, f);
}

static const char *resolve_encoder(const wsosd_settings *s)
{
    if (strcmp(s->encoder, "auto") != 0 && s->encoder[0]) return s->encoder;
    if (s->mode == WSOSD_MODE_ALPHA) {
        if (avcodec_find_encoder_by_name("prores_ks")) return "prores_ks";
        if (avcodec_find_encoder_by_name("qtrle")) return "qtrle";
        return "libvpx-vp9";
    }
    return wsosd_encoder_pick(s->device, s->codec, 1);   /* NULL — немає такого на ПК */
}

static int open_output(render_ctx *r)
{
    const char *path = r->job->out_path;
    int is_null = !strcmp(path, WSOSD_NULL_OUTPUT);
    int ret = is_null ? avformat_alloc_output_context2(&r->oc, NULL, "null", NULL)
                      : avformat_alloc_output_context2(&r->oc, NULL, NULL, path);
    if (ret < 0 || !r->oc) {
        snprintf(r->err, r->errlen, "не вдалося створити вихідний файл '%s': %s", path, av_err2str(ret));
        return -1;
    }
    if (r->have_input && r->s.copy_audio && r->in.ast && r->s.mode == WSOSD_MODE_OVERLAY &&
        avformat_query_codec(r->oc->oformat, r->in.ast->codecpar->codec_id, FF_COMPLIANCE_NORMAL) == 1) {
        r->oast = avformat_new_stream(r->oc, NULL);
        avcodec_parameters_copy(r->oast->codecpar, r->in.ast->codecpar);
        r->oast->codecpar->codec_tag = 0;
        r->oast->time_base = r->in.ast->time_base;
        int64_t start_us = r->in.origin_us + (int64_t)(r->t0 * AV_TIME_BASE);
        r->a_origin = av_rescale_q(start_us, AV_TIME_BASE_Q, r->in.ast->time_base);
        if (r->job->max_seconds > 0)
            r->a_end = av_rescale_q(r->in.origin_us + (int64_t)(r->job->max_seconds * AV_TIME_BASE), AV_TIME_BASE_Q,
                                    r->in.ast->time_base);
    }
    return 0;
}

static int start_output(render_ctx *r, const wsosd_enc_params *ep)
{
    if (wsosd_enc_open(&r->enc, r->enc_name, ep, &r->s, r->err, r->errlen) != 0) return -1;
    r->enc_open = 1;

    r->ovst = avformat_new_stream(r->oc, NULL);
    avcodec_parameters_from_context(r->ovst->codecpar, r->enc.ctx);
    r->ovst->time_base = r->enc.ctx->time_base;
    r->ovst->avg_frame_rate = ep->frame_rate;
    if (r->ovst->codecpar->codec_id == AV_CODEC_ID_HEVC &&
        (!strcmp(r->oc->oformat->name, "mp4") || !strcmp(r->oc->oformat->name, "mov")))
        r->ovst->codecpar->codec_tag = MKTAG('h', 'v', 'c', '1');  /* відтворюється на пристроях Apple */

    /* параметри рендеру — у метадані файлу (потім показуються перед повторним рендером) */
    {
        char meta[512];
        int n = snprintf(meta, sizeof(meta), "wsosd %s; кодер %s; %d×%d; %.3g к/с", WSOSD_VERSION_STRING,
                         r->enc_name, ep->w, ep->h, av_q2d(ep->frame_rate));
        if (r->s.target_kb > 0)
            n += snprintf(meta + n, sizeof(meta) - (size_t)n, "; стиснення до %.3g МБ", r->s.target_kb / 1000.0);
        else if (r->s.rate_mode == WSOSD_RATE_BITRATE)
            n += snprintf(meta + n, sizeof(meta) - (size_t)n, "; бітрейт %.3g Мбіт/с", r->s.bitrate_kbps / 1000.0);
        else
            n += snprintf(meta + n, sizeof(meta) - (size_t)n, "; якість %d", r->s.quality);
        if (r->t0 > 0 || r->job->max_seconds > 0)
            n += snprintf(meta + n, sizeof(meta) - (size_t)n, "; відрізок %.1f–%.1f с", r->t0,
                          r->job->max_seconds > 0 ? r->job->max_seconds : r->media_duration + r->t0);
        n += snprintf(meta + n, sizeof(meta) - (size_t)n, "%s%s%s", r->have_osd && r->s.osd_enable ? "; OSD" : "",
                      r->have_srt && r->s.srt_enable ? "; SRT" : "", r->s.logo_enable && r->s.logo_path[0] ? "; лого" : "");
        av_dict_set(&r->oc->metadata, "comment", meta, 0);
    }

    int ret;
    if (!(r->oc->oformat->flags & AVFMT_NOFILE)) {
        AVDictionary *pb_opts = NULL;
        /* avio розуміє шляхи UTF-8 на Windows */
        ret = avio_open2(&r->oc->pb, r->job->out_path, AVIO_FLAG_WRITE, NULL, &pb_opts);
        av_dict_free(&pb_opts);
        if (ret < 0) {
            snprintf(r->err, r->errlen, "не вдалося відкрити '%s' для запису: %s", r->job->out_path, av_err2str(ret));
            return -1;
        }
        r->created = 1;
    }
    if ((ret = avformat_write_header(r->oc, NULL)) < 0) {
        snprintf(r->err, r->errlen, "не вдалося записати заголовок файлу: %s", av_err2str(ret));
        return -1;
    }
    r->header_written = 1;
    for (int i = 0; i < r->audio_qn; i++) {
        if (r->audio_q[i]) {
            write_audio(r, r->audio_q[i]);
            av_packet_free(&r->audio_q[i]);
        }
    }
    r->audio_qn = 0;

    /* вхідний кадр кодера для перетворення формату */
    if (r->enc.sw_fmt != r->work_fmt) {
        r->encf = av_frame_alloc();
        r->encf->format = r->enc.sw_fmt;
        r->encf->width = r->out_w;
        r->encf->height = r->out_h;
        r->encf->color_range = ep->range;
        r->encf->colorspace = ep->colorspace;
        if (av_frame_get_buffer(r->encf, 0) < 0) {
            snprintf(r->err, r->errlen, "бракує пам'яті");
            return -1;
        }
        r->sws_out = sws_getContext(r->out_w, r->out_h, r->work_fmt, r->out_w, r->out_h, r->enc.sw_fmt,
                                    SWS_BICUBIC | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INT, NULL, NULL, NULL);
        if (!r->sws_out) {
            snprintf(r->err, r->errlen, "непідтримуване перетворення %s -> %s",
                     av_get_pix_fmt_name(r->work_fmt), av_get_pix_fmt_name(r->enc.sw_fmt));
            return -1;
        }
        int spc = ep->colorspace == AVCOL_SPC_BT470BG || ep->colorspace == AVCOL_SPC_SMPTE170M
                      ? SWS_CS_ITU601
                      : (ep->colorspace == AVCOL_SPC_BT2020_NCL ? SWS_CS_BT2020 : SWS_CS_ITU709);
        int full = ep->range == AVCOL_RANGE_JPEG;
        int src_full = r->work_fmt == AV_PIX_FMT_RGBA ? 1 : full;
        sws_setColorspaceDetails(r->sws_out, sws_getCoefficients(spc), src_full,
                                 sws_getCoefficients(spc), full, 0, 1 << 16, 1 << 16);
    }
    r->hwf = av_frame_alloc();
    return 0;
}

static void fill_yuv_view(const AVFrame *f, wsosd_yuv_frame *y)
{
    memset(y, 0, sizeof(*y));
    for (int i = 0; i < 3; i++) {
        y->data[i] = f->data[i];
        y->linesize[i] = f->linesize[i];
    }
    y->w = f->width;
    y->h = f->height;
    y->nv12 = f->format == AV_PIX_FMT_NV12;
}

/* ------------------------------------------------------------------ */
/* режим 1: OSD вшитий у відео                                        */
/* ------------------------------------------------------------------ */

static int setup_from_first_frame(render_ctx *r, AVFrame *f)
{
    int sw = f->width, sh = f->height;
    enum AVPixelFormat sfmt = (enum AVPixelFormat)f->format;
    int full = f->color_range == AVCOL_RANGE_JPEG || sfmt == AV_PIX_FMT_YUVJ420P;

    r->out_w = sw;
    r->out_h = sh;
    if (r->s.out_height > 0 && r->s.out_height != sh) {
        r->out_h = r->s.out_height & ~1;
        r->out_w = ((int)lrint((double)sw * r->out_h / sh)) & ~1;
    }
    r->work_fmt = sfmt == AV_PIX_FMT_NV12 ? AV_PIX_FMT_NV12 : AV_PIX_FMT_YUV420P;
    int same_fmt = sfmt == r->work_fmt || sfmt == AV_PIX_FMT_YUVJ420P;
    if (r->out_w != sw || r->out_h != sh || !same_fmt) {
        r->sws_in = sws_getContext(sw, sh, sfmt, r->out_w, r->out_h, r->work_fmt,
                                   SWS_BICUBIC | SWS_ACCURATE_RND, NULL, NULL, NULL);
        if (!r->sws_in) {
            snprintf(r->err, r->errlen, "не вдалося перетворити з формату %s", av_get_pix_fmt_name(sfmt));
            return -1;
        }
        /* матрицю і діапазон кольору лишаємо як є */
        const int *coef = sws_getCoefficients(SWS_CS_DEFAULT);
        sws_setColorspaceDetails(r->sws_in, coef, full, coef, full, 0, 1 << 16, 1 << 16);
        r->work = av_frame_alloc();
        r->work->format = r->work_fmt;
        r->work->width = r->out_w;
        r->work->height = r->out_h;
        if (av_frame_get_buffer(r->work, 0) < 0) {
            snprintf(r->err, r->errlen, "бракує пам'яті");
            return -1;
        }
    }

    wsosd_yuv_matrix m;
    wsosd_matrix_for(&m, f->colorspace, full, r->out_h);
    if (wsosd_draw_init(&r->draw, r->out_w, r->out_h, &m, &r->s, r->have_osd ? &r->osd : NULL,
                        r->have_srt ? &r->srt : NULL, r->job->font_path, r->err, r->errlen) != 0)
        return -1;

    wsosd_enc_params ep;
    memset(&ep, 0, sizeof(ep));
    ep.w = r->out_w;
    ep.h = r->out_h;
    ep.time_base = r->in.vst->time_base;
    ep.frame_rate = r->in.fps;
    if (r->out_fps > 0) ep.frame_rate = av_d2q(r->out_fps, 1001000);
    ep.alpha = 0;
    ep.prefer = r->work_fmt;
    ep.primaries = f->color_primaries;
    ep.trc = f->color_trc;
    ep.colorspace = f->colorspace;
    ep.range = full ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
    ep.global_header = (r->oc->oformat->flags & AVFMT_GLOBALHEADER) != 0;
    if (start_output(r, &ep) != 0) return -1;

    /* часові мітки результату починаються з початку відрізка */
    r->v_origin = av_rescale_q(r->in.origin_us + (int64_t)(r->t0 * AV_TIME_BASE), AV_TIME_BASE_Q, r->in.vst->time_base);
    return 0;
}

/* ------------------------------------------------------------------ */
/* паралельний конвеєр: [декод] -> q_dec -> [масштаб+OSD+перетворення] -> q_enc -> [кодування+мукс] */
/* ------------------------------------------------------------------ */

typedef struct {
    AVFrame *f;       /* відеокадр або NULL */
    AVPacket *pkt;    /* звуковий пакет або NULL */
    double t;         /* час кадру в секундах */
} pipe_item;

typedef struct {
    pipe_item *buf;
    int cap, head, n;
    int closed;
    wsosd_mutex *m;
    wsosd_cond *cv;
} pipe_queue;

static int q_init(pipe_queue *q, int cap)
{
    memset(q, 0, sizeof(*q));
    q->buf = (pipe_item *)calloc((size_t)cap, sizeof(pipe_item));
    q->m = wsosd_mutex_create();
    q->cv = wsosd_cond_create();
    q->cap = cap;
    return (q->buf && q->m && q->cv) ? 0 : -1;
}

static void item_free(pipe_item *it)
{
    av_frame_free(&it->f);
    av_packet_free(&it->pkt);
}

static void q_destroy(pipe_queue *q)
{
    if (q->buf) {
        for (int i = 0; i < q->n; i++) item_free(&q->buf[(q->head + i) % q->cap]);
        free(q->buf);
    }
    wsosd_mutex_destroy(q->m);
    wsosd_cond_destroy(q->cv);
    memset(q, 0, sizeof(*q));
}

/* 0 = додано; -1 = черга закрита (елемент звільнено) */
static int q_push(pipe_queue *q, pipe_item *it)
{
    wsosd_mutex_lock(q->m);
    while (q->n == q->cap && !q->closed) wsosd_cond_wait(q->cv, q->m);
    if (q->closed) {
        wsosd_mutex_unlock(q->m);
        item_free(it);
        return -1;
    }
    q->buf[(q->head + q->n) % q->cap] = *it;
    q->n++;
    wsosd_cond_broadcast(q->cv);
    wsosd_mutex_unlock(q->m);
    memset(it, 0, sizeof(*it));
    return 0;
}

/* 0 = отримано елемент; 1 = черга закрита й порожня */
static int q_pop(pipe_queue *q, pipe_item *it)
{
    wsosd_mutex_lock(q->m);
    while (q->n == 0 && !q->closed) wsosd_cond_wait(q->cv, q->m);
    if (q->n == 0) {
        wsosd_mutex_unlock(q->m);
        return 1;
    }
    *it = q->buf[q->head];
    q->head = (q->head + 1) % q->cap;
    q->n--;
    wsosd_cond_broadcast(q->cv);
    wsosd_mutex_unlock(q->m);
    return 0;
}

static void q_close(pipe_queue *q)
{
    wsosd_mutex_lock(q->m);
    q->closed = 1;
    wsosd_cond_broadcast(q->cv);
    wsosd_mutex_unlock(q->m);
}

typedef struct {
    render_ctx *r;
    pipe_queue q_dec, q_enc;
    volatile int abort;
    char dec_err[256], ovl_err[256];
    double busy_dec, busy_ovl, busy_enc;     /* секунди реальної роботи кожного етапу */
    /* пули буферів кадрів для етапу накладання */
    AVBufferPool *pool_work[4], *pool_enc[4];
    int work_ls[4], enc_ls[4];
    int work_h[4], enc_h[4];
} pipeline;

static void pipe_abort(pipeline *p)
{
    p->abort = 1;
    q_close(&p->q_dec);
    q_close(&p->q_enc);
}

static int pools_init(AVBufferPool **pools, int *ls, int *ph, enum AVPixelFormat fmt, int w, int h)
{
    if (av_image_fill_linesizes(ls, fmt, FFALIGN(w, 64)) < 0) return -1;
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(fmt);
    int planes = av_pix_fmt_count_planes(fmt);
    for (int i = 0; i < planes; i++) {
        ls[i] = FFALIGN(ls[i], 64);
        ph[i] = (i == 1 || i == 2) ? AV_CEIL_RSHIFT(h, d->log2_chroma_h) : h;
        pools[i] = av_buffer_pool_init((size_t)ls[i] * ph[i] + 64, NULL);
        if (!pools[i]) return -1;
    }
    return 0;
}

static AVFrame *pool_frame(AVBufferPool **pools, const int *ls, enum AVPixelFormat fmt, int w, int h)
{
    AVFrame *f = av_frame_alloc();
    if (!f) return NULL;
    f->format = fmt;
    f->width = w;
    f->height = h;
    for (int i = 0; i < 4 && pools[i]; i++) {
        f->buf[i] = av_buffer_pool_get(pools[i]);
        if (!f->buf[i]) { av_frame_free(&f); return NULL; }
        f->data[i] = f->buf[i]->data;
        f->linesize[i] = ls[i];
    }
    return f;
}

static void pools_free(AVBufferPool **pools)
{
    for (int i = 0; i < 4; i++) av_buffer_pool_uninit(&pools[i]);
}

/* -------- етап 1: демукс + декодування (окремий потік) -------- */

static void pipe_audio_cb(void *user, AVPacket *pkt)
{
    pipeline *p = (pipeline *)user;
    if (!p->r->oast || p->abort) return;
    pipe_item it = {NULL, av_packet_clone(pkt), 0};
    if (it.pkt) q_push(&p->q_dec, &it);
}

static void stage_decode(void *arg)
{
    pipeline *p = (pipeline *)arg;
    render_ctx *r = p->r;
    for (;;) {
        if (p->abort) break;
        double t0 = wsosd_time_now();
        AVFrame *f = NULL;
        int ret = wsosd_input_next(&r->in, &f, pipe_audio_cb, p, p->dec_err, sizeof(p->dec_err));
        p->busy_dec += wsosd_time_now() - t0;
        if (ret == 1) break;
        if (ret < 0) { pipe_abort(p); break; }
        pipe_item it;
        it.pkt = NULL;
        it.t = wsosd_input_frame_time(&r->in, f);
        if (r->job->max_seconds > 0 && it.t >= r->job->max_seconds) { av_frame_unref(f); break; }
        if (it.t < r->t0 - 0.0005) { av_frame_unref(f); continue; }   /* ще до початку відрізка */
        if (r->out_fps > 0) {
            /* лишаємо по одному кадру на кожен «слот» 1/out_fps секунди */
            int64_t slot = (int64_t)floor(it.t * r->out_fps + 0.5);
            if (slot <= r->last_slot) { av_frame_unref(f); continue; }
            r->last_slot = slot;
        }
        int64_t pts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
        it.f = av_frame_clone(f);
        av_frame_unref(f);
        if (!it.f) { snprintf(p->dec_err, sizeof(p->dec_err), "бракує пам'яті"); pipe_abort(p); break; }
        it.f->pts = pts == AV_NOPTS_VALUE ? AV_NOPTS_VALUE : pts - r->v_origin;
        if (q_push(&p->q_dec, &it) != 0) break;
    }
    q_close(&p->q_dec);
}

/* -------- етап 2: масштаб + OSD + перетворення для кодера (окремий потік) -------- */

static AVFrame *overlay_one(pipeline *p, AVFrame *f, double t)
{
    render_ctx *r = p->r;
    AVFrame *w;
    if (r->sws_in) {
        w = pool_frame(p->pool_work, p->work_ls, r->work_fmt, r->out_w, r->out_h);
        if (!w) return NULL;
        sws_scale(r->sws_in, (const uint8_t *const *)f->data, f->linesize, 0, f->height, w->data, w->linesize);
        av_frame_copy_props(w, f);
        av_frame_free(&f);
    } else if (!av_frame_is_writable(f)) {
        /* декодер ще посилається на цей кадр: малюємо на копії з пулу */
        w = pool_frame(p->pool_work, p->work_ls, r->work_fmt, r->out_w, r->out_h);
        if (!w) return NULL;
        if (f->format == AV_PIX_FMT_YUVJ420P) f->format = AV_PIX_FMT_YUV420P;  /* однакове розташування в пам'яті */
        av_frame_copy(w, f);
        av_frame_copy_props(w, f);
        av_frame_free(&f);
    } else {
        w = f;
    }
    if (w->format == AV_PIX_FMT_YUVJ420P) {
        w->format = AV_PIX_FMT_YUV420P;
        w->color_range = AVCOL_RANGE_JPEG;
    }

    wsosd_yuv_frame view;
    fill_yuv_view(w, &view);
    wsosd_draw_frame(&r->draw, t, &view, NULL);

    if (r->sws_out) {
        AVFrame *e = pool_frame(p->pool_enc, p->enc_ls, r->enc.sw_fmt, r->out_w, r->out_h);
        if (!e) { av_frame_free(&w); return NULL; }
        sws_scale(r->sws_out, (const uint8_t *const *)w->data, w->linesize, 0, w->height, e->data, e->linesize);
        av_frame_copy_props(e, w);
        av_frame_free(&w);
        w = e;
    }
    return w;
}

static void stage_overlay(void *arg)
{
    pipeline *p = (pipeline *)arg;
    pipe_item it;
    while (q_pop(&p->q_dec, &it) == 0) {
        if (p->abort) { item_free(&it); continue; }
        if (it.f) {
            double t0 = wsosd_time_now();
            it.f = overlay_one(p, it.f, it.t);
            p->busy_ovl += wsosd_time_now() - t0;
            if (!it.f) {
                snprintf(p->ovl_err, sizeof(p->ovl_err), "бракує пам'яті");
                pipe_abort(p);
                continue;
            }
        }
        if (q_push(&p->q_enc, &it) != 0) pipe_abort(p);
    }
    q_close(&p->q_enc);
}

/* -------- етап 3: кодування + мукс (потік, що викликав) -------- */

static int run_overlay(render_ctx *r)
{
    double end = r->in.duration;
    if (r->job->max_seconds > 0 && (end <= 0 || r->job->max_seconds < end)) end = r->job->max_seconds;
    r->media_duration = end > r->t0 ? end - r->t0 : 0;
    r->frames_total = (int64_t)(r->media_duration * (r->out_fps > 0 ? r->out_fps : av_q2d(r->in.fps)));

    /* перший кадр декодуємо тут: від нього залежать формати, розміри і кодер */
    AVFrame *first = NULL;
    int ret;
    for (;;) {
        ret = wsosd_input_next(&r->in, &first, on_audio_packet, r, r->err, r->errlen);
        if (ret != 0) break;
        /* після перемотки декодер віддає кадри від ключового до початку відрізка — пропускаємо їх */
        if (wsosd_input_frame_time(&r->in, first) >= r->t0 - 0.0005) break;
        av_frame_unref(first);
    }
    if (ret == 1) {
        snprintf(r->err, r->errlen, r->t0 > 0 ? "у вибраному відрізку немає кадрів" : "у відео немає кадрів");
        return -1;
    }
    if (ret < 0) return -1;
    if (setup_from_first_frame(r, first) != 0) return -1;

    pipeline *p = (pipeline *)calloc(1, sizeof(pipeline));
    if (!p) { snprintf(r->err, r->errlen, "бракує пам'яті"); return -1; }
    p->r = r;
    int qcap = r->out_h > 1440 ? 4 : 8;
    int rc = -1;
    wsosd_thread *td = NULL, *to = NULL;
    if (q_init(&p->q_dec, qcap) || q_init(&p->q_enc, qcap) ||
        pools_init(p->pool_work, p->work_ls, p->work_h, r->work_fmt, r->out_w, r->out_h) ||
        (r->sws_out && pools_init(p->pool_enc, p->enc_ls, p->enc_h, r->enc.sw_fmt, r->out_w, r->out_h))) {
        snprintf(r->err, r->errlen, "бракує пам'яті");
        goto out;
    }

    {
        pipe_item it = {NULL, NULL, wsosd_input_frame_time(&r->in, first)};
        if (r->out_fps > 0) r->last_slot = (int64_t)floor(it.t * r->out_fps + 0.5);
        int64_t pts = first->best_effort_timestamp != AV_NOPTS_VALUE ? first->best_effort_timestamp : first->pts;
        it.f = av_frame_clone(first);
        av_frame_unref(first);
        if (!it.f) { snprintf(r->err, r->errlen, "бракує пам'яті"); goto out; }
        it.f->pts = pts == AV_NOPTS_VALUE ? AV_NOPTS_VALUE : pts - r->v_origin;
        q_push(&p->q_dec, &it);
    }
    td = wsosd_thread_start(stage_decode, p);
    to = wsosd_thread_start(stage_overlay, p);
    if (!td || !to) {
        snprintf(r->err, r->errlen, "не вдалося запустити потоки");
        pipe_abort(p);
        goto join;
    }

    rc = 0;
    pipe_item it;
    double t_media = 0;
    while (q_pop(&p->q_enc, &it) == 0) {
        if (rc != 0 || p->abort) { item_free(&it); continue; }
        if (is_cancelled(r)) {
            rc = 1;
            item_free(&it);
            pipe_abort(p);
            continue;
        }
        double t0 = wsosd_time_now();
        int bad, is_video = it.f != NULL;
        if (it.pkt) {
            bad = write_audio(r, it.pkt) != 0;
        } else {
            int64_t pts = it.f->pts == AV_NOPTS_VALUE ? r->last_pts + 1 : it.f->pts;
            bad = submit(r, it.f, pts) != 0;
            r->frames_done++;
            t_media = it.t;
        }
        p->busy_enc += wsosd_time_now() - t0;
        item_free(&it);
        if (bad) { rc = -1; pipe_abort(p); continue; }
        if (is_video) report(r, t_media - r->t0, 0);
    }

join:
    wsosd_thread_join(td);
    wsosd_thread_join(to);
    r->busy[0] = p->busy_dec;
    r->busy[1] = p->busy_ovl;
    r->busy[2] = p->busy_enc;
    if (rc == 0 && (p->dec_err[0] || p->ovl_err[0])) {
        snprintf(r->err, r->errlen, "%s", p->dec_err[0] ? p->dec_err : p->ovl_err);
        rc = -1;
    }
    if (rc == 0 && r->frames_done == 0) {
        snprintf(r->err, r->errlen, "у відео немає кадрів");
        rc = -1;
    }
out:
    q_destroy(&p->q_dec);
    q_destroy(&p->q_enc);
    pools_free(p->pool_work);
    pools_free(p->pool_enc);
    free(p);
    return rc;
}

/* ------------------------------------------------------------------ */
/* режими 2/3: лише OSD (прозорий фон або хромакей)                   */
/* ------------------------------------------------------------------ */

static int run_osd_only(render_ctx *r)
{
    int w = 1920, h = 1080;
    AVRational fps = {r->s.alpha_fps > 0 ? r->s.alpha_fps : 60, 1};
    double dur = 0;
    if (r->have_input) {
        w = r->in.vst->codecpar->width;
        h = r->in.vst->codecpar->height;
        fps = r->in.fps;
        dur = r->in.duration;
    }
    if (dur <= 0 && r->have_osd) dur = r->osd.duration_ms / 1000.0;
    if (dur <= 0 && r->have_srt) dur = r->srt.entries[r->srt.count - 1].end_s;
    if (dur <= 0) {
        snprintf(r->err, r->errlen, "не вдалося визначити тривалість (потрібне відео, OSD або SRT)");
        return -1;
    }
    if (r->job->max_seconds > 0 && r->job->max_seconds < dur) dur = r->job->max_seconds;
    dur -= r->t0;   /* далі dur — тривалість відрізка */
    if (dur <= 0) {
        snprintf(r->err, r->errlen, "у вибраному відрізку немає кадрів");
        return -1;
    }
    if (r->s.out_height > 0 && r->s.out_height != h) {
        int oh = r->s.out_height & ~1;
        w = ((int)lrint((double)w * oh / h)) & ~1;
        h = oh;
    }
    r->out_w = w;
    r->out_h = h;
    int alpha = r->s.mode == WSOSD_MODE_ALPHA;
    r->work_fmt = alpha ? AV_PIX_FMT_RGBA : AV_PIX_FMT_YUV420P;

    wsosd_yuv_matrix m;
    wsosd_matrix_for(&m, AVCOL_SPC_BT709, 0, h);
    if (wsosd_draw_init(&r->draw, w, h, &m, &r->s, r->have_osd ? &r->osd : NULL,
                        r->have_srt ? &r->srt : NULL, r->job->font_path, r->err, r->errlen) != 0)
        return -1;

    r->work = av_frame_alloc();
    r->work->format = r->work_fmt;
    r->work->width = w;
    r->work->height = h;
    if (av_frame_get_buffer(r->work, 0) < 0) {
        snprintf(r->err, r->errlen, "бракує пам'яті");
        return -1;
    }

    wsosd_enc_params ep;
    memset(&ep, 0, sizeof(ep));
    ep.w = w;
    ep.h = h;
    ep.frame_rate = fps;
    ep.time_base = av_inv_q(fps);
    ep.alpha = alpha;
    ep.prefer = r->work_fmt;
    ep.primaries = AVCOL_PRI_BT709;
    ep.trc = AVCOL_TRC_BT709;
    ep.colorspace = AVCOL_SPC_BT709;
    ep.range = AVCOL_RANGE_MPEG;
    ep.global_header = (r->oc->oformat->flags & AVFMT_GLOBALHEADER) != 0;
    if (start_output(r, &ep) != 0) return -1;

    double fpsd = av_q2d(fps);
    int64_t n = (int64_t)ceil(dur * fpsd);
    r->frames_total = n;
    r->media_duration = dur;
    AVFrame *out = NULL;
    for (int64_t i = 0; i < n; i++) {
        if (is_cancelled(r)) return 1;
        double t = r->t0 + i / fpsd;
        if (wsosd_draw_changed(&r->draw, t) || !out) {
            if (av_frame_make_writable(r->work) < 0) {
                snprintf(r->err, r->errlen, "бракує пам'яті");
                return -1;
            }
            if (alpha) {
                for (int y = 0; y < h; y++) memset(r->work->data[0] + (size_t)y * r->work->linesize[0], 0, (size_t)w * 4);
                wsosd_rgba_frame rf = {r->work->data[0], r->work->linesize[0], w, h};
                wsosd_draw_frame(&r->draw, t, NULL, &rf);
            } else {
                wsosd_yuv_frame yf;
                fill_yuv_view(r->work, &yf);
                wsosd_yuv_fill(&yf, &m, r->s.chroma_rgb);
                wsosd_draw_frame(&r->draw, t, &yf, NULL);
            }
            out = r->work;
            if (r->sws_out) {
                if (av_frame_make_writable(r->encf) < 0) return -1;
                sws_scale(r->sws_out, (const uint8_t *const *)r->work->data, r->work->linesize, 0, h,
                          r->encf->data, r->encf->linesize);
            }
        }
        /* OSD не змінився: повторно відправляємо вже готовий кадр */
        AVFrame *f = r->sws_out ? r->encf : r->work;
        if (r->enc.hw_frames) {
            av_frame_unref(r->hwf);
            int ret = av_hwframe_get_buffer(r->enc.hw_frames, r->hwf, 0);
            if (ret >= 0) ret = av_hwframe_transfer_data(r->hwf, f, 0);
            if (ret < 0) { snprintf(r->err, r->errlen, "не вдалося передати кадр на GPU"); return -1; }
            f = r->hwf;
        }
        f->pts = i;
        if (encode(r, f) != 0) return -1;
        r->frames_done++;
        report(r, t - r->t0, 0);
    }
    return 0;
}

/* ------------------------------------------------------------------ */

static void cleanup(render_ctx *r)
{
    if (r->enc_open) wsosd_enc_close(&r->enc);
    wsosd_draw_free(&r->draw);
    if (r->oc) {
        if (!(r->oc->oformat->flags & AVFMT_NOFILE) && r->oc->pb) avio_closep(&r->oc->pb);
        avformat_free_context(r->oc);
    }
    for (int i = 0; i < r->audio_qn; i++) av_packet_free(&r->audio_q[i]);
    free(r->audio_q);
    if (r->have_input) wsosd_input_close(&r->in);
    if (r->have_osd) wsosd_osd_free(&r->osd);
    if (r->have_srt) wsosd_srt_free(&r->srt);
    sws_freeContext(r->sws_in);
    sws_freeContext(r->sws_out);
    av_frame_free(&r->work);
    av_frame_free(&r->encf);
    av_frame_free(&r->hwf);
    av_packet_free(&r->opkt);
}

/* ------------------------------------------------------------------ */
/* стиснення під заданий розмір файлу                                  */
/* ------------------------------------------------------------------ */

/* Біт на піксель на кадр, нижче якого FPV-відео з OSD помітно «сиплеться» (x264). */
#define WSOSD_MIN_BPP 0.06

static int plan_compress(render_ctx *r)
{
    if (!r->have_input || r->s.mode != WSOSD_MODE_OVERLAY) return 0;
    if (r->s.target_kb <= 0) {
        /* без цільового розміру max_fps просто обмежує частоту кадрів */
        double sf0 = av_q2d(r->in.fps);
        if (r->s.max_fps > 0 && r->s.max_fps < sf0 - 0.5) r->out_fps = r->s.max_fps;
        return 0;
    }
    double dur = r->in.duration;
    if (r->job->max_seconds > 0 && (dur <= 0 || r->job->max_seconds < dur)) dur = r->job->max_seconds;
    if (dur > 0) dur -= r->t0;
    if (dur <= 0) {
        snprintf(r->err, r->errlen, "невідома тривалість відео — не можу розрахувати бітрейт під розмір");
        return -1;
    }

    /* 1 МБ = 1 000 000 байт: так ліміт не перевищиться і для месенджерів, що рахують у МіБ;
       ~3% лишаємо на службові дані контейнера */
    double total_bps = r->s.target_kb * 1000.0 * 8.0 * 0.97 * r->budget_scale / dur;
    double abps = 0;
    if (r->s.copy_audio && r->in.ast) {
        abps = r->in.ast->codecpar->bit_rate > 0 ? (double)r->in.ast->codecpar->bit_rate : 128000.0;
        if (abps > total_bps * 0.25) {     /* звук з'їв би надто багато — прибираємо його */
            r->s.copy_audio = 0;
            abps = 0;
        }
    }
    double vbps = total_bps - abps;
    /* не роздуваємо відео понад бітрейт джерела */
    double src_bps = (double)r->in.vst->codecpar->bit_rate;
    if (src_bps <= 0 && r->in.ic->bit_rate > 0) src_bps = (double)r->in.ic->bit_rate - abps;
    if (src_bps > 0 && vbps > src_bps) vbps = src_bps;
    if (vbps < 40000) {
        double need_mb = (40000 + abps) * dur / 8.0 / 0.97 / 1e6;
        snprintf(r->err, r->errlen, "%.1f МБ замало для відео тривалістю %.0f с (потрібно щонайменше ~%.1f МБ)",
                 r->s.target_kb / 1000.0, dur, need_mb);
        return -1;
    }

    int sw = r->in.vst->codecpar->width, sh = r->in.vst->codecpar->height;
    double sf = av_q2d(r->in.fps);
    if (sw <= 0 || sh <= 0) return 0;

    /* висота і частота: перша пара, де вистачає бітів на піксель */
    int want_h = r->s.out_height, want_f = r->s.max_fps;
    if (want_h <= 0 || want_f <= 0) {
        static const int heights[] = {2160, 1440, 1080, 720, 540, 480, 360, 270, 0};
        int cand_h[12], nh = 0;
        cand_h[nh++] = sh;
        for (int i = 0; heights[i]; i++) if (heights[i] < sh) cand_h[nh++] = heights[i];
        double cand_f[2] = {sf, sf > 31 ? 30.0 : sf};
        int best_h = cand_h[nh - 1];
        double best_f = cand_f[1];
        int found = 0;
        for (int i = 0; i < nh && !found; i++) {
            int h = want_h > 0 ? want_h : cand_h[i];
            double w = (double)sw * h / sh;
            for (int k = 0; k < 2 && !found; k++) {
                double f = want_f > 0 ? want_f : cand_f[k];
                if (vbps / (w * h * f) >= WSOSD_MIN_BPP) { best_h = h; best_f = f; found = 1; }
            }
            if (want_h > 0) { if (!found) best_h = want_h; break; }
        }
        if (want_h <= 0) want_h = best_h;
        if (want_f <= 0) want_f = (int)lrint(best_f);
    }
    r->s.out_height = want_h != sh ? want_h : 0;
    r->out_fps = (want_f > 0 && want_f < sf - 0.5) ? want_f : 0;

    r->s.rate_mode = WSOSD_RATE_BITRATE;
    r->s.bitrate_kbps = (int)(vbps / 1000.0);
    /* за фіксованого розміру якість вирішує кодер: x264 на CPU тут кращий за апаратні */
    if (!strcmp(r->s.encoder, "auto") && r->s.device != WSOSD_DEVICE_GPU) {
        const char *cpu = wsosd_encoder_pick(WSOSD_DEVICE_CPU, r->s.codec, 0);
        if (cpu) {
            wsosd_strlcpy(r->s.encoder, cpu, sizeof(r->s.encoder));
            /* «faster»: на ~20% швидше за «medium», а за заданого розміру файлу різниця в якості мала */
            if (!r->s.preset[0] && !strcmp(cpu, "libx264")) wsosd_strlcpy(r->s.preset, "faster", sizeof(r->s.preset));
        }
    }
    return 0;
}

static int wsosd_render_once(const wsosd_job *job, char *err, size_t errlen, double budget_scale, int attempt);

static int wsosd_render_once(const wsosd_job *job, char *err, size_t errlen, double budget_scale, int attempt)
{
    render_ctx r;
    memset(&r, 0, sizeof(r));
    r.job = job;
    r.s = *job->settings;
    r.err = err;
    r.errlen = errlen;
    r.last_pts = INT64_MIN / 2;
    r.budget_scale = budget_scale;
    r.attempt = attempt;
    r.t0 = job->start_seconds > 0 ? job->start_seconds : 0;
    if (job->max_seconds > 0 && r.t0 >= job->max_seconds) {
        snprintf(err, errlen, "початок відрізка має бути раніше за кінець");
        return -1;
    }
    err[0] = 0;
    r.t_start = wsosd_time_now();

    int rc = -1;
    if (!job->out_path || !*job->out_path) {
        snprintf(err, errlen, "не вказано вихідний файл");
        return -1;
    }
    wsosd_perf_mode(1);
    if (job->osd_path && *job->osd_path && r.s.osd_enable) {
        if (wsosd_osd_load(job->osd_path, &r.osd, err, errlen) != 0) goto done;
        r.have_osd = 1;
    }
    if (job->srt_path && *job->srt_path && r.s.srt_enable) {
        if (wsosd_srt_load(job->srt_path, &r.srt, err, errlen) == 0) r.have_srt = 1;
        else err[0] = 0;   /* SRT необов'язковий; пошкоджені файли ігноруємо */
    }
    if (job->video_path && *job->video_path) {
        /* «Процесор» — без апаратного декодування; «Відеокарта» — завжди пробуємо його */
        int hw = r.s.device != WSOSD_DEVICE_CPU && r.s.mode == WSOSD_MODE_OVERLAY &&
                 (r.s.hw_decode || r.s.device == WSOSD_DEVICE_GPU);
        if (wsosd_input_open(&r.in, job->video_path, hw, err, errlen) != 0) goto done;
        r.have_input = 1;
        if (r.t0 > 0) wsosd_input_seek(&r.in, r.t0);
        if (plan_compress(&r) != 0) goto done;
    } else if (r.s.mode == WSOSD_MODE_OVERLAY) {
        snprintf(err, errlen, "не вказано вхідне відео");
        goto done;
    }

    {
        const char *enc = resolve_encoder(&r.s);
        if (!enc) {
            snprintf(err, errlen, "на цьому ПК немає апаратного кодера %s на відеокарті; виберіть «Процесор» або інший кодек",
                     wsosd_codec_name(r.s.codec));
            goto done;
        }
        wsosd_strlcpy(r.enc_name, enc, sizeof(r.enc_name));
    }
    r.opkt = av_packet_alloc();
    if (open_output(&r) != 0) goto done;

    rc = r.s.mode == WSOSD_MODE_OVERLAY ? run_overlay(&r) : run_osd_only(&r);
    if (rc == 0) {
        if (encode(&r, NULL) != 0) rc = -1;   /* дочитуємо кодер */
    }
    if (rc == 0 && r.header_written) {
        int ret = av_write_trailer(r.oc);
        if (ret < 0) {
            snprintf(err, errlen, "не вдалося завершити вихідний файл: %s", av_err2str(ret));
            rc = -1;
        }
    }
    if (rc == 0) {
        r.media_duration = r.media_duration > 0 ? r.media_duration : 0;
        report(&r, r.media_duration, 1);
    }

done:
    {
        int created = r.created;
        cleanup(&r);
        if (rc != 0 && created) wsosd_remove(job->out_path);   /* не залишаємо недописаних файлів */
    }
    if (rc == 1 && !err[0]) snprintf(err, errlen, "скасовано");
    wsosd_perf_mode(0);
    return rc;
}

int wsosd_render(const wsosd_job *job, char *err, size_t errlen)
{
    const wsosd_settings *s = job->settings;
    int fit = s->target_kb > 0 && s->mode == WSOSD_MODE_OVERLAY && job->out_path &&
              strcmp(job->out_path, WSOSD_NULL_OUTPUT) != 0;
    double scale = 1.0;
    for (int attempt = 0;; attempt++) {
        int rc = wsosd_render_once(job, err, errlen, scale, attempt + 1);
        if (rc != 0 || !fit) return rc;
        double limit = s->target_kb * 1000.0;
        int64_t size = wsosd_file_size(job->out_path);
        if (size >= 0 && size <= limit) return 0;
        /* помірне перевищення виправляємо повтором; якщо ж кодер узагалі не тримає
           бітрейт (у рази більше), повтор не допоможе */
        if (attempt == 2 || size > limit * 1.5) {
            wsosd_remove(job->out_path);
            snprintf(err, errlen, "не вдалося вмістити у %.1f МБ: вийшло %.2f МБ — кодер не втримав "
                     "такий низький бітрейт; спробуйте кодер libx264 або меншу роздільність",
                     limit / 1e6, size / 1e6);
            return -1;
        }
        /* перевищили ліміт: зменшуємо бюджет пропорційно і кодуємо ще раз */
        scale *= limit / (double)size * 0.97;
    }
}
