/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Пакетна черга: зіставляє відео DVR з їхніми файлами .osd/.srt і
 * обробляє їх у N паралельних потоках. */
#include "wsosd/wsosd.h"
#include "platform.h"
#include "enc.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_WORKERS 16

struct wsosd_batch {
    wsosd_mutex *lock;
    wsosd_batch_item *items;
    int count, cap;
    wsosd_thread *workers[MAX_WORKERS];
    int n_workers;
    int active;
    volatile int cancel;
    wsosd_settings settings;
    char font[1024];
    wsosd_mutex *enc_lock;   /* вибір кодера «Авто» — у робочому потоці, один раз на пакет */
    int enc_pending;
};

wsosd_batch *wsosd_batch_create(void)
{
    wsosd_batch *b = (wsosd_batch *)calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->lock = wsosd_mutex_create();
    b->enc_lock = wsosd_mutex_create();
    return b;
}

static void join_workers(wsosd_batch *b)
{
    for (int i = 0; i < b->n_workers; i++) wsosd_thread_join(b->workers[i]);
    b->n_workers = 0;
}

void wsosd_batch_destroy(wsosd_batch *b)
{
    if (!b) return;
    b->cancel = 1;
    join_workers(b);
    wsosd_mutex_destroy(b->lock);
    wsosd_mutex_destroy(b->enc_lock);
    free(b->items);
    free(b);
}

/* ------------------------------------------------------------------ */
/* додавання                                                           */
/* ------------------------------------------------------------------ */

static int is_video_ext(const char *ext)
{
    return !wsosd_strcasecmp(ext, ".mp4") || !wsosd_strcasecmp(ext, ".mov") ||
           !wsosd_strcasecmp(ext, ".mkv") || !wsosd_strcasecmp(ext, ".avi") ||
           !wsosd_strcasecmp(ext, ".ts");
}

/* шукає ім'я + розширення в нижньому та верхньому регістрі */
static int find_sidecar(const char *stem, const char *ext_lower, char *out, size_t n)
{
    char up[16];
    size_t i = 0;
    for (; ext_lower[i] && i < sizeof(up) - 1; i++)
        up[i] = (ext_lower[i] >= 'a' && ext_lower[i] <= 'z') ? (char)(ext_lower[i] - 32) : ext_lower[i];
    up[i] = 0;
    snprintf(out, n, "%s%s", stem, ext_lower);
    if (wsosd_file_exists(out)) return 1;
    snprintf(out, n, "%s%s", stem, up);
    if (wsosd_file_exists(out)) return 1;
    out[0] = 0;
    return 0;
}

/* закінчується на "_<число>MB" (так ми називаємо стиснуті файли) */
static int has_size_tag(const char *stem)
{
    size_t n = strlen(stem);
    if (n < 4 || strcmp(stem + n - 2, "MB") != 0) return 0;
    size_t i = n - 2;
    int digits = 0;
    while (i > 0 && ((stem[i - 1] >= '0' && stem[i - 1] <= '9') || stem[i - 1] == '.')) { i--; digits++; }
    return digits > 0 && i > 0 && stem[i - 1] == '_';
}

static int ends_with(const char *s, const char *suffix)
{
    size_t a = strlen(s), b = strlen(suffix);
    return b && a >= b && !strcmp(s + a - b, suffix);
}

static const char *out_ext_for(const wsosd_settings *s)
{
    if (s->out_ext[0]) return s->out_ext;
    const char *enc = s->encoder;
    if (!strcmp(enc, "auto") || !enc[0]) {
        return s->mode == WSOSD_MODE_ALPHA ? "mov" : "mp4";
    }
    return wsosd_enc_default_ext(enc, s->mode == WSOSD_MODE_ALPHA);
}

