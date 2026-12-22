/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* wsosd — консольна програма. */
#include "wsosd/wsosd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#  include <shellapi.h>
static void sleep_ms(int ms) { Sleep((DWORD)ms); }

static void usage(void)
{
    printf(
        WSOSD_APP_NAME " (wsosd) " WSOSD_VERSION_STRING " — накладання OSD для Walksnail Avatar HD\n"
        "автор: " WSOSD_AUTHOR "\n\n"
        "використання: wsosd [параметри] <відео|.osd|папка>...\n\n"
        "Вхід / вихід\n"
        "  -f, --font ШЛЯХ          PNG-шрифт або папка зі шрифтами (розмір добирається сам);\n"
        "                           вбудовані: auto (за типом ПК з .osd, типово), betaflight, inav,\n"
        "                           ardupilot, kiss\n"
        "  -o, --out-dir ПАПКА      папка для результатів (типово: поруч із кожним відео)\n"
        "      --output ФАЙЛ        точне ім'я вихідного файлу (лише для одного входу)\n"
        "      --suffix ТЕКСТ       суфікс імені результату (типово: _osd)\n"
        "      --ext РОЗШ           контейнер: mp4, mov, mkv, webm\n"
        "  -j, --jobs N             скільки відео обробляти паралельно (типово 1)\n"
        "      --start ЧАС          обробляти з цього моменту (секунди або хв:сс, напр. 1:15)\n"
        "      --end ЧАС            обробляти до цього моменту\n\n"
        "Кодування\n"
        "      --device ПРИСТРІЙ    auto (типово: відеокарта, якщо є) | gpu (відеокарта) | cpu (процесор)\n"
        "      --codec КОДЕК        h264 (типово) | hevc | av1\n"
        "  -e, --encoder НАЗВА      конкретний кодер зі списку --list-encoders (замість --device/--codec)\n"
        "      --list-encoders      показати кодери, що працюють на цьому ПК\n"
        "  -q, --quality N          постійна якість (CRF/CQ), менше = краще (типово 22)\n"
        "  -b, --bitrate КБІТ/С     цільовий бітрейт замість постійної якості\n"
        "      --preset НАЗВА       пресет кодера (наприклад fast, p5, 8)\n"
        "      --height ВИСОТА      змінити роздільність, напр. 720 або 1440 (OSD лишається чітким)\n"
        "      --no-hwdec           вимкнути апаратне декодування\n"
        "      --no-audio           не копіювати звук\n"
        "      --mode РЕЖИМ         overlay (типово, OSD на відео) | alpha (прозорий фон) | chroma (хромакей)\n"
        "      --chroma RRGGBB      колір фону для режиму chroma (типово 00FF00)\n"
        "      --fps N              частота кадрів для «лише OSD» без відео\n\n"
        "Стиснення для надсилання\n"
        "      --size МБ            вмістити результат у стільки мегабайт (1 МБ = 1 000 000 байт);\n"
        "                           кілька через кому, full — повний розмір: --size 10,25,full;\n"
        "                           бітрейт, роздільність і частота кадрів добираються самі,\n"
        "                           працює і для вже готових відео без .osd\n"
        "      --max-fps N          не більше N кадр/с (напр. 30)\n"
        "      --keep-full          разом зі стиснутим зберегти й файл повного розміру\n"
        "      --by-date            складати результати в підпапки за датою запису (дд.мм.рр)\n\n"
        "Лого та заставки:\n"
        "      --logo ФАЙЛ          лого поверх відео: PNG, JPG, GIF (і анімований), PSD, SVG\n"
        "      --logo-opacity N     непрозорість лого, %% (типово 100)\n"
        "      --logo-size N        висота лого, %% від висоти кадру (типово 12)\n"
        "      --logo-pos ПОЗ       tl, tr, bl, br, center (типово tr — праворуч угорі)\n"
        "      --logo-blend РЕЖИМ   normal, multiply, screen, overlay, difference, invert,\n"
        "                           lighten, darken, add (типово normal)\n"
        "      --srt-align ВИР      рядок SRT: left, center, right (X — лівий край, середина, правий край)\n"
        "      --intro ВІДЕО        вставити це відео на початку (усе склеїться в один файл)\n"
        "      --info ФАЙЛ          показати метадані відео (контейнер, потоки, теги)\n"
        "      --transition ВИД     перехід між заставками й відео: none, dissolve (наплив),\n"
        "                           black (через чорний), white (через білий)\n"
        "      --transition-in ВИД  лише після заставки на початку\n"
        "      --transition-out ВИД лише перед заставкою в кінці\n"
        "      --transition-time С  тривалість переходу, с (типово 0.5)\n"
        "      --outro ВІДЕО        вставити це відео в кінці\n\n"
        "OSD\n"
        "      --no-osd             не малювати дані з .osd\n"
        "      --osd-offset X,Y     зсунути OSD на X,Y пікселів\n"
        "      --osd-scale F        множник розміру символів (типово 1.0)\n"
        "      --osd-delay МС       зсув OSD у часі (додатне = пізніше)\n"
        "      --osd-speed F        множник часу OSD (виправлення дрейфу)\n"
        "      --mask R:C[,R:C..]   сховати комірки сітки (рядок 0-19, стовпець 0-52)\n"
        "      --mask-blur          ще й розмити відео в цих комірках (відео з уже вшитим OSD)\n\n"
        "Телеметрія SRT\n"
        "      --srt                малювати дані з .srt (сигнал, батарея, затримка...)\n"
        "      --srt-fields СПИСОК  time,sbat,gbat,signal,latency,bitrate,distance\n"
        "      --srt-pos X,Y        позиція у відсотках (типово 2,95)\n"
        "      --srt-scale F        розмір відносно символів OSD (типово 0.6)\n\n"
        "Інше\n"
        "      --config ФАЙЛ        завантажити налаштування з файлу\n"
        "      --save-config ФАЙЛ   зберегти поточні налаштування у файл і вийти\n"
        "      --info ФАЙЛ          показати інформацію про файл .osd/.srt\n"
        "      --bench ВІДЕО        виміряти декодування і кожен доступний кодер на цьому ПК\n"
        "      --bench-seconds N    скільки секунд відео брати для заміру (типово 20)\n"
        "  -v, --verbose            показувати повідомлення FFmpeg\n"
        "  -h, --help               ця довідка\n");
}

