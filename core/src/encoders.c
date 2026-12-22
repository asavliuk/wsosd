/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
#include "enc.h"
#include "platform.h"

#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libavutil/error.h>
#include <string.h>
#include <stdio.h>

typedef enum {
    FAM_X264, FAM_X265, FAM_SVTAV1, FAM_NVENC, FAM_QSV, FAM_AMF,
    FAM_PRORES, FAM_FFV1, FAM_VP9, FAM_QTRLE, FAM_MF
} family;

typedef struct {
    const char *name;
    const char *label;
    family fam;
    int hardware;
    int alpha;
} enc_def;

static const enc_def k_encoders[] = {
    {"libx264",           "H.264 - x264 (CPU)",              FAM_X264,   0, 0},
    {"libx265",           "H.265 - x265 (CPU)",              FAM_X265,   0, 0},
    {"libsvtav1",         "AV1 - SVT-AV1 (CPU)",             FAM_SVTAV1, 0, 0},
    {"h264_nvenc",        "H.264 - NVIDIA NVENC",            FAM_NVENC,  1, 0},
    {"hevc_nvenc",        "H.265 - NVIDIA NVENC",            FAM_NVENC,  1, 0},
    {"av1_nvenc",         "AV1 - NVIDIA NVENC",              FAM_NVENC,  1, 0},
    {"h264_qsv",          "H.264 - Intel Quick Sync",        FAM_QSV,    1, 0},
    {"hevc_qsv",          "H.265 - Intel Quick Sync",        FAM_QSV,    1, 0},
    {"av1_qsv",           "AV1 - Intel Quick Sync",          FAM_QSV,    1, 0},
    {"h264_amf",          "H.264 - AMD AMF",                 FAM_AMF,    1, 0},
    {"hevc_amf",          "H.265 - AMD AMF",                 FAM_AMF,    1, 0},
    {"av1_amf",           "AV1 - AMD AMF",                   FAM_AMF,    1, 0},
    {"h264_mf",           "H.264 - Media Foundation",        FAM_MF,     1, 0},
    {"prores_ks",         "ProRes (монтаж / альфа 4444)",      FAM_PRORES, 0, 1},
    {"ffv1",              "FFV1 без втрат",                   FAM_FFV1,   0, 0},
    {"libvpx-vp9",        "VP9 (WebM, альфа)",               FAM_VP9,    0, 1},
    {"qtrle",             "QuickTime Animation (альфа)",     FAM_QTRLE,  0, 1},
};
#define N_ENCODERS ((int)(sizeof(k_encoders) / sizeof(k_encoders[0])))

static const enc_def *find_def(const char *name)
{
    for (int i = 0; i < N_ENCODERS; i++)
        if (!strcmp(k_encoders[i].name, name)) return &k_encoders[i];
    return NULL;
}

const enum AVPixelFormat *wsosd_codec_pix_fmts(const AVCodec *c)
{
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(61, 13, 100)
    const void *cfg = NULL;
    int n = 0;
    if (avcodec_get_supported_config(NULL, c, AV_CODEC_CONFIG_PIX_FORMAT, 0, &cfg, &n) < 0) return NULL;
    return (const enum AVPixelFormat *)cfg;
#else
    return c->pix_fmts;
#endif
}

static int has_fmt(const enum AVPixelFormat *l, enum AVPixelFormat f)
{
    if (!l) return 0;
    for (; *l != AV_PIX_FMT_NONE; l++)
        if (*l == f) return 1;
    return 0;
}

const char *wsosd_enc_default_ext(const char *name, int alpha)
{
    const enc_def *d = find_def(name);
    if (!d) return "mp4";
    switch (d->fam) {
    case FAM_PRORES:
    case FAM_QTRLE: return "mov";
    case FAM_FFV1:  return "mkv";
    case FAM_VP9:   return "webm";
    default:        return alpha ? "mov" : "mp4";
    }
}

static enum AVPixelFormat choose_fmt(const AVCodec *c, const enc_def *d, const wsosd_enc_params *p)
{
    const enum AVPixelFormat *l = wsosd_codec_pix_fmts(c);
    if (p->alpha) {
        static const enum AVPixelFormat pref[] = {
            AV_PIX_FMT_YUVA444P10LE, AV_PIX_FMT_YUVA420P, AV_PIX_FMT_ARGB,
            AV_PIX_FMT_RGBA, AV_PIX_FMT_BGRA, AV_PIX_FMT_NONE
        };
        for (int i = 0; pref[i] != AV_PIX_FMT_NONE; i++)
            if (has_fmt(l, pref[i])) return pref[i];
        return AV_PIX_FMT_NONE;
    }
    if (d && d->fam == FAM_PRORES) return AV_PIX_FMT_YUV422P10LE;
    if (!l) return p->prefer != AV_PIX_FMT_NONE ? p->prefer : AV_PIX_FMT_YUV420P;
    if (p->prefer != AV_PIX_FMT_NONE && has_fmt(l, p->prefer)) return p->prefer;
    if (has_fmt(l, AV_PIX_FMT_YUV420P)) return AV_PIX_FMT_YUV420P;
    if (has_fmt(l, AV_PIX_FMT_NV12)) return AV_PIX_FMT_NV12;
    for (; *l != AV_PIX_FMT_NONE; l++) {
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(*l);
        if (desc && !(desc->flags & AV_PIX_FMT_FLAG_HWACCEL)) return *l;
    }
    return AV_PIX_FMT_NONE;
}