/* папка результатів для файлу: задана (або поруч із ним) + підпапка за датою, якщо ввімкнено */
void wsosd_output_dir(const char *ref, const char *out_dir, const wsosd_settings *s, char *dir, size_t n)
{
    if (out_dir && *out_dir) wsosd_strlcpy(dir, out_dir, n);
    else wsosd_path_dirname(ref, dir, n);
    if (s->out_by_date) {
        /* підпапка за датою запису відео: «25.11.26» (дд.мм.рр; «/» в іменах папок неможливий) */
        time_t ft = (time_t)wsosd_file_mtime(ref);
        struct tm *lt = ft > 0 ? localtime(&ft) : NULL;
        if (lt) {
            char sub[16], base[1024];
            strftime(sub, sizeof(sub), "%d.%m.%y", lt);
            wsosd_strlcpy(base, dir, sizeof(base));
            wsosd_path_join(dir, n, base, sub);
        }
    }
}

static void make_out_path(wsosd_batch_item *it, const char *out_dir, const wsosd_settings *s)
{
    const char *ref = it->video[0] ? it->video : (it->osd[0] ? it->osd : it->srt);
    char stem[1024], dir[1024], name[1100];
    wsosd_path_strip_ext(wsosd_path_basename(ref), stem, sizeof(stem));
    wsosd_output_dir(ref, out_dir, s, dir, sizeof(dir));
    /* суфікс OSD — лише якщо OSD справді накладається; у режимі стиснення додаємо розмір */
    const char *suffix = (it->osd[0] || it->srt[0]) ? s->out_suffix : "";
    char size_tag[32] = "";
    if (s->target_kb > 0) snprintf(size_tag, sizeof(size_tag), "_%gMB", s->target_kb / 1000.0);
    if (!suffix[0] && !size_tag[0]) suffix = s->out_suffix;   /* не перезаписати джерело */
    snprintf(name, sizeof(name), "%s%s%s.%s", stem, suffix, size_tag, out_ext_for(s));
    wsosd_path_join(it->out, sizeof(it->out), dir, name);
}

/* Відео без .osd/.srt обробляємо лише в режимі стиснення (тоді це просто перекодування). */
/* відео без .osd/.srt теж є що обробляти: стиснення, лого, розмиття вшитого OSD, заставки */
static int bare_has_work(const wsosd_settings *s, const wsosd_batch_item *it)
{
    static const uint8_t none[WSOSD_CELLS];
    const uint8_t *m = it && it->mask_off ? none : (it && it->own_mask ? it->mask : s->mask);
    int blur = it && it->mask_off ? 0 : (it && it->own_mask ? it->mask_blur : s->mask_blur);
    int any_mask = 0;
    for (int i = 0; i < WSOSD_CELLS && !any_mask; i++) any_mask = m[i];
    return s->target_kb > 0 || s->n_sizes > 0 || (s->logo_enable && s->logo_path[0]) ||
           (blur && any_mask) || s->intro_path[0] || s->outro_path[0];
}

int wsosd_batch_item_has_mask(const wsosd_batch_item *it)
{
    if (!it->own_mask) return 0;
    for (int i = 0; i < WSOSD_CELLS; i++) if (it->mask[i]) return 1;
    return 0;
}

static void update_bare_state(wsosd_batch_item *it, const wsosd_settings *s)
{
    if (it->osd[0] || it->srt[0]) return;
    if (bare_has_work(s, it) && it->video[0]) {
        if (it->state == WSOSD_JOB_SKIPPED) {
            it->state = WSOSD_JOB_PENDING;
            it->message[0] = 0;
        }
    } else if (it->state == WSOSD_JOB_PENDING) {
        it->state = WSOSD_JOB_SKIPPED;
        wsosd_strlcpy(it->message, "поруч із відео немає файлу .osd чи .srt", sizeof(it->message));
    }
}

void wsosd_batch_set_output(wsosd_batch *b, const char *out_dir, const wsosd_settings *s)
{
    wsosd_mutex_lock(b->lock);
    for (int i = 0; i < b->count; i++) {
        wsosd_job_state st = b->items[i].state;
        if (st == WSOSD_JOB_PENDING || st == WSOSD_JOB_FAILED || st == WSOSD_JOB_CANCELLED ||
            st == WSOSD_JOB_SKIPPED) {
            make_out_path(&b->items[i], out_dir, s);
            update_bare_state(&b->items[i], s);
        }
    }
    wsosd_mutex_unlock(b->lock);
}