/* Друкує рядок UTF-8 і доповнює пробілами до width символів (не байтів):
 * printf("%-20s") рахує байти, а кирилична літера займає два. */
static void print_pad(const char *s, int width)
{
    int chars = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++)
        if ((*p & 0xC0) != 0x80) chars++;
    fputs(s, stdout);
    for (; chars < width; chars++) fputc(' ', stdout);
}

/* "75", "75.5", "1:15", "1:15.5", "0:01:15" -> секунди; -1 при помилці */
static double parse_time(const char *s)
{
    double t = 0, part = 0;
    int parts = 0;
    char *end;
    const char *p = s;
    for (;;) {
        part = strtod(p, &end);
        if (end == p) return -1;
        t = t * 60.0 + part;
        parts++;
        if (*end == ':' && parts < 3) p = end + 1;
        else break;
    }
    return *end == 0 && t >= 0 ? t : -1;
}

static unsigned parse_fields(const char *s)
{
    static const struct { const char *n; unsigned v; } map[] = {
        {"time", WSOSD_SRT_TIME}, {"sbat", WSOSD_SRT_SBAT}, {"gbat", WSOSD_SRT_GBAT},
        {"signal", WSOSD_SRT_SIGNAL}, {"latency", WSOSD_SRT_LATENCY},
        {"bitrate", WSOSD_SRT_BITRATE}, {"distance", WSOSD_SRT_DISTANCE}, {"all", WSOSD_SRT_ALL}};
    unsigned f = 0;
    char buf[256];
    snprintf(buf, sizeof(buf), "%s", s);
    for (char *tok = strtok(buf, ","); tok; tok = strtok(NULL, ","))
        for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
            if (!strcmp(tok, map[i].n)) f |= map[i].v;
    return f;
}

