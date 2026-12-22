/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
#include "wsosd/wsosd.h"
#include "platform.h"

#include <stdlib.h>
#include <string.h>

void wsosd_settings_default(wsosd_settings *s)
{
    memset(s, 0, sizeof(*s));
    wsosd_strlcpy(s->encoder, "auto", sizeof(s->encoder));
    s->rate_mode = WSOSD_RATE_QUALITY;
    s->quality = 22;
    s->join_transition_s = 0.5f;
    s->bitrate_kbps = 40000;
    s->hw_decode = 1;
    s->out_height = 0;
    s->copy_audio = 1;
    s->mode = WSOSD_MODE_OVERLAY;
    s->chroma_rgb[0] = 0;
    s->chroma_rgb[1] = 255;
    s->chroma_rgb[2] = 0;
    s->alpha_fps = 60;
    s->osd_enable = 1;
    s->osd_scale = 1.0f;
    s->osd_speed = 1.0f;
    /* SRT типово: час польоту, сигнал, затримка, бітрейт, відстань — рядок унизу ліворуч */
    s->srt_enable = 1;
    s->srt_fields = WSOSD_SRT_TIME | WSOSD_SRT_SIGNAL | WSOSD_SRT_LATENCY | WSOSD_SRT_BITRATE | WSOSD_SRT_DISTANCE;
    s->srt_align = WSOSD_ALIGN_LEFT;
    s->srt_x = 2.0f;
    s->srt_y = 95.0f;
    s->srt_scale = 0.6f;
    wsosd_strlcpy(s->out_suffix, "_osd", sizeof(s->out_suffix));
    s->logo_opacity = 100;
    s->logo_size = 12;
    s->logo_pos = WSOSD_LOGO_TR;
    s->logo_margin = 3;
}

int wsosd_settings_save(const wsosd_settings *s, const char *path)
{
    FILE *f = wsosd_fopen(path, "wb");
    if (!f) return -1;
    fprintf(f, "# wsosd settings\n");
    fprintf(f, "encoder=%s\n", s->encoder);
    fprintf(f, "device=%d\n", (int)s->device);
    fprintf(f, "codec=%d\n", (int)s->codec);
    fprintf(f, "rate_mode=%d\n", (int)s->rate_mode);
    fprintf(f, "quality=%d\n", s->quality);
    fprintf(f, "bitrate_kbps=%d\n", s->bitrate_kbps);
    fprintf(f, "preset=%s\n", s->preset);
    fprintf(f, "hw_decode=%d\n", s->hw_decode);
    fprintf(f, "out_height=%d\n", s->out_height);
    fprintf(f, "copy_audio=%d\n", s->copy_audio);
    fprintf(f, "mode=%d\n", (int)s->mode);
    fprintf(f, "chroma_rgb=%d,%d,%d\n", s->chroma_rgb[0], s->chroma_rgb[1], s->chroma_rgb[2]);
    fprintf(f, "alpha_fps=%d\n", s->alpha_fps);
    fprintf(f, "osd_enable=%d\n", s->osd_enable);
    fprintf(f, "osd_offset=%d,%d\n", s->osd_offset_x, s->osd_offset_y);
    fprintf(f, "osd_scale=%.4f\n", s->osd_scale);
    fprintf(f, "osd_time_offset_ms=%d\n", s->osd_time_offset_ms);
    fprintf(f, "osd_speed=%.6f\n", s->osd_speed);
    fprintf(f, "srt_enable=%d\n", s->srt_enable);
    fprintf(f, "srt_fields=%u\n", s->srt_fields);
    fprintf(f, "srt_pos=%.3f,%.3f\n", s->srt_x, s->srt_y);
    fprintf(f, "srt_scale=%.4f\n", s->srt_scale);
    fprintf(f, "srt_align=%d\n", s->srt_align);
    fprintf(f, "out_suffix=%s\n", s->out_suffix);
    fprintf(f, "out_ext=%s\n", s->out_ext);
    fprintf(f, "target_kb=%d\n", s->target_kb);
    fprintf(f, "max_fps=%d\n", s->max_fps);
    fprintf(f, "keep_full=%d\n", s->keep_full);
    fprintf(f, "out_by_date=%d\n", s->out_by_date);
    fprintf(f, "sizes=");
    for (int i = 0; i < s->n_sizes; i++) fprintf(f, "%s%d", i ? "," : "", s->sizes_kb[i]);
    fprintf(f, "\n");
    fprintf(f, "logo_enable=%d\nlogo_path=%s\nlogo_opacity=%d\nlogo_size=%d\nlogo_pos=%d\nlogo_margin=%d\nlogo_blend=%d\n",
            s->logo_enable, s->logo_path, s->logo_opacity, s->logo_size, s->logo_pos, s->logo_margin, s->logo_blend);
    fprintf(f, "intro=%s\noutro=%s\n", s->intro_path, s->outro_path);
    fprintf(f, "transition=%d\ntransition_out=%d\ntransition_s=%g\n", s->join_transition, s->join_transition_out,
            s->join_transition_s);
    fprintf(f, "mask_blur=%d\n", s->mask_blur);
    fprintf(f, "mask=");
    for (int i = 0; i < WSOSD_CELLS; i++) fputc(s->mask[i] ? '1' : '0', f);
    fputc('\n', f);
    fclose(f);
    return 0;
}