static int push_item(wsosd_batch *b, const char *video, const char *osd, const char *srt,
                     const char *out_dir, const wsosd_settings *s, int skip_if_bare)
{
    wsosd_batch_item it;
    memset(&it, 0, sizeof(it));
    wsosd_strlcpy(it.video, video, sizeof(it.video));
    wsosd_strlcpy(it.osd, osd, sizeof(it.osd));
    wsosd_strlcpy(it.srt, srt, sizeof(it.srt));
    it.checked = 1;

    make_out_path(&it, out_dir, s);

    if (!osd[0] && !srt[0]) {
        if (skip_if_bare && !bare_has_work(s, NULL)) return 0;
        it.state = WSOSD_JOB_SKIPPED;
        update_bare_state(&it, s);
        if (it.state == WSOSD_JOB_SKIPPED)
            wsosd_strlcpy(it.message, "поруч із відео немає файлу .osd чи .srt", sizeof(it.message));
    }

    wsosd_flight_info_get(it.video, it.osd, it.srt, &it.info);

    wsosd_mutex_lock(b->lock);
    /* пропускаємо дублікати */
    for (int i = 0; i < b->count; i++) {
        if (!strcmp(b->items[i].video, it.video) && !strcmp(b->items[i].osd, it.osd)) {
            wsosd_mutex_unlock(b->lock);
            return 0;
        }
    }
    if (b->count == b->cap) {
        int cap = b->cap ? b->cap * 2 : 32;
        wsosd_batch_item *n = (wsosd_batch_item *)realloc(b->items, sizeof(*n) * (size_t)cap);
        if (!n) { wsosd_mutex_unlock(b->lock); return 0; }
        b->items = n;
        b->cap = cap;
    }
    b->items[b->count++] = it;
    wsosd_mutex_unlock(b->lock);
    return 1;
}

typedef struct {
    char **names;
    int n, cap;
} name_list;

static int collect_cb(void *user, const char *name, int is_dir)
{
    name_list *l = (name_list *)user;
    if (is_dir) return 0;
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 64;
        char **nn = (char **)realloc(l->names, sizeof(char *) * (size_t)cap);
        if (!nn) return 1;
        l->names = nn;
        l->cap = cap;
    }
    size_t len = strlen(name) + 1;
    l->names[l->n] = (char *)malloc(len);
    if (l->names[l->n]) memcpy(l->names[l->n++], name, len);
    return 0;
}