static void dset(AVDictionary **d, const char *k, const char *v) { av_dict_set(d, k, v, 0); }
static void dseti(AVDictionary **d, const char *k, int v) { av_dict_set_int(d, k, v, 0); }

static void apply_rate(AVCodecContext *c, AVDictionary **o, const enc_def *d, const wsosd_settings *s)
{
    const char *preset = s->preset[0] ? s->preset : NULL;
    int q = s->quality;
    int64_t br = (int64_t)s->bitrate_kbps * 1000;
    int qmode = s->rate_mode == WSOSD_RATE_QUALITY;
    char buf[32];

    switch (d ? d->fam : FAM_X264) {
    case FAM_X264:
    case FAM_X265:
        dset(o, "preset", preset ? preset : "fast");
        if (qmode) dseti(o, "crf", q);
        else c->bit_rate = br;
        if (d && d->fam == FAM_X265 && av_log_get_level() < AV_LOG_INFO)
            dset(o, "x265-params", "log-level=error");
        break;
    case FAM_SVTAV1:
        dset(o, "preset", preset ? preset : "8");
        if (qmode) dseti(o, "crf", q > 63 ? 63 : q);
        else c->bit_rate = br;
        break;
    case FAM_NVENC:
        dset(o, "preset", preset ? preset : "p5");
        dset(o, "tune", "hq");
        if (qmode) {
            dset(o, "rc", "vbr");
            dseti(o, "cq", q);
            c->bit_rate = 0;
        } else {
            dset(o, "rc", "vbr");
            c->bit_rate = br;
            c->rc_max_rate = br * 3 / 2;
            c->rc_buffer_size = (int)(br * 2);
        }
        break;
    case FAM_QSV:
        dset(o, "preset", preset ? preset : "medium");
        if (qmode) c->global_quality = q;
        else c->bit_rate = br;
        break;
    case FAM_AMF:
        dset(o, "quality", preset ? preset : "quality");
        if (qmode) {
            dset(o, "rc", "cqp");
            dseti(o, "qp_i", q);
            dseti(o, "qp_p", q);
            dseti(o, "qp_b", q);
        } else {
            dset(o, "rc", "vbr_peak");
            c->bit_rate = br;
            c->rc_max_rate = br * 3 / 2;
        }
        break;
    case FAM_MF:
        if (qmode) {
            dset(o, "rate_control", "quality");
            snprintf(buf, sizeof(buf), "%d", 100 - q * 2 < 1 ? 1 : 100 - q * 2);
            dset(o, "quality", buf);
        } else {
            c->bit_rate = br;
        }
        dset(o, "hw_encoding", "1");
        break;
    case FAM_PRORES:
        dset(o, "profile", c->pix_fmt == AV_PIX_FMT_YUVA444P10LE ? "4444" : "hq");
        dset(o, "vendor", "apl0");
        break;
    case FAM_FFV1:
        dseti(o, "level", 3);
        dseti(o, "slices", 16);
        dseti(o, "slicecrc", 1);
        break;
    case FAM_VP9:
        dset(o, "deadline", "good");
        dseti(o, "cpu-used", 4);
        dseti(o, "row-mt", 1);
        if (qmode) { dseti(o, "crf", q > 63 ? 63 : q); c->bit_rate = 0; }
        else c->bit_rate = br;
        break;
    case FAM_QTRLE:
        break;
    }
}

int wsosd_enc_open(wsosd_encoder *e, const char *name, const wsosd_enc_params *p,
                   const wsosd_settings *s, char *err, size_t errlen)
{
    memset(e, 0, sizeof(*e));
    const AVCodec *codec = avcodec_find_encoder_by_name(name);
    if (!codec) {
        snprintf(err, errlen, "кодер '%s' відсутній у цій збірці FFmpeg", name);
        return -1;
    }
    const enc_def *d = find_def(name);
    enum AVPixelFormat fmt = choose_fmt(codec, d, p);
    if (fmt == AV_PIX_FMT_NONE) {
        snprintf(err, errlen, "кодер '%s' не має придатного формату пікселів%s", name,
                 p->alpha ? " з альфа-каналом" : "");
        return -1;
    }

    AVCodecContext *c = avcodec_alloc_context3(codec);
    if (!c) { snprintf(err, errlen, "бракує пам'яті"); return -1; }
    c->width = p->w;
    c->height = p->h;
    c->time_base = p->time_base;
    c->framerate = p->frame_rate;
    c->sample_aspect_ratio = (AVRational){1, 1};
    c->pix_fmt = fmt;
    c->color_primaries = p->primaries;
    c->color_trc = p->trc;
    c->colorspace = p->colorspace;
    c->color_range = p->range;
    c->thread_count = 0;
    if (p->global_header) c->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

    int ret;
    AVDictionary *opts = NULL;
    apply_rate(c, &opts, d, s);
    ret = avcodec_open2(c, codec, &opts);
    av_dict_free(&opts);
    if (ret < 0) {
        snprintf(err, errlen, "не вдалося запустити кодер '%s': %s", name, av_err2str(ret));
        avcodec_free_context(&c);
        wsosd_enc_close(e);
        return -1;
    }
    e->ctx = c;
    e->sw_fmt = fmt;
    return 0;
}

