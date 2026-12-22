/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Перегляд одного кадру: той самий код малювання, що й у рендері, результат у RGBA. */
#include "wsosd/wsosd.h"
#include "platform.h"
#include "media.h"
#include "draw.h"

#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
#include <libavformat/avio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct wsosd_preview {
    wsosd_input in;
    AVFrame *cached;
    AVFrame *gray;          /* тло для швидкого перегляду «лише OSD» */
    double cached_t;
    int have_cached;
    AVFrame *work;
    struct SwsContext *sws_in, *sws_rgb;

    wsosd_draw draw;
    int draw_ok;
    wsosd_settings draw_s;
    char draw_font[1024];
    const void *draw_osd, *draw_srt;
    int draw_w, draw_h;
};

wsosd_preview *wsosd_preview_open(const char *video_path, char *err, size_t errlen)
{
    wsosd_preview *p = (wsosd_preview *)calloc(1, sizeof(*p));
    if (!p) return NULL;
    if (wsosd_input_open(&p->in, video_path, 0, err, errlen) != 0) {
        free(p);
        return NULL;
    }
    p->cached = av_frame_alloc();
    p->work = av_frame_alloc();
    return p;
}

void wsosd_preview_close(wsosd_preview *p)
{
    if (!p) return;
    if (p->draw_ok) wsosd_draw_free(&p->draw);
    av_frame_free(&p->cached);
    av_frame_free(&p->gray);
    av_frame_free(&p->work);
    sws_freeContext(p->sws_in);
    sws_freeContext(p->sws_rgb);
    wsosd_input_close(&p->in);
    free(p);
}

double wsosd_preview_duration(const wsosd_preview *p)
{
    return p->in.duration;
}

void wsosd_preview_size(const wsosd_preview *p, int *w, int *h)
{
    *w = p->in.vst->codecpar->width;
    *h = p->in.vst->codecpar->height;
}

static int decode_at(wsosd_preview *p, double t, char *err, size_t errlen)
{
    double frame_dur = 1.0 / av_q2d(p->in.fps);
    if (p->have_cached && fabs(p->cached_t - t) < frame_dur * 0.5) return 0;
    /* невеликий крок уперед: декодуємо далі; інакше перемотуємо */
    int need_seek = !p->have_cached || t < p->cached_t || t - p->cached_t > 2.0;
    if (need_seek) wsosd_input_seek(&p->in, t);
    int got = 0;
    for (int i = 0; i < 2000; i++) {
        AVFrame *f;
        int r = wsosd_input_next(&p->in, &f, NULL, NULL, err, errlen);
        if (r < 0) return -1;
        if (r == 1) break;
        double ft = wsosd_input_frame_time(&p->in, f);
        av_frame_unref(p->cached);
        av_frame_ref(p->cached, f);
        p->cached_t = ft;
        got = 1;
        if (ft >= t - frame_dur * 0.5) break;
    }
    if (!got && !p->have_cached) {
        snprintf(err, errlen, "немає кадру на %.2f с", t);
        return -1;
    }
    p->have_cached = 1;
    return 0;
}

int wsosd_preview_render(wsosd_preview *p, double time_s, const wsosd_settings *s,
                         const wsosd_osd_file *osd, const wsosd_srt_file *srt,
                         const char *font_path, uint8_t *rgba, int *w, int *h,
                         char *err, size_t errlen)
{
    return wsosd_preview_render_ex(p, time_s, s, osd, srt, font_path, 0, rgba, w, h, err, errlen);
}

/* тло для «лише OSD»: сірий кадр розміру джерела, без декодування */
static AVFrame *gray_frame(wsosd_preview *p)
{
    if (p->gray) return p->gray;
    AVFrame *g = av_frame_alloc();
    if (!g) return NULL;
    g->format = AV_PIX_FMT_YUV420P;
    g->width = p->in.vst->codecpar->width;
    g->height = p->in.vst->codecpar->height;
    g->color_range = AVCOL_RANGE_MPEG;
    g->colorspace = AVCOL_SPC_BT709;
    if (av_frame_get_buffer(g, 0) < 0) { av_frame_free(&g); return NULL; }
    wsosd_yuv_matrix m;
    wsosd_matrix_for(&m, AVCOL_SPC_BT709, 0, g->height);
    wsosd_yuv_frame yf = {{g->data[0], g->data[1], g->data[2]}, {g->linesize[0], g->linesize[1], g->linesize[2]},
                          g->width, g->height, 0};
    static const uint8_t bg[3] = {48, 52, 60};
    wsosd_yuv_fill(&yf, &m, bg);
    p->gray = g;
    return g;
}