static int cmp_names(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int add_file(wsosd_batch *b, const char *path, const char *out_dir, const wsosd_settings *s, int from_dir)
{
    const char *ext = wsosd_path_ext(path);
    char stem[1024], video[1024] = "", osd[1024] = "", srt[1024] = "";
    wsosd_path_strip_ext(path, stem, sizeof(stem));

    if (is_video_ext(ext)) {
        /* під час сканування папки пропускаємо наші ж результати */
        /* наші результати з OSD пропускаємо — крім режиму стиснення, де саме їх і стискають */
        if (from_dir && s->target_kb <= 0 && s->out_suffix[0] && ends_with(stem, s->out_suffix)) return 0;
        if (from_dir && has_size_tag(stem)) return 0;   /* уже стиснуті нами файли */
        wsosd_strlcpy(video, path, sizeof(video));
        find_sidecar(stem, ".osd", osd, sizeof(osd));
        find_sidecar(stem, ".srt", srt, sizeof(srt));
        return push_item(b, video, osd, srt, out_dir, s, from_dir);
    }
    if (!wsosd_strcasecmp(ext, ".osd")) {
        if (from_dir) return 0;   /* знаходиться через своє відео */
        wsosd_strlcpy(osd, path, sizeof(osd));
        static const char *vexts[] = {".mp4", ".mov", ".mkv", NULL};
        for (int i = 0; vexts[i] && !video[0]; i++) find_sidecar(stem, vexts[i], video, sizeof(video));
        find_sidecar(stem, ".srt", srt, sizeof(srt));
        return push_item(b, video, osd, srt, out_dir, s, 0);
    }
    return 0;
}

int wsosd_batch_add(wsosd_batch *b, const char *path, const char *out_dir, const wsosd_settings *s)
{
    if (!wsosd_is_dir(path)) return add_file(b, path, out_dir, s, 0);

    name_list l;
    memset(&l, 0, sizeof(l));
    wsosd_list_dir(path, collect_cb, &l);
    qsort(l.names, (size_t)l.n, sizeof(char *), cmp_names);
    int added = 0;
    for (int i = 0; i < l.n; i++) {
        char full[2048];
        wsosd_path_join(full, sizeof(full), path, l.names[i]);
        added += add_file(b, full, out_dir, s, 1);
        free(l.names[i]);
    }
    free(l.names);
    return added;
}

void wsosd_batch_remove(wsosd_batch *b, int index)
{
    wsosd_mutex_lock(b->lock);
    if (index >= 0 && index < b->count && b->items[index].state != WSOSD_JOB_RUNNING && b->active == 0) {
        memmove(&b->items[index], &b->items[index + 1], sizeof(wsosd_batch_item) * (size_t)(b->count - index - 1));
        b->count--;
    }
    wsosd_mutex_unlock(b->lock);
}

void wsosd_batch_set_mask(wsosd_batch *b, int index, const uint8_t *mask, int blur)
{
    wsosd_mutex_lock(b->lock);
    if (index >= 0 && index < b->count && b->items[index].state != WSOSD_JOB_RUNNING) {
        wsosd_batch_item *it = &b->items[index];
        it->own_mask = mask != NULL;
        if (mask) memcpy(it->mask, mask, WSOSD_CELLS);
        else memset(it->mask, 0, WSOSD_CELLS);
        it->mask_blur = mask ? blur : 0;
        it->mask_off = 0;   /* змінили комірки — отже, вони потрібні */
    }
    wsosd_mutex_unlock(b->lock);
}

void wsosd_batch_set_mask_on(wsosd_batch *b, int index, int on)
{
    wsosd_mutex_lock(b->lock);
    if (index >= 0 && index < b->count && b->items[index].state != WSOSD_JOB_RUNNING) b->items[index].mask_off = !on;
    wsosd_mutex_unlock(b->lock);
}

void wsosd_batch_set_range(wsosd_batch *b, int index, double start_s, double end_s)
{
    wsosd_mutex_lock(b->lock);
    if (index >= 0 && index < b->count && b->items[index].state != WSOSD_JOB_RUNNING) {
        b->items[index].start_s = start_s > 0 ? start_s : 0;
        b->items[index].end_s = end_s > 0 ? end_s : 0;
    }
    wsosd_mutex_unlock(b->lock);
}

void wsosd_batch_reset(wsosd_batch *b, int index)
{
    wsosd_mutex_lock(b->lock);
    if (index >= 0 && index < b->count && b->items[index].state != WSOSD_JOB_RUNNING) {
        wsosd_batch_item *it = &b->items[index];
        it->state = WSOSD_JOB_PENDING;
        it->message[0] = 0;
        it->out_full[0] = 0;
        it->n_outs = 0;
        it->seconds = 0;
        memset(&it->progress, 0, sizeof(it->progress));
    }
    wsosd_mutex_unlock(b->lock);
}

void wsosd_batch_set_state(wsosd_batch *b, int index, wsosd_job_state state, const char *message)
{
    wsosd_mutex_lock(b->lock);
    if (index >= 0 && index < b->count && b->items[index].state != WSOSD_JOB_RUNNING) {
        b->items[index].state = state;
        wsosd_strlcpy(b->items[index].message, message ? message : "", sizeof(b->items[index].message));
    }
    wsosd_mutex_unlock(b->lock);
}

void wsosd_batch_set_checked(wsosd_batch *b, int index, int checked)
{
    wsosd_mutex_lock(b->lock);
    if (index >= 0 && index < b->count) b->items[index].checked = checked != 0;
    wsosd_mutex_unlock(b->lock);
}

static void src_stem(const wsosd_batch_item *it, char *out, size_t n)
{
    const char *ref = it->video[0] ? it->video : (it->osd[0] ? it->osd : it->srt);
    wsosd_path_strip_ext(wsosd_path_basename(ref), out, n);
}

void wsosd_batch_set_paths(wsosd_batch *b, int index, const char *video, const char *osd, const char *srt)
{
    wsosd_mutex_lock(b->lock);
    if (index >= 0 && index < b->count && b->items[index].state != WSOSD_JOB_RUNNING) {
        wsosd_batch_item *it = &b->items[index];
        char old_stem[1024], new_stem[1024], dir[1024], name[2048];
        src_stem(it, old_stem, sizeof(old_stem));
        if (video) wsosd_strlcpy(it->video, video, sizeof(it->video));
        if (osd) wsosd_strlcpy(it->osd, osd, sizeof(it->osd));
        if (srt) wsosd_strlcpy(it->srt, srt, sizeof(it->srt));
        src_stem(it, new_stem, sizeof(new_stem));
        /* ім'я результату: та сама папка й суфікси, нова основа імені */
        const char *base = wsosd_path_basename(it->out);
        size_t ol = strlen(old_stem);
        if (it->state != WSOSD_JOB_DONE && !strncmp(base, old_stem, ol)) {
            wsosd_path_dirname(it->out, dir, sizeof(dir));
            snprintf(name, sizeof(name), "%s%s", new_stem, base + ol);
            wsosd_path_join(it->out, sizeof(it->out), dir, name);
        }
    }
    wsosd_mutex_unlock(b->lock);
}

void wsosd_batch_clear_finished(wsosd_batch *b)
{
    wsosd_mutex_lock(b->lock);
    if (b->active == 0) {
        int j = 0;
        for (int i = 0; i < b->count; i++) {
            wsosd_job_state st = b->items[i].state;
            if (st == WSOSD_JOB_DONE || st == WSOSD_JOB_SKIPPED) continue;
            b->items[j++] = b->items[i];
        }
        b->count = j;
    }
    wsosd_mutex_unlock(b->lock);
}

int wsosd_batch_count(wsosd_batch *b)
{
    wsosd_mutex_lock(b->lock);
    int n = b->count;
    wsosd_mutex_unlock(b->lock);
    return n;
}

int wsosd_batch_get(wsosd_batch *b, int index, wsosd_batch_item *out)
{
    int ok = 0;
    wsosd_mutex_lock(b->lock);
    if (index >= 0 && index < b->count) {
        *out = b->items[index];
        ok = 1;
    }
    wsosd_mutex_unlock(b->lock);
    return ok;
}

/* ------------------------------------------------------------------ */
/* робочі потоки                                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    wsosd_batch *b;
    char video[1024];
    int pass, passes;       /* для «зберегти й повний розмір»: два проходи */
} progress_ctx;