int wsosd_settings_load(wsosd_settings *s, const char *path)
{
    size_t size;
    char *data = (char *)wsosd_read_file(path, &size);
    if (!data) return -1;
    char *save = NULL;
    for (char *line = data; line && *line; line = save) {
        char *nl = strchr(line, '\n');
        save = nl ? nl + 1 : NULL;
        if (nl) *nl = 0;
        size_t l = strlen(line);
        if (l && line[l - 1] == '\r') line[l - 1] = 0;
        if (line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const char *k = line, *v = eq + 1;
        int a, b, c;
        float fx, fy;
        if (!strcmp(k, "encoder")) wsosd_strlcpy(s->encoder, v, sizeof(s->encoder));
        else if (!strcmp(k, "device")) { int d = atoi(v); s->device = (d >= 0 && d <= 2) ? (wsosd_device)d : WSOSD_DEVICE_AUTO; }
        else if (!strcmp(k, "codec")) { int c = atoi(v); s->codec = (c >= 0 && c <= 2) ? (wsosd_codec)c : WSOSD_CODEC_H264; }
        else if (!strcmp(k, "rate_mode")) s->rate_mode = atoi(v) ? WSOSD_RATE_BITRATE : WSOSD_RATE_QUALITY;
        else if (!strcmp(k, "quality")) s->quality = atoi(v);
        else if (!strcmp(k, "bitrate_kbps")) s->bitrate_kbps = atoi(v);
        else if (!strcmp(k, "preset")) wsosd_strlcpy(s->preset, v, sizeof(s->preset));
        else if (!strcmp(k, "hw_decode")) s->hw_decode = atoi(v);
        else if (!strcmp(k, "out_height")) s->out_height = atoi(v);
        else if (!strcmp(k, "copy_audio")) s->copy_audio = atoi(v);
        else if (!strcmp(k, "mode")) { int m = atoi(v); s->mode = (m >= 0 && m <= 2) ? (wsosd_mode)m : WSOSD_MODE_OVERLAY; }
        else if (!strcmp(k, "chroma_rgb") && sscanf(v, "%d,%d,%d", &a, &b, &c) == 3) {
            s->chroma_rgb[0] = (uint8_t)a; s->chroma_rgb[1] = (uint8_t)b; s->chroma_rgb[2] = (uint8_t)c;
        }
        else if (!strcmp(k, "alpha_fps")) s->alpha_fps = atoi(v);
        else if (!strcmp(k, "osd_enable")) s->osd_enable = atoi(v);
        else if (!strcmp(k, "osd_offset") && sscanf(v, "%d,%d", &a, &b) == 2) { s->osd_offset_x = a; s->osd_offset_y = b; }
        else if (!strcmp(k, "osd_scale")) s->osd_scale = (float)atof(v);
        else if (!strcmp(k, "osd_time_offset_ms")) s->osd_time_offset_ms = atoi(v);
        else if (!strcmp(k, "osd_speed")) s->osd_speed = (float)atof(v);
        else if (!strcmp(k, "srt_enable")) s->srt_enable = atoi(v);
        else if (!strcmp(k, "srt_fields")) s->srt_fields = (unsigned)strtoul(v, NULL, 10);
        else if (!strcmp(k, "srt_pos") && sscanf(v, "%f,%f", &fx, &fy) == 2) { s->srt_x = fx; s->srt_y = fy; }
        else if (!strcmp(k, "srt_scale")) s->srt_scale = (float)atof(v);
        else if (!strcmp(k, "srt_align")) s->srt_align = atoi(v);
        else if (!strcmp(k, "logo_blend")) s->logo_blend = atoi(v);
        else if (!strcmp(k, "out_suffix")) wsosd_strlcpy(s->out_suffix, v, sizeof(s->out_suffix));
        else if (!strcmp(k, "out_ext")) wsosd_strlcpy(s->out_ext, v, sizeof(s->out_ext));
        else if (!strcmp(k, "target_kb")) s->target_kb = atoi(v);
        else if (!strcmp(k, "max_fps")) s->max_fps = atoi(v);
        else if (!strcmp(k, "keep_full")) s->keep_full = atoi(v);
        else if (!strcmp(k, "out_by_date")) s->out_by_date = atoi(v);
        else if (!strcmp(k, "sizes")) {
            s->n_sizes = 0;
            for (const char *q = v; *q && s->n_sizes < 8;) {
                s->sizes_kb[s->n_sizes++] = atoi(q);
                q = strchr(q, ',');
                if (!q) break;
                q++;
            }
        }
        else if (!strcmp(k, "logo_enable")) s->logo_enable = atoi(v);
        else if (!strcmp(k, "logo_path")) wsosd_strlcpy(s->logo_path, v, sizeof(s->logo_path));
        else if (!strcmp(k, "logo_opacity")) s->logo_opacity = atoi(v);
        else if (!strcmp(k, "logo_size")) s->logo_size = atoi(v);
        else if (!strcmp(k, "logo_pos")) s->logo_pos = atoi(v);
        else if (!strcmp(k, "logo_margin")) s->logo_margin = atoi(v);
        else if (!strcmp(k, "intro")) wsosd_strlcpy(s->intro_path, v, sizeof(s->intro_path));
        else if (!strcmp(k, "outro")) wsosd_strlcpy(s->outro_path, v, sizeof(s->outro_path));
        else if (!strcmp(k, "transition")) s->join_transition = atoi(v);
        else if (!strcmp(k, "transition_out")) s->join_transition_out = atoi(v);
        else if (!strcmp(k, "transition_s")) s->join_transition_s = (float)atof(v);
        else if (!strcmp(k, "mask_blur")) s->mask_blur = atoi(v);
        else if (!strcmp(k, "mask")) {
            for (int i = 0; i < WSOSD_CELLS && v[i]; i++) s->mask[i] = v[i] == '1';
        }
    }
    free(data);
    if (s->osd_speed <= 0.0f) s->osd_speed = 1.0f;
    return 0;
}