static int print_info(const char *path)
{
    char err[512];
    const char *ext = strrchr(path, '.');
    if (ext && (!strcmp(ext, ".srt") || !strcmp(ext, ".SRT"))) {
        wsosd_srt_file srt;
        if (wsosd_srt_load(path, &srt, err, sizeof(err)) != 0) { fprintf(stderr, "%s\n", err); return 1; }
        printf("SRT: %zu записів, %.1f с\n", srt.count, srt.entries[srt.count - 1].end_s);
        char text[256];
        wsosd_srt_format(&srt.entries[0], WSOSD_SRT_ALL, text, sizeof(text));
        printf("перший запис: %s\n", text);
        wsosd_srt_free(&srt);
        return 0;
    }
    wsosd_osd_file osd;
    if (wsosd_osd_load(path, &osd, err, sizeof(err)) != 0) { fprintf(stderr, "%s\n", err); return 1; }
    printf("OSD: %s (%s), %u кадрів, %.1f с, ~%.1f Гц\n", wsosd_fc_name(osd.fc), osd.fc_tag,
           osd.frame_count, osd.duration_ms / 1000.0,
           osd.frame_count > 1 ? osd.frame_count * 1000.0 / osd.duration_ms : 0.0);
    /* середній кадр у вигляді тексту */
    const wsosd_osd_frame *f = &osd.frames[osd.frame_count / 2];
    for (int r = 0; r < WSOSD_GRID_H; r++) {
        char line[WSOSD_GRID_W + 1];
        for (int c = 0; c < WSOSD_GRID_W; c++) {
            uint16_t g = f->cells[r * WSOSD_GRID_W + c];
            line[c] = g == 0 ? '.' : (g >= 32 && g < 127 ? (char)g : '#');
        }
        line[WSOSD_GRID_W] = 0;
        printf("%2d %s\n", r, line);
    }
    wsosd_osd_free(&osd);
    return 0;
}

static void bench_progress(void *user, const wsosd_progress *p)
{
    *(wsosd_progress *)user = *p;
}

static int run_bench(const char *video, const char *font, const wsosd_settings *base, double secs)
{
    char err[512], hw[96];
    double fps;
    printf("Замір швидкості wsosd: %s (перші %.0f с)\n\n", video, secs);

    if (wsosd_bench_decode(video, 0, secs, &fps, hw, sizeof(hw), err, sizeof(err)) != 0) {
        fprintf(stderr, "помилка: %s\n", err);
        return 1;
    }
    printf("декодування  ");
    print_pad("CPU", 40);
    printf("%7.1f кадр/с\n", fps);
    printf("декодування  ");
    if (wsosd_bench_decode(video, 1, secs, &fps, hw, sizeof(hw), err, sizeof(err)) == 0 && strncmp(hw, "cpu", 3)) {
        print_pad(hw, 40);
        printf("%7.1f кадр/с\n", fps);
    } else {
        char why[160];
        snprintf(why, sizeof(why), "GPU: %s", strncmp(hw, "cpu (", 5) == 0 ? hw + 5 : "недоступне)");
        size_t l = strlen(why);
        if (l && why[l - 1] == ')') why[l - 1] = 0;
        print_pad(why, 40);
        printf("%7s\n", "—");
    }

    /* відповідні .osd/.srt поруч із відео */
    wsosd_settings s = *base;
    wsosd_batch *b = wsosd_batch_create();
    wsosd_batch_add(b, video, NULL, &s);
    wsosd_batch_item it;
    memset(&it, 0, sizeof(it));
    wsosd_batch_get(b, 0, &it);
    wsosd_batch_destroy(b);
    int with_osd = font && it.osd[0];
    if (!with_osd) s.osd_enable = 0;
    if (!font) s.srt_enable = 0;
    printf("\nМалювання OSD: %s\n\n", with_osd ? "увімкнено" : "вимкнено (поруч із відео немає файлу .osd)");

    wsosd_encoder_info list[64];
    int n = wsosd_encoders_list(list, 64, 1);
    print_pad("кодер", 20);
    print_pad("  кадр/с", 9);
    print_pad("  швидк.", 9);
    print_pad("   межа", 15);
    printf("зайнятість: декод. / OSD / кодув.\n");
    const char *best = NULL;
    double best_fps = 0;
    for (int i = 0; i < n; i++) {
        const char *e = list[i].name;
        /* кодеки без втрат, лише з альфою або дуже повільні тут нецікаві */
        if (!strcmp(e, "ffv1") || !strcmp(e, "qtrle") || !strcmp(e, "prores_ks") || !strcmp(e, "libvpx-vp9"))
            continue;
        snprintf(s.encoder, sizeof(s.encoder), "%s", e);
        s.preset[0] = 0;
        wsosd_job job;
        memset(&job, 0, sizeof(job));
        job.video_path = video;
        job.osd_path = with_osd ? it.osd : NULL;
        job.srt_path = it.srt[0] ? it.srt : NULL;
        job.font_path = font;
        job.out_path = WSOSD_NULL_OUTPUT;
        job.settings = &s;
        job.max_seconds = secs;
        wsosd_progress last;
        memset(&last, 0, sizeof(last));
        job.progress = bench_progress;
        job.user = &last;
        print_pad(e, 20);
        fflush(stdout);
        if (wsosd_render(&job, err, sizeof(err)) != 0) {
            printf("помилка: %s\n", err);
            continue;
        }
        double el = last.elapsed > 0 ? last.elapsed : 1;
        double bd = last.busy_decode / el, bo = last.busy_overlay / el, be = last.busy_encode / el;
        const char *lim = be >= bd && be >= bo ? "кодування" : (bd >= bo ? "декодування" : "OSD");
        printf("%8.1f %7.2fx   ", last.fps, last.speed);
        print_pad(lim, 13);
        printf("%3.0f%% / %3.0f%% / %3.0f%%\n", bd * 100, bo * 100, be * 100);
        if (last.fps > best_fps) { best_fps = last.fps; best = e; }
    }
    if (best) printf("\nнайшвидший: %s (%.1f кадр/с)\n", best, best_fps);
    printf("зайнятість = частка часу, коли етап реально працював; етап близько 100%% і є вузьким місцем.\n");
    return 0;
}