static void on_progress(void *user, const wsosd_progress *p)
{
    progress_ctx *c = (progress_ctx *)user;
    wsosd_mutex_lock(c->b->lock);
    for (int i = 0; i < c->b->count; i++) {
        if (c->b->items[i].state == WSOSD_JOB_RUNNING && !strcmp(c->b->items[i].video, c->video)) {
            c->b->items[i].progress = *p;
            if (c->passes > 1) c->b->items[i].progress.progress = (c->pass + p->progress) / c->passes;
            break;
        }
    }
    wsosd_mutex_unlock(c->b->lock);
}

/* "D:\\x\\A_osd.mp4" + 25000 -> "D:\\x\\A_osd_25MB.mp4"; 0 — без мітки */
static void tag_path(const char *full, int kb, char *dst, size_t n)
{
    wsosd_strlcpy(dst, full, n);
    if (kb <= 0) return;
    char *dot = strrchr(dst, '.');
    char *sl = strrchr(dst, '\\');
    if (!dot || (sl && dot < sl)) dot = dst + strlen(dst);
    char ext[64], tag[32];
    wsosd_strlcpy(ext, dot, sizeof(ext));
    snprintf(tag, sizeof(tag), "_%gMB", kb / 1000.0);
    *dot = 0;
    size_t l = strlen(dst);
    snprintf(dst + l, n - l, "%s%s", tag, ext);
}