int wsosd_preview_render_ex(wsosd_preview *p, double time_s, const wsosd_settings *s,
                            const wsosd_osd_file *osd, const wsosd_srt_file *srt,
                            const char *font_path, int osd_only, uint8_t *rgba, int *w, int *h,
                            char *err, size_t errlen)
{
    AVFrame *f;
    double draw_t;
    if (osd_only) {
        f = gray_frame(p);
        if (!f) { snprintf(err, errlen, "бракує пам'яті"); return -1; }
        draw_t = time_s;
    } else {
        if (decode_at(p, time_s, err, errlen) != 0) return -1;
        f = p->cached;
        draw_t = p->cached_t;
    }
    int sw = f->width, sh = f->height;
    int ow = sw, oh = sh;
    if (s->out_height > 0 && s->out_height != sh) {
        oh = s->out_height & ~1;
        ow = ((int)lrint((double)sw * oh / sh)) & ~1;
    }
    int full = f->color_range == AVCOL_RANGE_JPEG || f->format == AV_PIX_FMT_YUVJ420P;

    /* робоча копія в YUV420P вихідного розміру */
    if (p->work->width != ow || p->work->height != oh) {
        av_frame_unref(p->work);
        p->work->format = AV_PIX_FMT_YUV420P;
        p->work->width = ow;
        p->work->height = oh;
        if (av_frame_get_buffer(p->work, 0) < 0) {
            snprintf(err, errlen, "бракує пам'яті");
            return -1;
        }
    }
    p->sws_in = sws_getCachedContext(p->sws_in, sw, sh, (enum AVPixelFormat)f->format, ow, oh,
                                     AV_PIX_FMT_YUV420P, SWS_BICUBIC, NULL, NULL, NULL);
    p->sws_rgb = sws_getCachedContext(p->sws_rgb, ow, oh, AV_PIX_FMT_YUV420P, ow, oh, AV_PIX_FMT_RGBA,
                                      SWS_BICUBIC | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INT, NULL, NULL, NULL);
    if (!p->sws_in || !p->sws_rgb) {
        snprintf(err, errlen, "непідтримуваний формат пікселів");
        return -1;
    }
    const int *coef_def = sws_getCoefficients(SWS_CS_DEFAULT);
    sws_setColorspaceDetails(p->sws_in, coef_def, full, coef_def, full, 0, 1 << 16, 1 << 16);
    int spc = (f->colorspace == AVCOL_SPC_BT470BG || f->colorspace == AVCOL_SPC_SMPTE170M ||
               (f->colorspace == AVCOL_SPC_UNSPECIFIED && oh < 720))
                  ? SWS_CS_ITU601 : SWS_CS_ITU709;
    sws_setColorspaceDetails(p->sws_rgb, sws_getCoefficients(spc), full, sws_getCoefficients(spc), 1,
                             0, 1 << 16, 1 << 16);
    sws_scale(p->sws_in, (const uint8_t *const *)f->data, f->linesize, 0, sh, p->work->data, p->work->linesize);

    if (s->mode != WSOSD_MODE_OVERLAY) {
        /* показуємо, як виглядатиме «лише OSD»: колір хромакею / сірий фон */
        wsosd_yuv_matrix m0;
        wsosd_matrix_for(&m0, f->colorspace, full, oh);
        wsosd_yuv_frame yf = {{p->work->data[0], p->work->data[1], p->work->data[2]},
                              {p->work->linesize[0], p->work->linesize[1], p->work->linesize[2]}, ow, oh, 0};
        uint8_t grey[3] = {96, 96, 96};
        wsosd_yuv_fill(&yf, &m0, s->mode == WSOSD_MODE_CHROMA ? s->chroma_rgb : grey);
    }

    /* атласи символів перебудовуємо лише тоді, коли змінилося щось суттєве */
    int rebuild = !p->draw_ok || p->draw_w != ow || p->draw_h != oh || p->draw_osd != osd ||
                  p->draw_srt != srt || strcmp(p->draw_font, font_path ? font_path : "") != 0 ||
                  p->draw_s.osd_scale != s->osd_scale || p->draw_s.srt_scale != s->srt_scale ||
                  p->draw_s.osd_enable != s->osd_enable || p->draw_s.srt_enable != s->srt_enable ||
                  p->draw_s.logo_enable != s->logo_enable || strcmp(p->draw_s.logo_path, s->logo_path) ||
                  p->draw_s.logo_opacity != s->logo_opacity || p->draw_s.logo_size != s->logo_size ||
                  p->draw_s.logo_pos != s->logo_pos || p->draw_s.logo_margin != s->logo_margin;
    /* режим накладання і вирівнювання SRT діють без перебудови (p->draw.s оновлюється нижче) */
    if (rebuild) {
        if (p->draw_ok) wsosd_draw_free(&p->draw);
        p->draw_ok = 0;
        wsosd_yuv_matrix m;
        wsosd_matrix_for(&m, f->colorspace, full, oh);
        if (wsosd_draw_init(&p->draw, ow, oh, &m, s, osd, srt, font_path, err, errlen) != 0) return -1;
        p->draw_ok = 1;
        p->draw_w = ow;
        p->draw_h = oh;
        p->draw_osd = osd;
        p->draw_srt = srt;
        p->draw_s = *s;
        wsosd_strlcpy(p->draw_font, font_path ? font_path : "", sizeof(p->draw_font));
    }
    /* прості налаштування (зсув, маска, поля SRT, час) діють без перебудови */
    p->draw.s = *s;
    p->draw.osd = (s->osd_enable && osd && osd->frame_count) ? osd : NULL;
    p->draw.srt = (s->srt_enable && srt && srt->count) ? srt : NULL;
    wsosd_layout_compute(ow, oh, s, &p->draw.layout);
    if (p->draw.osd_at.cw && (p->draw.layout.cw != p->draw.osd_at.cw || p->draw.layout.ch != p->draw.osd_at.ch)) {
        /* масштаб змінився так, що змінився розмір комірки */
        wsosd_draw_free(&p->draw);
        p->draw_ok = 0;
        return wsosd_preview_render_ex(p, time_s, s, osd, srt, font_path, osd_only, rgba, w, h, err, errlen);
    }

    wsosd_yuv_frame view = {{p->work->data[0], p->work->data[1], p->work->data[2]},
                            {p->work->linesize[0], p->work->linesize[1], p->work->linesize[2]}, ow, oh, 0};
    wsosd_draw_frame(&p->draw, draw_t, &view, NULL);

    uint8_t *dst[4] = {rgba, NULL, NULL, NULL};
    int dls[4] = {ow * 4, 0, 0, 0};
    sws_scale(p->sws_rgb, (const uint8_t *const *)p->work->data, p->work->linesize, 0, oh, dst, dls);
    *w = ow;
    *h = oh;
    return 0;
}