static const char *state_name(wsosd_job_state s)
{
    switch (s) {
    case WSOSD_JOB_PENDING:   return "очікує";
    case WSOSD_JOB_RUNNING:   return "рендер";
    case WSOSD_JOB_DONE:      return "готово";
    case WSOSD_JOB_FAILED:    return "ПОМИЛКА";
    case WSOSD_JOB_CANCELLED: return "скасовано";
    case WSOSD_JOB_SKIPPED:   return "пропущено";
    }
    return "?";
}

static const char *base(const char *p)
{
    const char *b = p;
    for (; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
    return b;
}

/* опис того, що кодується: "1280x720, 30 кадр/с, 2400 кбіт/с" */
static void describe_output(const wsosd_progress *p, char *buf, size_t n)
{
    if (!p->out_h) { buf[0] = 0; return; }
    int k = snprintf(buf, n, "%dx%d, %.0f кадр/с", p->out_w, p->out_h, p->out_fps);
    if (p->video_kbps > 0 && k > 0 && (size_t)k < n)
        snprintf(buf + k, n - (size_t)k, ", відео %d кбіт/с", p->video_kbps);
}

static void cli_progress(void *user, const wsosd_progress *p)
{
    wsosd_progress *last = (wsosd_progress *)user;
    char desc[96];
    describe_output(p, desc, sizeof(desc));
    printf("\r%5.1f%%  %6.1f кадр/с  %5.2fx  %s%s   ", p->progress * 100.0, p->fps, p->speed, desc,
           p->attempt > 1 ? "  (повтор: файл перевищив розмір)" : "");
    fflush(stdout);
    if (last) *last = *p;
}

static const char **g_inputs;

static int real_main(int argc, char **argv)
{
    wsosd_settings s;
    wsosd_settings_default(&s);
    const char *font = NULL, *out_dir = NULL, *output = NULL, *save_cfg = NULL;
    int jobs = 1, verbose = 0;
    const char *bench_video = NULL;
    double t_start = 0, t_end = 0;
    double bench_secs = 20;
    const char **inputs = g_inputs = (const char **)calloc((size_t)argc, sizeof(char *));
    int n_inputs = 0;

#define NEXT() (i + 1 < argc ? argv[++i] : (fprintf(stderr, "немає значення для %s\n", a), exit(2), ""))
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(); return 0; }
        if (!strcmp(a, "--version")) { printf("%s %s — %s\nCopyright (C) 2025-2026 %s. License GPLv3+: GNU GPL version 3 or later <https://gnu.org/licenses/gpl.html>.\nThis is free software: you are free to change and redistribute it. There is NO WARRANTY, to the extent permitted by law.\nThird-party components: FFmpeg (GPL), stb_image (MIT), NanoSVG (zlib), OSD fonts from msp-osd (GPL-3.0).\n", WSOSD_APP_NAME, WSOSD_VERSION_STRING, WSOSD_AUTHOR, WSOSD_AUTHOR); return 0; }
        if (!strcmp(a, "--info") && i + 1 < argc) {   /* метадані файлу */
            static char info[16384];
            wsosd_media_info(argv[i + 1], info, sizeof(info));
            printf("%s\n", info);
            return 0;
        }
        else if (!strcmp(a, "-f") || !strcmp(a, "--font")) font = NEXT();
        else if (!strcmp(a, "-o") || !strcmp(a, "--out-dir")) out_dir = NEXT();
        else if (!strcmp(a, "--output")) output = NEXT();
        else if (!strcmp(a, "--suffix")) snprintf(s.out_suffix, sizeof(s.out_suffix), "%s", NEXT());
        else if (!strcmp(a, "--ext")) snprintf(s.out_ext, sizeof(s.out_ext), "%s", NEXT());
        else if (!strcmp(a, "-j") || !strcmp(a, "--jobs")) jobs = atoi(NEXT());
        else if (!strcmp(a, "-e") || !strcmp(a, "--encoder")) snprintf(s.encoder, sizeof(s.encoder), "%s", NEXT());
        else if (!strcmp(a, "--device")) {
            const char *d = NEXT();
            if (!strcmp(d, "gpu")) s.device = WSOSD_DEVICE_GPU;
            else if (!strcmp(d, "cpu")) s.device = WSOSD_DEVICE_CPU;
            else if (!strcmp(d, "auto")) s.device = WSOSD_DEVICE_AUTO;
            else { fprintf(stderr, "невідомий пристрій '%s' (auto, gpu, cpu)\n", d); return 2; }
        }
        else if (!strcmp(a, "--codec")) {
            const char *c = NEXT();
            if (!strcmp(c, "h264")) s.codec = WSOSD_CODEC_H264;
            else if (!strcmp(c, "hevc") || !strcmp(c, "h265")) s.codec = WSOSD_CODEC_HEVC;
            else if (!strcmp(c, "av1")) s.codec = WSOSD_CODEC_AV1;
            else { fprintf(stderr, "невідомий кодек '%s' (h264, hevc, av1)\n", c); return 2; }
        }
        else if (!strcmp(a, "--list-encoders")) {
            wsosd_log_quiet(1);
            wsosd_encoder_info list[64];
            int n = wsosd_encoders_list(list, 64, 1);
            print_pad("назва", 21);
            print_pad("GPU", 5);
            print_pad("альфа", 7);
            printf("опис\n");
            for (int k = 0; k < n; k++) {
                print_pad(list[k].name, 21);
                print_pad(list[k].hardware ? "так" : "", 5);
                print_pad(list[k].alpha ? "так" : "", 7);
                printf("%s\n", list[k].label);
            }
            printf("\nauto -> %s\n", wsosd_encoder_auto(1));
            static const char *dn[3] = {"auto", "gpu", "cpu"};
            for (int c = 0; c < 3; c++) {
                printf("%s:", wsosd_codec_name((wsosd_codec)c));
                for (int d = 0; d < 3; d++) {
                    const char *e = wsosd_encoder_pick((wsosd_device)d, (wsosd_codec)c, 1);
                    printf("  %s -> %s", dn[d], e ? e : "немає");
                }
                printf("\n");
            }
            return 0;
        }
        else if (!strcmp(a, "-q") || !strcmp(a, "--quality")) { s.quality = atoi(NEXT()); s.rate_mode = WSOSD_RATE_QUALITY; }
        else if (!strcmp(a, "-b") || !strcmp(a, "--bitrate")) { s.bitrate_kbps = atoi(NEXT()); s.rate_mode = WSOSD_RATE_BITRATE; }
        else if (!strcmp(a, "--preset")) snprintf(s.preset, sizeof(s.preset), "%s", NEXT());
        else if (!strcmp(a, "--upscale") || !strcmp(a, "--height")) s.out_height = atoi(NEXT());
        else if (!strcmp(a, "--size")) {
            /* один розмір або кілька через кому; full — повний розмір: --size 10,25,full */
            char buf[128];
            snprintf(buf, sizeof(buf), "%s", NEXT());
            s.n_sizes = 0;
            s.target_kb = 0;
            for (char *t = strtok(buf, ","); t && s.n_sizes < WSOSD_MAX_SIZES; t = strtok(NULL, ",")) {
                int kb = (!strcmp(t, "full") || !strcmp(t, "0")) ? 0 : (int)(atof(t) * 1000.0 + 0.5);
                s.sizes_kb[s.n_sizes++] = kb;
                if (kb > 0 && (s.target_kb == 0 || kb < s.target_kb)) s.target_kb = kb;
            }
            if (s.n_sizes == 1) s.n_sizes = 0;   /* один розмір — звичайний режим */
        }
        else if (!strcmp(a, "--max-fps")) s.max_fps = atoi(NEXT());
        else if (!strcmp(a, "--keep-full")) s.keep_full = 1;
        else if (!strcmp(a, "--by-date")) s.out_by_date = 1;
        else if (!strcmp(a, "--logo")) { snprintf(s.logo_path, sizeof(s.logo_path), "%s", NEXT()); s.logo_enable = 1; }
        else if (!strcmp(a, "--logo-opacity")) s.logo_opacity = atoi(NEXT());
        else if (!strcmp(a, "--logo-size")) s.logo_size = atoi(NEXT());
        else if (!strcmp(a, "--logo-pos")) {
            const char *v = NEXT();
            s.logo_pos = !strcmp(v, "tl") ? WSOSD_LOGO_TL : !strcmp(v, "bl") ? WSOSD_LOGO_BL
                       : !strcmp(v, "br") ? WSOSD_LOGO_BR : !strcmp(v, "center") ? WSOSD_LOGO_CENTER : WSOSD_LOGO_TR;
        }
        else if (!strcmp(a, "--logo-blend")) {
            static const char *bm[] = {"normal", "multiply", "screen", "overlay", "difference", "invert",
                                       "lighten", "darken", "add"};
            const char *v = NEXT();
            for (int k = 0; k < (int)(sizeof(bm) / sizeof(bm[0])); k++) if (!strcmp(v, bm[k])) s.logo_blend = k;
        }
        else if (!strcmp(a, "--srt-align")) {
            const char *v = NEXT();
            s.srt_align = !strcmp(v, "center") ? WSOSD_ALIGN_CENTER : !strcmp(v, "right") ? WSOSD_ALIGN_RIGHT
                                                                                           : WSOSD_ALIGN_LEFT;
        }
        else if (!strcmp(a, "--intro")) snprintf(s.intro_path, sizeof(s.intro_path), "%s", NEXT());
        else if (!strcmp(a, "--outro")) snprintf(s.outro_path, sizeof(s.outro_path), "%s", NEXT());
        else if (!strcmp(a, "--transition") || !strcmp(a, "--transition-in") || !strcmp(a, "--transition-out")) {
            const char *v = NEXT();
            int tr = !strcmp(v, "dissolve") ? WSOSD_TRANS_DISSOLVE
                   : !strcmp(v, "black")    ? WSOSD_TRANS_BLACK
                   : !strcmp(v, "white")    ? WSOSD_TRANS_WHITE
                                            : WSOSD_TRANS_NONE;
            if (strcmp(a, "--transition-out")) s.join_transition = tr;   /* --transition — обидва */
            if (strcmp(a, "--transition-in")) s.join_transition_out = tr;
        }
        else if (!strcmp(a, "--transition-time")) s.join_transition_s = (float)atof(NEXT());
        else if (!strcmp(a, "--start") || !strcmp(a, "--end")) {
            const char *v = NEXT();
            double t = parse_time(v);
            if (t < 0) { fprintf(stderr, "неправильний час '%s' (секунди або хв:сс)\n", v); return 2; }
            if (a[2] == 's') t_start = t; else t_end = t;
        }
        else if (!strcmp(a, "--no-hwdec")) s.hw_decode = 0;
        else if (!strcmp(a, "--no-audio")) s.copy_audio = 0;
        else if (!strcmp(a, "--mode")) {
            const char *m = NEXT();
            s.mode = !strcmp(m, "alpha") ? WSOSD_MODE_ALPHA : !strcmp(m, "chroma") ? WSOSD_MODE_CHROMA : WSOSD_MODE_OVERLAY;
        }
        else if (!strcmp(a, "--chroma")) {
            unsigned v = (unsigned)strtoul(NEXT(), NULL, 16);
            s.chroma_rgb[0] = (uint8_t)(v >> 16); s.chroma_rgb[1] = (uint8_t)(v >> 8); s.chroma_rgb[2] = (uint8_t)v;
        }
        else if (!strcmp(a, "--fps")) s.alpha_fps = atoi(NEXT());
        else if (!strcmp(a, "--no-osd")) s.osd_enable = 0;
        else if (!strcmp(a, "--osd-offset")) sscanf(NEXT(), "%d,%d", &s.osd_offset_x, &s.osd_offset_y);
        else if (!strcmp(a, "--osd-scale")) s.osd_scale = (float)atof(NEXT());
        else if (!strcmp(a, "--osd-delay")) s.osd_time_offset_ms = atoi(NEXT());
        else if (!strcmp(a, "--osd-speed")) s.osd_speed = (float)atof(NEXT());
        else if (!strcmp(a, "--mask-blur")) s.mask_blur = 1;
        else if (!strcmp(a, "--mask")) {
            char buf[4096];
            snprintf(buf, sizeof(buf), "%s", NEXT());
            for (char *tok = strtok(buf, ","); tok; tok = strtok(NULL, ",")) {
                int r, c;
                if (sscanf(tok, "%d:%d", &r, &c) == 2 && r >= 0 && r < WSOSD_GRID_H && c >= 0 && c < WSOSD_GRID_W)
                    s.mask[r * WSOSD_GRID_W + c] = 1;
            }
        }
        else if (!strcmp(a, "--srt")) s.srt_enable = 1;
        else if (!strcmp(a, "--srt-fields")) { s.srt_fields = parse_fields(NEXT()); s.srt_enable = 1; }
        else if (!strcmp(a, "--srt-pos")) sscanf(NEXT(), "%f,%f", &s.srt_x, &s.srt_y);
        else if (!strcmp(a, "--srt-scale")) s.srt_scale = (float)atof(NEXT());
        else if (!strcmp(a, "--config")) {
            const char *p = NEXT();
            if (wsosd_settings_load(&s, p) != 0) { fprintf(stderr, "не вдалося прочитати налаштування '%s'\n", p); return 2; }
        }
        else if (!strcmp(a, "--save-config")) save_cfg = NEXT();
        else if (!strcmp(a, "--info")) return print_info(NEXT());
        else if (!strcmp(a, "--bench")) bench_video = NEXT();
        else if (!strcmp(a, "--bench-seconds")) bench_secs = atof(NEXT());
        else if (!strcmp(a, "-v") || !strcmp(a, "--verbose")) verbose = 1;
        else if (a[0] == '-' && a[1]) { fprintf(stderr, "невідомий параметр %s (див. --help)\n", a); return 2; }
        else inputs[n_inputs++] = a;
    }