void wsosd_enc_close(wsosd_encoder *e)
{
    if (e->ctx) avcodec_free_context(&e->ctx);
    av_buffer_unref(&e->hw_frames);
    av_buffer_unref(&e->hw_device);
}

/* ------------------------------------------------------------------ */
/* перелік / перевірка                                                 */
/* ------------------------------------------------------------------ */

/* результати перевірки кожного кодера: 0 = ще не перевіряли, 1 = працює, 2 = ні */
static volatile int g_probe_cache[64];

static int probe_encoder_raw(const enc_def *d);

static int probe_encoder(const enc_def *d)
{
    int idx = (int)(d - k_encoders);
    if (idx >= 0 && idx < 64 && g_probe_cache[idx]) return g_probe_cache[idx] == 1;
    int ok = probe_encoder_raw(d);
    if (idx >= 0 && idx < 64) g_probe_cache[idx] = ok ? 1 : 2;
    return ok;
}

static int probe_encoder_raw(const enc_def *d)
{
    wsosd_settings s;
    wsosd_settings_default(&s);
    wsosd_enc_params p;
    memset(&p, 0, sizeof(p));
    p.w = 640;
    p.h = 480;
    p.time_base = (AVRational){1, 60};
    p.frame_rate = (AVRational){60, 1};
    p.alpha = 0;
    p.prefer = AV_PIX_FMT_NONE;
    p.primaries = AVCOL_PRI_UNSPECIFIED;
    p.trc = AVCOL_TRC_UNSPECIFIED;
    p.colorspace = AVCOL_SPC_UNSPECIFIED;
    p.range = AVCOL_RANGE_MPEG;
    wsosd_encoder e;
    char err[256];
    int lvl = av_log_get_level();
    av_log_set_level(AV_LOG_QUIET);
    int ok = wsosd_enc_open(&e, d->name, &p, &s, err, sizeof(err)) == 0;
    av_log_set_level(lvl);
    if (ok) wsosd_enc_close(&e);
    return ok;
}

int wsosd_encoders_list(wsosd_encoder_info *out, int max, int probe)
{
    int n = 0;
    for (int i = 0; i < N_ENCODERS && n < max; i++) {
        const enc_def *d = &k_encoders[i];
        if (!avcodec_find_encoder_by_name(d->name)) continue;
        if (probe && d->hardware && !probe_encoder(d)) continue;
        out[n].name = d->name;
        out[n].label = d->label;
        out[n].hardware = d->hardware;
        out[n].alpha = d->alpha;
        n++;
    }
    return n;
}

const char *wsosd_codec_name(wsosd_codec codec)
{
    switch (codec) {
    case WSOSD_CODEC_HEVC: return "H.265";
    case WSOSD_CODEC_AV1:  return "AV1";
    default:               return "H.264";
    }
}

static const char *try_list(const char *const *list, int probe)
{
    for (int i = 0; list[i]; i++) {
        const enc_def *d = find_def(list[i]);
        if (!d || !avcodec_find_encoder_by_name(list[i])) continue;
        if (d->hardware && (!probe || !probe_encoder(d))) continue;
        return list[i];
    }
    return NULL;
}

const char *wsosd_encoder_pick(wsosd_device device, wsosd_codec codec, int probe)
{
    static const char *gpu[3][5] = {
        {"h264_nvenc", "h264_qsv", "h264_amf", "h264_mf", NULL},
        {"hevc_nvenc", "hevc_qsv", "hevc_amf", NULL, NULL},
        {"av1_nvenc", "av1_qsv", "av1_amf", NULL, NULL},
    };
    static const char *cpu[3][2] = {{"libx264", NULL}, {"libx265", NULL}, {"libsvtav1", NULL}};
    int c = codec >= WSOSD_CODEC_H264 && codec <= WSOSD_CODEC_AV1 ? (int)codec : 0;
    const char *e = NULL;
    if (device != WSOSD_DEVICE_CPU) e = try_list(gpu[c], probe);
    if (!e && device != WSOSD_DEVICE_GPU) e = try_list(cpu[c], probe);
    return e;
}

const char *wsosd_encoder_auto(int probe)
{
    const char *e = wsosd_encoder_pick(WSOSD_DEVICE_AUTO, WSOSD_CODEC_H264, probe);
    return e ? e : "mpeg4";
}