/* ------------------------------------------------------------------ */
/* мініатюри для стрічки підрізки                                      */
/* ------------------------------------------------------------------ */

int wsosd_thumbs(const char *video, int count, int th, volatile int *cancel, uint8_t **rgba_out, int *tw_out,
                 double *duration, char *err, size_t errlen)
{
    *rgba_out = NULL;
    *tw_out = 0;
    if (count < 1 || th < 8) return -1;
    wsosd_input in;
    memset(&in, 0, sizeof(in));
    if (wsosd_input_open(&in, video, 0, err, errlen) != 0) return -1;
    int vw = in.vst->codecpar->width, vh = in.vst->codecpar->height;
    int tw = vh > 0 ? (int)lrint((double)vw * th / vh) : th * 16 / 9;
    if (tw < 8) tw = 8;
    double dur = in.duration;
    if (duration) *duration = dur;
    uint8_t *buf = (uint8_t *)calloc((size_t)count * tw * th, 4);
    struct SwsContext *sws = NULL;
    int rc = buf ? 0 : -1;
    double pos = -1e9;   /* час останнього декодованого кадру */
    for (int i = 0; rc == 0 && i < count; i++) {
        if (cancel && *cancel) { rc = -1; break; }
        double t = dur > 0 ? dur * (i + 0.5) / count : 0;
        /* близько попереду — декодуємо далі; далеко — перемотуємо до ключового кадру */
        if (t < pos || t - pos > 3.0) wsosd_input_seek(&in, t);
        AVFrame *f = NULL;
        /* для мініатюри точність не потрібна: беремо перший кадр не далі ніж за 2 с до потрібного
           (інакше за рідких ключових кадрів доводилося б декодувати сотні кадрів на кожну мініатюру) */
        for (int k = 0; k < 400; k++) {
            if (cancel && *cancel) { f = NULL; break; }
            int r = wsosd_input_next(&in, &f, NULL, NULL, err, errlen);
            if (r != 0) { f = NULL; break; }
            pos = wsosd_input_frame_time(&in, f);
            if (pos >= t - 2.0) break;
        }
        if (!f) continue;
        sws = sws_getCachedContext(sws, f->width, f->height, (enum AVPixelFormat)f->format, tw, th, AV_PIX_FMT_RGBA,
                                   SWS_BILINEAR, NULL, NULL, NULL);
        if (!sws) continue;
        uint8_t *dst[4] = {buf + (size_t)i * tw * th * 4, NULL, NULL, NULL};
        int dls[4] = {tw * 4, 0, 0, 0};
        sws_scale(sws, (const uint8_t *const *)f->data, f->linesize, 0, f->height, dst, dls);
    }
    sws_freeContext(sws);
    wsosd_input_close(&in);
    if (rc != 0) {
        free(buf);
        return -1;
    }
    *rgba_out = buf;
    *tw_out = tw;
    return 0;
}