/* "D:\\x\\A_osd_10MB.mp4" -> "D:\\x\\A_osd.mp4" (прибирає мітку розміру) */
static void full_path_for(const char *out, char *dst, size_t n)
{
    wsosd_strlcpy(dst, out, n);
    char *dot = strrchr(dst, '.');
    if (!dot || dot - dst < 4 || strncmp(dot - 2, "MB", 2)) return;
    char *p = dot - 2;
    while (p > dst && ((p[-1] >= '0' && p[-1] <= '9') || p[-1] == '.')) p--;
    if (p > dst && p[-1] == '_' && p < dot - 2) memmove(p - 1, dot, strlen(dot) + 1);
}

static void worker(void *arg)
{
    wsosd_batch *b = (wsosd_batch *)arg;
    wsosd_mutex_lock(b->enc_lock);   /* інші потоки чекають тут, доки перший вибере кодер */
    if (b->enc_pending) {
        /* NULL — такого кодера немає; тоді лишаємо "auto", і кожне завдання
           отримає зрозуміле повідомлення про помилку від рендера */
        const char *e = wsosd_encoder_pick(b->settings.device, b->settings.codec, 1);
        if (e) wsosd_strlcpy(b->settings.encoder, e, sizeof(b->settings.encoder));
        b->enc_pending = 0;
    }
    wsosd_mutex_unlock(b->enc_lock);
    for (;;) {
        if (b->cancel) break;
        wsosd_batch_item it;
        int idx = -1;
        wsosd_mutex_lock(b->lock);
        for (int i = 0; i < b->count; i++) {
            if (b->items[i].state == WSOSD_JOB_PENDING && b->items[i].checked) {
                idx = i;
                b->items[i].state = WSOSD_JOB_RUNNING;
                memset(&b->items[i].progress, 0, sizeof(b->items[i].progress));
                b->items[i].message[0] = 0;
                it = b->items[i];
                break;
            }
        }
        wsosd_mutex_unlock(b->lock);
        if (idx < 0) break;

        char outdir[1024];
        wsosd_path_dirname(it.out, outdir, sizeof(outdir));
        wsosd_mkdir_p(outdir);

        progress_ctx pc;
        pc.b = b;
        wsosd_strlcpy(pc.video, it.video, sizeof(pc.video));
        wsosd_job job;
        memset(&job, 0, sizeof(job));
        job.video_path = it.video[0] ? it.video : NULL;
        job.osd_path = it.osd[0] ? it.osd : NULL;
        job.srt_path = it.srt[0] ? it.srt : NULL;
        job.font_path = b->font;
        job.out_path = it.out;
        /* приховані комірки — свої для кожного файлу */
        wsosd_settings is = b->settings;
        if (it.own_mask) {
            if (it.mask_off) memset(is.mask, 0, WSOSD_CELLS);   /* «око» закрите — без маски */
            else memcpy(is.mask, it.mask, WSOSD_CELLS);
            is.mask_blur = it.mask_off ? 0 : it.mask_blur;
        } else if (it.mask_off) {   /* спільні комірки, але для цього файлу «око» закрите */
            memset(is.mask, 0, WSOSD_CELLS);
            is.mask_blur = 0;
        }
        job.settings = &is;
        job.progress = on_progress;
        job.user = &pc;
        job.cancel = &b->cancel;
        job.start_seconds = it.start_s;
        job.max_seconds = it.end_s;

        char err[512];
        err[0] = 0;
        double t0 = wsosd_time_now();
        int rc = 0;
        const wsosd_settings *bs = &is;
        int has_osd = it.osd[0] || it.srt[0];
        /* заставки на початку / в кінці: лише для відео з OSD поверх кадру */
        int extras = bs->mode == WSOSD_MODE_OVERLAY && it.video[0] && (bs->intro_path[0] || bs->outro_path[0]);

        /* які файли робимо: розміри в кБ, 0 — повний розмір (без обмеження) */
        int targets[WSOSD_MAX_SIZES + 1], nt = 0;
        if (bs->n_sizes > 0) {
            for (int k = 0; k < bs->n_sizes && nt < WSOSD_MAX_SIZES; k++) targets[nt++] = bs->sizes_kb[k];
        } else {
            targets[nt++] = bs->target_kb;
            if (bs->target_kb > 0 && bs->keep_full) targets[nt++] = 0;
        }
        /* для готового відео без OSD «повний розмір» — це саме джерело, його не робимо */
        if (!has_osd && !extras && nt > 1)
            for (int k = 0; k < nt; k++)
                if (targets[k] == 0) { targets[k] = targets[--nt]; k--; }
        if (nt == 0) targets[nt++] = 0;

        char base[1024], outs[WSOSD_MAX_SIZES][1024];
        full_path_for(it.out, base, sizeof(base));   /* ім'я без мітки розміру */
        for (int k = 0; k < nt; k++) {
            if (targets[k] == bs->target_kb) wsosd_strlcpy(outs[k], it.out, sizeof(outs[k]));
            else tag_path(base, targets[k], outs[k], sizeof(outs[k]));
        }

        /* параметри для повного розміру: без обмеження розміру й частоти */
        wsosd_settings fs = *bs;
        fs.target_kb = 0;
        fs.max_fps = 0;
        if (!strcmp(fs.encoder, "auto")) {
            const char *e = wsosd_encoder_pick(fs.device, fs.codec, 1);
            if (e) wsosd_strlcpy(fs.encoder, e, sizeof(fs.encoder));
        }

        pc.pass = 0;
        pc.passes = nt + (extras ? 1 : 0);
        char tmp[1100] = "";
        const char *parts[3];
        int np = 0, main_idx = 0;
        if (extras) {
            const char *missing = NULL;
            if (bs->intro_path[0] && wsosd_file_size(bs->intro_path) < 0) missing = bs->intro_path;
            if (bs->outro_path[0] && wsosd_file_size(bs->outro_path) < 0) missing = bs->outro_path;
            if (missing) {
                snprintf(err, sizeof(err), "не знайдено заставку '%s'", missing);
                rc = -1;
            } else {
                /* основне відео з OSD — один раз у проміжний файл високої якості,
                   далі склейка із заставками для кожного розміру */
                snprintf(tmp, sizeof(tmp), "%s.part.mkv", it.out);
                wsosd_settings ms = fs;
                ms.rate_mode = WSOSD_RATE_QUALITY;
                if (ms.quality > 18 || ms.quality <= 0) ms.quality = 18;
                if (ms.encoder[0] == 0 || !strcmp(ms.encoder, "auto")) wsosd_strlcpy(ms.encoder, "libx264", sizeof(ms.encoder));
                wsosd_job mj = job;
                mj.settings = &ms;
                mj.out_path = tmp;
                rc = wsosd_render(&mj, err, sizeof(err));
                pc.pass = 1;
                if (bs->intro_path[0]) parts[np++] = bs->intro_path;
                main_idx = np;
                parts[np++] = tmp;
                if (bs->outro_path[0]) parts[np++] = bs->outro_path;
            }
        }
        for (int k = 0; rc == 0 && k < nt; k++) {
            wsosd_settings ts = targets[k] > 0 ? *bs : fs;
            ts.target_kb = targets[k];
            ts.n_sizes = 0;
            if (extras) {
                if (wsosd_join(parts, np, main_idx, outs[k], &ts, on_progress, &pc, &b->cancel, err, sizeof(err)) != 0)
                    rc = b->cancel ? 1 : -1;
            } else {
                wsosd_job tj = job;
                tj.settings = &ts;
                tj.out_path = outs[k];
                rc = wsosd_render(&tj, err, sizeof(err));
            }
            pc.pass++;
        }
        if (tmp[0]) wsosd_remove(tmp);
        double dt = wsosd_time_now() - t0;

        wsosd_mutex_lock(b->lock);
        for (int i = 0; i < b->count; i++) {
            wsosd_batch_item *x = &b->items[i];
            if (x->state == WSOSD_JOB_RUNNING && !strcmp(x->video, it.video) && !strcmp(x->out, it.out)) {
                x->state = rc == 0 ? WSOSD_JOB_DONE : (rc == 1 ? WSOSD_JOB_CANCELLED : WSOSD_JOB_FAILED);
                x->seconds = dt;
                if (rc == 0) x->progress.progress = 1.0;
                if (rc == 0) x->checked = 0;   /* готово — позначку знімаємо */
                x->n_outs = rc == 0 ? nt : 0;
                for (int k = 0; k < x->n_outs; k++) wsosd_strlcpy(x->outs[k], outs[k], sizeof(x->outs[k]));
                x->out_full[0] = 0;
                for (int k = 0; k < x->n_outs; k++)
                    if (targets[k] == 0 && targets[0] != 0) wsosd_strlcpy(x->out_full, outs[k], sizeof(x->out_full));
                wsosd_strlcpy(x->message, rc == 0 ? "" : err, sizeof(x->message));
                break;
            }
        }
        wsosd_mutex_unlock(b->lock);
    }
    wsosd_mutex_lock(b->lock);
    b->active--;
    wsosd_mutex_unlock(b->lock);
}