#undef NEXT

    if (save_cfg) {
        if (wsosd_settings_save(&s, save_cfg) != 0) { fprintf(stderr, "не вдалося записати '%s'\n", save_cfg); return 1; }
        printf("налаштування збережено у %s\n", save_cfg);
        return 0;
    }
    /* шрифт: вбудований за замовчуванням, короткі назви -> builtin:… */
    static char font_buf[64];
    if (!font) font = WSOSD_FONT_AUTO;
    else if (!strcmp(font, "auto") || !strcmp(font, "betaflight") || !strcmp(font, "inav") ||
             !strcmp(font, "ardupilot") || !strcmp(font, "kiss")) {
        snprintf(font_buf, sizeof(font_buf), "builtin:%s", font);
        font = font_buf;
    }
    if (bench_video) {
        wsosd_log_quiet(!verbose);
        return run_bench(bench_video, font, &s, bench_secs);
    }
    if (!n_inputs) { usage(); return 2; }
    wsosd_log_quiet(!verbose);

    /* один явно заданий вихідний файл: рендер напряму з прогресом */
    if (output) {
        if (n_inputs != 1) { fprintf(stderr, "--output працює лише з одним вхідним файлом\n"); return 2; }
        wsosd_batch *b = wsosd_batch_create();
        wsosd_batch_add(b, inputs[0], NULL, &s);
        wsosd_batch_item it;
        if (!wsosd_batch_get(b, 0, &it)) { fprintf(stderr, "немає що обробляти для '%s'\n", inputs[0]); return 1; }
        wsosd_batch_destroy(b);
        wsosd_job job;
        memset(&job, 0, sizeof(job));
        job.video_path = it.video[0] ? it.video : NULL;
        job.osd_path = it.osd[0] ? it.osd : NULL;
        job.srt_path = it.srt[0] ? it.srt : NULL;
        job.font_path = font;
        job.out_path = output;
        job.settings = &s;
        job.start_seconds = t_start;
        job.max_seconds = t_end;
        wsosd_progress last;
        memset(&last, 0, sizeof(last));
        job.progress = cli_progress;
        job.user = &last;
        char err[512];
        int rc = wsosd_render(&job, err, sizeof(err));
        printf("\n");
        if (rc != 0) { fprintf(stderr, "помилка: %s\n", err); return 1; }
        char desc[96];
        describe_output(&last, desc, sizeof(desc));
        printf("записано %s (%.2f МБ; %s)\n", output, wsosd_file_size(output) / 1e6, desc);
        return 0;
    }

    wsosd_batch *b = wsosd_batch_create();
    for (int i = 0; i < n_inputs; i++) {
        int n = wsosd_batch_add(b, inputs[i], out_dir, &s);
        if (n == 0) fprintf(stderr, "увага: у '%s' нічого не знайдено\n", inputs[i]);
    }
    int total = wsosd_batch_count(b);
    if (t_start > 0 || t_end > 0)
        for (int i = 0; i < total; i++) wsosd_batch_set_range(b, i, t_start, t_end);
    if (!total) { wsosd_batch_destroy(b); return 1; }
    printf("відео: %d, паралельно: %d\n", total, jobs);

    wsosd_batch_start(b, &s, font, jobs);
    while (wsosd_batch_running(b)) {
        sleep_ms(500);
        char line[512];
        size_t n = 0;
        int done = 0;
        line[0] = 0;
        for (int i = 0; i < total; i++) {
            wsosd_batch_item it;
            if (!wsosd_batch_get(b, i, &it)) continue;
            if (it.state != WSOSD_JOB_PENDING && it.state != WSOSD_JOB_RUNNING) done++;
            if (it.state == WSOSD_JOB_RUNNING && n < sizeof(line) - 80)
                n += (size_t)snprintf(line + n, sizeof(line) - n, " | %s %3.0f%% %.0f кадр/с", base(it.video),
                                      it.progress.progress * 100.0, it.progress.fps);
        }
        printf("\r[%d/%d]%s   ", done, total, line);
        fflush(stdout);
    }
    wsosd_batch_wait(b);
    printf("\n");

    int failed = 0;
    for (int i = 0; i < total; i++) {
        wsosd_batch_item it;
        wsosd_batch_get(b, i, &it);
        if (it.state == WSOSD_JOB_FAILED) failed++;
        print_pad(state_name(it.state), 10);
        printf("%s", it.out);
        if (it.state == WSOSD_JOB_DONE) {
            char desc[96];
            describe_output(&it.progress, desc, sizeof(desc));
            printf("  (%.2f МБ, %.1f с; %s)", wsosd_file_size(it.out) / 1e6, it.seconds, desc);
        }
        if (it.message[0]) printf("  - %s", it.message);
        printf("\n");
        for (int k = 0; it.state == WSOSD_JOB_DONE && k < it.n_outs; k++) {
            if (!strcmp(it.outs[k], it.out)) continue;   /* основний уже надруковано */
            print_pad("", 10);
            printf("%s  (%.2f МБ)\n", it.outs[k], wsosd_file_size(it.outs[k]) / 1e6);
        }
    }
    wsosd_batch_destroy(b);
    return failed ? 1 : 0;
}

/* на Windows беремо аргументи в UTF-8 (шляхи з кирилицею тощо) */
int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    int argc;
    wchar_t **wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
    char **argv = (char **)calloc((size_t)argc + 1, sizeof(char *));
    for (int i = 0; i < argc; i++) {
        int n = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, NULL, 0, NULL, NULL);
        argv[i] = (char *)malloc((size_t)n);
        WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, argv[i], n, NULL, NULL);
    }
    LocalFree(wargv);
    int rc = real_main(argc, argv);
    free(g_inputs);
    return rc;
}