/* ------------------------------------------------------------------ */
/* скріншот: RGBA -> PNG (кодер PNG з FFmpeg; шлях у UTF-8)             */
/* ------------------------------------------------------------------ */

int wsosd_save_png(const char *path, const uint8_t *rgba, int w, int h, char *err, size_t errlen)
{
    const AVCodec *c = avcodec_find_encoder(AV_CODEC_ID_PNG);
    AVCodecContext *ctx = c ? avcodec_alloc_context3(c) : NULL;
    AVFrame *f = av_frame_alloc();
    AVPacket *pkt = av_packet_alloc();
    int rc = -1;
    if (!ctx || !f || !pkt) {
        snprintf(err, errlen, "немає кодера PNG");
        goto done;
    }
    ctx->width = w;
    ctx->height = h;
    ctx->pix_fmt = AV_PIX_FMT_RGB24;   /* без прозорості — так менше і всюди відкривається */
    ctx->time_base = (AVRational){1, 25};
    if (avcodec_open2(ctx, c, NULL) < 0) {
        snprintf(err, errlen, "не вдалося відкрити кодер PNG");
        goto done;
    }
    f->format = AV_PIX_FMT_RGB24;
    f->width = w;
    f->height = h;
    if (av_frame_get_buffer(f, 0) < 0) goto done;
    for (int y = 0; y < h; y++) {
        const uint8_t *s = rgba + (size_t)y * w * 4;
        uint8_t *d = f->data[0] + (size_t)y * f->linesize[0];
        for (int x = 0; x < w; x++) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d += 3; s += 4; }
    }
    if (avcodec_send_frame(ctx, f) < 0 || avcodec_send_frame(ctx, NULL) < 0 || avcodec_receive_packet(ctx, pkt) < 0) {
        snprintf(err, errlen, "не вдалося стиснути PNG");
        goto done;
    }
    AVIOContext *io = NULL;
    if (avio_open(&io, path, AVIO_FLAG_WRITE) < 0) {
        snprintf(err, errlen, "не вдалося записати '%s'", path);
        goto done;
    }
    avio_write(io, pkt->data, pkt->size);
    avio_closep(&io);
    rc = 0;
done:
    av_packet_free(&pkt);
    av_frame_free(&f);
    avcodec_free_context(&ctx);
    return rc;
}