int wsosd_batch_start(wsosd_batch *b, const wsosd_settings *s, const char *font_path, int parallel)
{
    if (wsosd_batch_running(b)) return -1;
    join_workers(b);
    b->cancel = 0;
    b->settings = *s;
    wsosd_strlcpy(b->font, font_path ? font_path : "", sizeof(b->font));
    /* апаратні кодери перевіряємо один раз — але вже в робочому потоці: перевірка (відкриття
       пробних сесій NVENC/QSV/AMF/MF) може тривати секунди, а інтерфейс не має при цьому зависати */
    b->enc_pending = !strcmp(b->settings.encoder, "auto") && b->settings.mode != WSOSD_MODE_ALPHA &&
                     b->settings.target_kb <= 0;   /* для стиснення під розмір кодер вибирає рендер */

    /* скасовані й невдалі завдання пробуємо ще раз */
    wsosd_mutex_lock(b->lock);
    for (int i = 0; i < b->count; i++)
        if (b->items[i].state == WSOSD_JOB_CANCELLED || b->items[i].state == WSOSD_JOB_FAILED)
            b->items[i].state = WSOSD_JOB_PENDING;
    wsosd_mutex_unlock(b->lock);

    if (parallel < 1) parallel = 1;
    if (parallel > MAX_WORKERS) parallel = MAX_WORKERS;
    b->active = parallel;
    for (int i = 0; i < parallel; i++) {
        b->workers[i] = wsosd_thread_start(worker, b);
        if (!b->workers[i]) {
            wsosd_mutex_lock(b->lock);
            b->active -= parallel - i;
            wsosd_mutex_unlock(b->lock);
            break;
        }
        b->n_workers++;
    }
    return 0;
}

void wsosd_batch_cancel(wsosd_batch *b)
{
    b->cancel = 1;
}

int wsosd_batch_running(wsosd_batch *b)
{
    wsosd_mutex_lock(b->lock);
    int a = b->active;
    wsosd_mutex_unlock(b->lock);
    return a > 0;
}

void wsosd_batch_wait(wsosd_batch *b)
{
    join_workers(b);
}

void wsosd_log_quiet(int quiet)
{
    av_log_set_level(quiet ? AV_LOG_ERROR : AV_LOG_INFO);
    /* SVT-AV1 пише повідомлення своїм каналом, яким керує змінна середовища */
    wsosd_set_env("SVT_LOG", quiet ? "1" : "3");
}
