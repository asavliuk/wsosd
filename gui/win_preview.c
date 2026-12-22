/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Перегляд кадру: фоновий потік декодує й малює OSD, вікно лише показує
 * готове зображення і дає клацати по комірках сітки (маска). */
#include "app.h"
#include "platform.h"
#include "overlay.h"   /* wsosd_layout_compute */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    CRITICAL_SECTION cs;
    HANDLE ev, th;
    volatile LONG quit;

    /* запит (пише головний потік) */
    int req_gen;
    char video[1024], osd[1024], srt[1024], font[1024];
    double t;                 /* < 0: вибрати момент автоматично */
    int fast;                 /* лише OSD, без декодування відео */
    wsosd_settings s;

    /* результат (пише фоновий потік) */
    uint8_t *bgra;
    int w, h;
    int res_gen;
    double dur, shown_t;
    char err[256], info[256], tele[256], warn[256];

    /* стан фонового потоку */
    wsosd_preview *pv;
    wsosd_osd_file of;
    int have_osd;
    wsosd_srt_file sf;
    int have_srt;
    char cur_video[1024], cur_osd[1024], cur_srt[1024];
    uint8_t *rgba;
    size_t cap;
} pv_state;

static pv_state P;
static double g_dur;           /* тривалість поточного відео (головний потік) */
static double g_t;             /* поточний час повзунка */
static int g_playing;          /* відтворення увімкнене */
static double g_play_t0;       /* момент відео, з якого почали грати */
static LARGE_INTEGER g_play_c0, g_qpf;   /* і відповідний момент годинника */
static volatile LONG g_play_low;         /* під час відтворення — менша роздільність для швидкості */
static volatile LONG g_view_h;           /* висота вікна перегляду, пікселі */
static char g_info[256];

/* рядок телеметрії SRT у момент t (для швидкого пошуку потрібного місця) */
static void telemetry_text(const wsosd_srt_file *f, double t, char *b, size_t n)
{
    b[0] = 0;
    if (!f || !f->count) {
        snprintf(b, n, "%s", T(S_NO_TELEMETRY));
        return;
    }
    size_t lo = 0, hi = f->count;   /* останній запис зі start_s <= t */
    while (hi - lo > 1) {
        size_t mid = (lo + hi) / 2;
        if (f->entries[mid].start_s <= t) lo = mid;
        else hi = mid;
    }
    const wsosd_srt_entry *e = &f->entries[lo];
    if (!e->has_data) return;
    char d[32];
    if (e->distance_m >= 1000) snprintf(d, sizeof(d), "%.2f %s", e->distance_m / 1000.0, T(S_U_KM));
    else snprintf(d, sizeof(d), "%d %s", e->distance_m, T(S_U_M));
    snprintf(b, n, "%s %d:%02d  ·  %s %d  ·  %.1f %s  ·  %s %s  ·  %s %d %s", T(S_T_FLIGHT), e->flight_time_s / 60,
             e->flight_time_s % 60, T(S_T_SIGNAL), e->signal, e->sky_bat_v, T(S_U_V), T(S_T_DIST), d, T(S_T_LAT),
             e->latency_ms, T(S_U_MS));
}

/* ------------------------------------------------------------------ */
/* фоновий потік                                                       */
/* ------------------------------------------------------------------ */

static void close_sources(void)
{
    if (P.pv) wsosd_preview_close(P.pv);
    P.pv = NULL;
    if (P.have_osd) wsosd_osd_free(&P.of);
    if (P.have_srt) wsosd_srt_free(&P.sf);
    P.have_osd = P.have_srt = 0;
    P.cur_video[0] = P.cur_osd[0] = P.cur_srt[0] = 0;
}

static DWORD WINAPI worker(LPVOID arg)
{
    (void)arg;
    char video[1024], osd[1024], srt[1024], font[1024], err[256], info[256];
    wsosd_settings s;
    while (!P.quit) {
        WaitForSingleObject(P.ev, INFINITE);
        if (P.quit) break;
        EnterCriticalSection(&P.cs);
        int gen = P.req_gen;
        memcpy(video, P.video, sizeof(video));
        memcpy(osd, P.osd, sizeof(osd));
        memcpy(srt, P.srt, sizeof(srt));
        memcpy(font, P.font, sizeof(font));
        double t = P.t;
        int fast = P.fast;
        s = P.s;
        LeaveCriticalSection(&P.cs);
        /* під час відтворення рахуємо кадр лише до розміру вікна — так виходить плавно */
        if (g_play_low && P.pv && g_view_h >= 240) {
            int vw0, vh0;
            wsosd_preview_size(P.pv, &vw0, &vh0);
            int cur = s.out_height > 0 ? s.out_height : vh0;
            if (g_view_h < cur) s.out_height = (int)g_view_h & ~1;
        }

        err[0] = info[0] = 0;
        double dur = 0;
        if (strcmp(video, P.cur_video) || strcmp(osd, P.cur_osd) || strcmp(srt, P.cur_srt)) {
            close_sources();
            if (osd[0] && wsosd_osd_load(osd, &P.of, err, sizeof(err)) == 0) P.have_osd = 1;
            err[0] = 0;
            if (srt[0] && wsosd_srt_load(srt, &P.sf, err, sizeof(err)) == 0) P.have_srt = 1;
            err[0] = 0;
            if (video[0]) P.pv = wsosd_preview_open(video, err, sizeof(err));
            snprintf(P.cur_video, sizeof(P.cur_video), "%s", video);
            snprintf(P.cur_osd, sizeof(P.cur_osd), "%s", osd);
            snprintf(P.cur_srt, sizeof(P.cur_srt), "%s", srt);
        }
        if (P.pv) dur = wsosd_preview_duration(P.pv);
        if (dur <= 0 && P.have_osd) dur = P.of.duration_ms / 1000.0;
        if (t < 0) t = dur * 0.3;
        if (dur > 0 && t > dur) t = dur;
        char tele[256], warn[256] = "";
        telemetry_text(P.have_srt ? &P.sf : NULL, t, tele, sizeof(tele));
        if (P.have_osd || P.have_srt) {
            /* який шрифт реально візьметься (для «Авто» — за типом ПК) */
            char res[1024], fname[96] = "";
            int vh = 1080;
            if (P.pv) { int vw; wsosd_preview_size(P.pv, &vw, &vh); }
            if (s.out_height > 0) vh = s.out_height;
            if (wsosd_font_resolve_fc(font, vh / 20, P.have_osd ? P.of.symbols : WSOSD_FC_UNKNOWN, res, sizeof(res)) == 0)
                wsosd_font_describe(res, fname, sizeof(fname));
            /* вбудований шрифт не для того ПК, що записаний у .osd: символи будуть не ті */
            char want[1024];
            if (P.have_osd && wsosd_font_is_builtin(font) && strcmp(font, WSOSD_FONT_AUTO) &&
                wsosd_font_resolve_fc(WSOSD_FONT_AUTO, vh / 20, P.of.symbols, want, sizeof(want)) == 0) {
                const char *a = strchr(res + 8, ':'), *b2 = strchr(want + 8, ':');
                if (a && b2 && (a - res != b2 - want || strncmp(res, want, (size_t)(a - res)))) {
                    char wname[96];
                    wsosd_font_describe(want, wname, sizeof(wname));
                    char *sp = strchr(wname, ' ');
                    if (sp) *sp = 0;   /* лише назва, без розміру */
                    snprintf(warn, sizeof(warn), T(S_FONT_MISMATCH), wsosd_fc_name(P.of.symbols), wname);
                }
            }
            if (P.have_osd)
            {
                char fcn[64];   /* «ArduPilot (символи Betaflight)», якщо таблиця чужа */
                if (P.of.symbols != P.of.fc)
                    snprintf(fcn, sizeof(fcn), "%s (%s %s)", wsosd_fc_name(P.of.fc), T(S_SYMBOLS), wsosd_fc_name(P.of.symbols));
                else
                    snprintf(fcn, sizeof(fcn), "%s", wsosd_fc_name(P.of.fc));
                snprintf(info, sizeof(info), "%s%s, OSD %u · %s %s", warn[0] ? "⚠ " : "", fcn, P.of.frame_count,
                         T(S_FONT_USED), fname);
            }
            else
                snprintf(info, sizeof(info), "%s %s", T(S_FONT_USED), fname);
        }

        uint8_t *bgra = NULL;
        int w = 0, h = 0;
        if (P.pv) {
            int sw, sh;
            wsosd_preview_size(P.pv, &sw, &sh);
            int oh = s.out_height > 0 ? (s.out_height & ~1) : sh;
            int ow = s.out_height > 0 ? (((int)lrint((double)sw * oh / sh)) & ~1) : sw;
            size_t need = (size_t)ow * oh * 4;
            if (need > P.cap) {
                free(P.rgba);
                P.rgba = (uint8_t *)malloc(need);
                P.cap = P.rgba ? need : 0;
            }
            if (!font[0]) s.osd_enable = s.srt_enable = 0;   /* без шрифту — лише кадр */
            if (P.rgba && wsosd_preview_render_ex(P.pv, t, &s, P.have_osd ? &P.of : NULL, P.have_srt ? &P.sf : NULL,
                                                  font, fast && P.have_osd, P.rgba, &w, &h, err, sizeof(err)) == 0) {
                bgra = (uint8_t *)malloc((size_t)w * h * 4);
                if (bgra) {
                    /* RGBA -> BGRA для GDI */
                    const uint8_t *src = P.rgba;
                    for (size_t i = 0, n = (size_t)w * h; i < n; i++) {
                        bgra[i * 4 + 0] = src[i * 4 + 2];
                        bgra[i * 4 + 1] = src[i * 4 + 1];
                        bgra[i * 4 + 2] = src[i * 4 + 0];
                        bgra[i * 4 + 3] = 255;
                    }
                }
            }
        }

        EnterCriticalSection(&P.cs);
        free(P.bgra);
        P.bgra = bgra;
        P.w = w;
        P.h = h;
        P.res_gen = gen;
        P.dur = dur;
        P.shown_t = t;
        memcpy(P.err, err, sizeof(err));
        memcpy(P.info, info, sizeof(info));
        memcpy(P.tele, tele, sizeof(tele));
        memcpy(P.warn, warn, sizeof(warn));
        int newer = P.req_gen != gen;
        LeaveCriticalSection(&P.cs);
        PostMessageW(g_app.hwnd, WM_APP_PREVIEW, 0, 0);
        if (newer) SetEvent(P.ev);   /* поки малювали, прийшов новий запит */
    }
    close_sources();
    free(P.rgba);
    return 0;
}

void preview_start_thread(void)
{
    InitializeCriticalSection(&P.cs);
    P.ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    P.t = -1;
    P.th = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (P.th) SetThreadPriority(P.th, THREAD_PRIORITY_BELOW_NORMAL);
}

void preview_stop_thread(void)
{
    if (!P.th) return;
    InterlockedExchange(&P.quit, 1);
    SetEvent(P.ev);
    WaitForSingleObject(P.th, 5000);
    CloseHandle(P.th);
    CloseHandle(P.ev);
    free(P.bgra);
    DeleteCriticalSection(&P.cs);
    P.th = NULL;
}

/* ------------------------------------------------------------------ */
/* запити з головного потоку                                           */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* мініатюри для стрічки підрізки — у власному потоці                   */
/* ------------------------------------------------------------------ */

typedef struct {
    LONG gen;
    volatile int cancel;   /* вибрали інший файл — цю роботу кидаємо */
    char video[1024];
    uint8_t *rgba;
    int tw, th, n;
} thumb_job;

static volatile LONG g_thumb_gen;
static thumb_job *volatile g_thumb_cur;   /* робота, що виконується зараз */
static CRITICAL_SECTION g_thumb_cs;
static volatile LONG g_thumb_cs_init;

static DWORD WINAPI thumb_thread(LPVOID arg)
{
    thumb_job *j = (thumb_job *)arg;
    /* фоном і з нижчим пріоритетом — щоб не гальмувати ні програму, ні Windows */
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    /* коротка пауза: якщо користувач гортає список, до декодування доходить лише останній файл */
    for (int i = 0; i < 30 && !j->cancel; i++) Sleep(10);
    char err[256];
    j->n = 24;
    j->th = 54;
    if (j->cancel || wsosd_thumbs(j->video, j->n, j->th, &j->cancel, &j->rgba, &j->tw, NULL, err, sizeof(err)) != 0)
        j->rgba = NULL;
    EnterCriticalSection(&g_thumb_cs);
    if (g_thumb_cur == j) g_thumb_cur = NULL;
    LeaveCriticalSection(&g_thumb_cs);
    if (!j->cancel && j->gen == g_thumb_gen && g_app.hwnd) PostMessageW(g_app.hwnd, WM_APP_THUMBS, 0, (LPARAM)j);
    else { free(j->rgba); free(j); }
    return 0;
}

static void start_thumbs(const char *video)
{
    if (InterlockedCompareExchange(&g_thumb_cs_init, 1, 0) == 0) InitializeCriticalSection(&g_thumb_cs);
    LONG gen = InterlockedIncrement(&g_thumb_gen);
    trim_set_thumbs(NULL, 0, 0, 0);
    EnterCriticalSection(&g_thumb_cs);
    if (g_thumb_cur) g_thumb_cur->cancel = 1;   /* попередня робота зупиниться на найближчому кадрі */
    g_thumb_cur = NULL;
    LeaveCriticalSection(&g_thumb_cs);
    if (!video || !video[0]) return;
    thumb_job *j = (thumb_job *)calloc(1, sizeof(*j));
    if (!j) return;
    j->gen = gen;
    snprintf(j->video, sizeof(j->video), "%s", video);
    EnterCriticalSection(&g_thumb_cs);
    g_thumb_cur = j;
    LeaveCriticalSection(&g_thumb_cs);
    HANDLE th = CreateThread(NULL, 0, thumb_thread, j, 0, NULL);
    if (th) CloseHandle(th);
    else {
        EnterCriticalSection(&g_thumb_cs);
        g_thumb_cur = NULL;
        LeaveCriticalSection(&g_thumb_cs);
        free(j);
    }
}

void preview_on_thumbs(LPARAM lp)
{
    thumb_job *j = (thumb_job *)lp;
    if (j->gen == g_thumb_gen && j->rgba) trim_set_thumbs(j->rgba, j->tw, j->th, j->n);
    free(j->rgba);
    free(j);
}

static void send_request(int new_source)
{
    EnterCriticalSection(&P.cs);
    P.req_gen++;
    P.s = g_app.s;
    if (g_app.mask_off) {   /* у файлу комірки вимкнені («око» закрите) — перегляд без маски */
        memset(P.s.mask, 0, sizeof(P.s.mask));
        P.s.mask_blur = 0;
    }
    snprintf(P.font, sizeof(P.font), "%s", g_app.font_path);
    P.t = new_source ? -1 : g_t;
    P.fast = g_app.fast_osd;
    LeaveCriticalSection(&P.cs);
    SetEvent(P.ev);
}

void preview_select(int index)
{
    if (index != g_app.sel) preview_play(0);
    wsosd_batch_item it;
    memset(&it, 0, sizeof(it));
    if (index < 0 || !wsosd_batch_get(g_app.batch, index, &it)) index = -1;
    g_app.sel = index;
    mask_load(index);   /* приховані комірки — свої в кожного файлу */
    EnterCriticalSection(&P.cs);
    int same = !strcmp(P.video, it.video) && !strcmp(P.osd, it.osd) && !strcmp(P.srt, it.srt);
    snprintf(P.video, sizeof(P.video), "%s", it.video);
    snprintf(P.osd, sizeof(P.osd), "%s", it.osd);
    snprintf(P.srt, sizeof(P.srt), "%s", it.srt);
    LeaveCriticalSection(&P.cs);
    if (!same) {
        send_request(1);
        start_thumbs(it.video);
    }
}

/* закрити файли поточного відео (перед перейменуванням чи видаленням) */
void preview_release(void)
{
    preview_select(-1);
    for (int i = 0; i < 300; i++) {
        EnterCriticalSection(&P.cs);
        int busy = P.cur_video[0] || P.cur_osd[0] || P.cur_srt[0];
        LeaveCriticalSection(&P.cs);
        if (!busy) break;
        Sleep(10);
    }
}

void preview_request(void)
{
    send_request(0);
}

static void update_time_label(void)
{
    char a[32], d[32], b[80];
    fmt_time(g_t, a, sizeof(a), 1);
    fmt_time(g_dur, d, sizeof(d), 0);
    snprintf(b, sizeof(b), "%s / %s", a, d);
    set_text_u8(GetDlgItem(g_app.hwnd, ID_TIME_LABEL), b);
}

/* межі відтворення: відрізок вибраного файлу або все відео */
static void play_bounds(double *a, double *b)
{
    wsosd_batch_item it;
    *a = 0;
    *b = g_dur;
    if (g_app.sel >= 0 && wsosd_batch_get(g_app.batch, g_app.sel, &it)) {
        if (it.start_s > 0) *a = it.start_s;
        if (it.end_s > 0 && it.end_s < g_dur) *b = it.end_s;
    }
}

static void play_rebase(void)
{
    g_play_t0 = g_t;
    QueryPerformanceCounter(&g_play_c0);
}

int preview_playing(void) { return g_playing; }

void preview_play(int on)
{
    if (on && (g_app.sel < 0 || g_dur <= 0)) on = 0;
    if (on == g_playing) return;
    g_playing = on;
    if (on) {
        double a, b;
        play_bounds(&a, &b);
        if (g_t < a || g_t >= b - 0.05) g_t = a;   /* із кінця — знову з початку відрізка */
        if (!g_qpf.QuadPart) QueryPerformanceFrequency(&g_qpf);
        play_rebase();
        InterlockedExchange(&g_play_low, 1);
        SetTimer(g_app.hwnd, PLAY_TIMER_ID, 15, NULL);
    } else {
        KillTimer(g_app.hwnd, PLAY_TIMER_ID);
        InterlockedExchange(&g_play_low, 0);
        preview_request();   /* на паузі — кадр у повній якості */
    }
    HWND btn = GetDlgItem(g_app.hwnd, ID_PLAY);
    InvalidateRect(btn, NULL, FALSE);
}

void preview_play_toggle(void) { preview_play(!g_playing); }

void preview_play_tick(void)
{
    if (!g_playing) return;
    if (g_app.sel < 0 || g_dur <= 0) {
        preview_play(0);
        return;
    }
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    double a, b;
    play_bounds(&a, &b);
    double t = g_play_t0 + (double)(c.QuadPart - g_play_c0.QuadPart) / (double)g_qpf.QuadPart;
    if (t >= b) {   /* дійшли до кінця відрізка — пауза на останньому кадрі */
        g_t = b;
        trim_set_time(g_t);
        update_time_label();
        preview_play(0);
        return;
    }
    g_t = t;
    trim_set_time(g_t);
    update_time_label();
    send_request(0);
}

void preview_seek(double t)
{
    if (g_app.sel < 0 || g_dur <= 0) return;
    g_t = t < 0 ? 0 : (t > g_dur ? g_dur : t);
    if (g_playing) play_rebase();
    update_time_label();
    preview_request();
}

void preview_step(double seconds)
{
    if (g_app.sel < 0 || g_dur <= 0) return;
    g_t += seconds;
    if (g_t < 0) g_t = 0;
    if (g_t > g_dur) g_t = g_dur;
    if (g_playing) play_rebase();
    trim_set_time(g_t);
    update_time_label();
    preview_request();
}

double preview_time(void) { return g_t; }
double preview_duration(void) { return g_dur; }

/* відрізок вибраного завдання: виділення на повзунку й підпис */
void preview_update_range(void)
{
    wsosd_batch_item it;
    HWND lab = GetDlgItem(g_app.hwnd, ID_RANGE_LABEL);
    int have = g_app.sel >= 0 && wsosd_batch_get(g_app.batch, g_app.sel, &it);
    int cut = have && (it.start_s > 0 || it.end_s > 0);
    char b[128];
    if (!have) {
        b[0] = 0;
    } else if (!cut) {
        snprintf(b, sizeof(b), "%s: %s", T(S_RANGE), T(S_WHOLE));
    } else {
        double e = it.end_s > 0 ? it.end_s : g_dur;
        char x[24], y[24], l[24];
        fmt_time(it.start_s, x, sizeof(x), 1);
        fmt_time(e, y, sizeof(y), 1);
        fmt_time(e - it.start_s, l, sizeof(l), 1);
        snprintf(b, sizeof(b), "%s: %s – %s (%s)", T(S_RANGE), x, y, l);
    }
    set_text_u8(lab, b);
    if (!trim_dragging()) trim_set(have ? g_dur : 0, g_t, cut ? it.start_s : 0, cut ? it.end_s : 0);
    for (int id = ID_RANGE_START; id <= ID_RANGE_CLEAR; id++) EnableWindow(GetDlgItem(g_app.hwnd, id), have);
    EnableWindow(GetDlgItem(g_app.hwnd, ID_PLAY), have);
}

void preview_on_result(void)
{
    EnterCriticalSection(&P.cs);
    g_dur = P.dur;
    if (!trim_dragging() && !g_playing) g_t = P.shown_t;   /* під час відтворення час веде годинник */
    snprintf(g_info, sizeof(g_info), "%s", P.err[0] ? P.err : P.info);
    char tele[256];
    snprintf(tele, sizeof(tele), "%s", g_app.sel >= 0 ? P.tele : "");
    static char last_warn[256];
    char warn[256];
    snprintf(warn, sizeof(warn), "%s", g_app.sel >= 0 ? P.warn : "");
    if (strcmp(warn, last_warn)) {   /* попередження — у рядок стану, один раз на зміну */
        snprintf(last_warn, sizeof(last_warn), "%s", warn);
        if (warn[0]) set_status(warn);
    }
    LeaveCriticalSection(&P.cs);
    set_text_u8(GetDlgItem(g_app.hwnd, ID_TELEMETRY), tele[0] ? tele : T(S_SCROLL_HINT));
    preview_update_range();
    update_time_label();
    set_text_u8(GetDlgItem(g_app.hwnd, ID_INFO), g_info);
    InvalidateRect(g_app.preview, NULL, FALSE);
}

const char *preview_info(void)
{
    return g_info;
}

/* ------------------------------------------------------------------ */
/* вікно перегляду                                                     */
/* ------------------------------------------------------------------ */

/* прямокутник зображення у вікні (із збереженням пропорцій) */
static int image_rect(HWND h, int iw, int ih, RECT *out)
{
    RECT rc;
    GetClientRect(h, &rc);
    if (iw <= 0 || ih <= 0 || rc.right <= 0 || rc.bottom <= 0) return 0;
    double k = fmin((double)rc.right / iw, (double)rc.bottom / ih);
    int w = (int)(iw * k), hh = (int)(ih * k);
    out->left = (rc.right - w) / 2;
    out->top = (rc.bottom - hh) / 2;
    out->right = out->left + w;
    out->bottom = out->top + hh;
    return 1;
}

static wchar_t g_toast[300];   /* текст спливного повідомлення; порожньо — не показуємо */
#define TOAST_TIMER 7701

void preview_toast(const char *u8)
{
    wchar_t *w = u8_to_w(u8);
    wcsncpy(g_toast, w ? w : L"", 299);
    g_toast[299] = 0;
    free(w);
    InvalidateRect(g_app.preview, NULL, FALSE);
    SetTimer(g_app.preview, TOAST_TIMER, 3000, NULL);
}

static void paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    InterlockedExchange(&g_view_h, rc.bottom);
    /* подвійна буферизація — без мерехтіння */
    HDC mdc = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HGDIOBJ oldb = SelectObject(mdc, bmp);
    FillRect(mdc, &rc, g_theme.dark ? (HBRUSH)GetStockObject(BLACK_BRUSH) : g_theme.b_border);

    EnterCriticalSection(&P.cs);
    RECT ir;
    if (P.bgra && image_rect(h, P.w, P.h, &ir)) {
        BITMAPINFO bi;
        memset(&bi, 0, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = P.w;
        bi.bmiHeader.biHeight = -P.h;   /* зверху донизу */
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        SetStretchBltMode(mdc, HALFTONE);
        SetBrushOrgEx(mdc, 0, 0, NULL);
        StretchDIBits(mdc, ir.left, ir.top, ir.right - ir.left, ir.bottom - ir.top, 0, 0, P.w, P.h, P.bgra, &bi,
                      DIB_RGB_COLORS, SRCCOPY);
        if (g_app.mask_edit) {
            wsosd_layout l;
            wsosd_layout_compute(P.w, P.h, &g_app.s, &l);
            double sx = (double)(ir.right - ir.left) / P.w, sy = (double)(ir.bottom - ir.top) / P.h;
            HPEN pen = CreatePen(PS_DOT, 1, RGB(200, 200, 200));
            HPEN red = CreatePen(PS_SOLID, 2, RGB(235, 40, 40));
            HGDIOBJ op = SelectObject(mdc, pen);
            HGDIOBJ ob = SelectObject(mdc, GetStockObject(NULL_BRUSH));
            SetBkMode(mdc, TRANSPARENT);
            for (int r = 0; r < WSOSD_GRID_H; r++) {
                for (int c = 0; c < WSOSD_GRID_W; c++) {
                    RECT cr = {ir.left + (int)((l.ox + c * l.cw) * sx), ir.top + (int)((l.oy + r * l.ch) * sy),
                               ir.left + (int)((l.ox + (c + 1) * l.cw) * sx),
                               ir.top + (int)((l.oy + (r + 1) * l.ch) * sy)};
                    Rectangle(mdc, cr.left, cr.top, cr.right + 1, cr.bottom + 1);
                    if (g_app.s.mask[r * WSOSD_GRID_W + c]) {
                        /* прихована комірка: червона рамка з хрестиком (у режимі розмиття — лише рамка,
                           щоб було видно результат) */
                        SelectObject(mdc, red);
                        Rectangle(mdc, cr.left + 1, cr.top + 1, cr.right, cr.bottom);
                        if (g_app.s.mask_blur) {
                            SelectObject(mdc, pen);
                            continue;
                        }
                        MoveToEx(mdc, cr.left + 1, cr.top + 1, NULL);
                        LineTo(mdc, cr.right - 1, cr.bottom - 1);
                        MoveToEx(mdc, cr.right - 1, cr.top + 1, NULL);
                        LineTo(mdc, cr.left + 1, cr.bottom - 1);
                        SelectObject(mdc, pen);
                    }
                }
            }
            SelectObject(mdc, op);
            SelectObject(mdc, ob);
            DeleteObject(pen);
            DeleteObject(red);
        }
    } else {
        SetTextColor(mdc, g_theme.text_dim);
        SetBkMode(mdc, TRANSPARENT);
        HGDIOBJ of = SelectObject(mdc, g_app.font);
        wchar_t *w = u8_to_w(P.err[0] ? P.err : T(S_NO_PREVIEW));
        DrawTextW(mdc, w, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        free(w);
        SelectObject(mdc, of);
    }
    LeaveCriticalSection(&P.cs);

    if (g_toast[0]) {   /* спливне повідомлення (напр. «Скріншот збережено») поверх кадру */
        HGDIOBJ of = SelectObject(mdc, g_app.font);
        RECT tr = {0, 0, 0, 0};
        DrawTextW(mdc, g_toast, -1, &tr, DT_CALCRECT | DT_SINGLELINE);
        int pw = tr.right + dpi_scale(36), ph = tr.bottom + dpi_scale(20);
        if (pw > rc.right - dpi_scale(16)) pw = rc.right - dpi_scale(16);
        RECT box = {(rc.right - pw) / 2, dpi_scale(14), (rc.right + pw) / 2, dpi_scale(14) + ph};
        HBRUSH bg = CreateSolidBrush(RGB(32, 32, 36));
        HPEN pn = CreatePen(PS_SOLID, dpi_scale(2), RGB(255, 213, 0));
        HGDIOBJ ob = SelectObject(mdc, bg), op = SelectObject(mdc, pn);
        RoundRect(mdc, box.left, box.top, box.right, box.bottom, dpi_scale(12), dpi_scale(12));
        SelectObject(mdc, ob);
        SelectObject(mdc, op);
        DeleteObject(bg);
        DeleteObject(pn);
        SetBkMode(mdc, TRANSPARENT);
        SetTextColor(mdc, RGB(255, 255, 255));
        DrawTextW(mdc, g_toast, -1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(mdc, of);
    }
    if (GetFocus() == h) FrameRect(mdc, &rc, g_theme.b_accent);   /* фокус: стрілки перемотують */
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mdc, 0, 0, SRCCOPY);
    SelectObject(mdc, oldb);
    DeleteObject(bmp);
    DeleteDC(mdc);
    EndPaint(h, &ps);
}

static int g_paint = -1;   /* під час перетягування: 1 — ховати, 0 — показувати, -1 — не тягнемо */

static void on_click(HWND h, int x, int y)
{
    if (!g_app.mask_edit) return;
    EnterCriticalSection(&P.cs);
    int w = P.w, hh = P.h;
    LeaveCriticalSection(&P.cs);
    RECT ir;
    if (!image_rect(h, w, hh, &ir)) return;
    double fx = (double)(x - ir.left) * w / (ir.right - ir.left);
    double fy = (double)(y - ir.top) * hh / (ir.bottom - ir.top);
    wsosd_layout l;
    wsosd_layout_compute(w, hh, &g_app.s, &l);
    int c = (int)floor((fx - l.ox) / l.cw), r = (int)floor((fy - l.oy) / l.ch);
    if (c < 0 || c >= WSOSD_GRID_W || r < 0 || r >= WSOSD_GRID_H) return;
    uint8_t *m = &g_app.s.mask[r * WSOSD_GRID_W + c];
    if (g_paint < 0) g_paint = !*m;   /* перша комірка визначає: ховаємо чи повертаємо */
    if (*m == g_paint) return;
    *m = (uint8_t)g_paint;
    mask_store();
    InvalidateRect(h, NULL, FALSE);
    preview_request();
}

static LRESULT CALLBACK preview_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT:
        paint(h);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN:
        SetFocus(h);
        g_paint = -1;
        on_click(h, (short)LOWORD(lp), (short)HIWORD(lp));
        if (g_app.mask_edit) SetCapture(h);
        return 0;
    case WM_TIMER:
        if (wp == TOAST_TIMER) {
            KillTimer(h, TOAST_TIMER);
            g_toast[0] = 0;
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        break;
    case WM_MOUSEMOVE:   /* провести мишею — сховати кілька комірок підряд */
        if ((wp & MK_LBUTTON) && g_app.mask_edit && g_paint >= 0) on_click(h, (short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_LBUTTONUP:
        g_paint = -1;
        if (GetCapture() == h) ReleaseCapture();
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_KEYDOWN: {
        /* стрілки: ←/→ ±2 с (Shift ±10, Ctrl ±0,1), Home/End — початок/кінець */
        double st = (GetKeyState(VK_SHIFT) < 0) ? 10.0 : (GetKeyState(VK_CONTROL) < 0) ? 0.1 : 2.0;
        if (wp == VK_LEFT || wp == VK_DOWN) preview_step(-st);
        else if (wp == VK_RIGHT || wp == VK_UP) preview_step(st);
        else if (wp == VK_HOME) preview_step(-1e9);
        else if (wp == VK_END) preview_step(1e9);
        else break;
        return 0;
    }
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_SETCURSOR:
        if (g_app.mask_edit && LOWORD(lp) == HTCLIENT) {
            SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_HAND));
            return TRUE;
        }
        break;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void preview_register_class(HINSTANCE inst)
{
    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = preview_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"WsosdPreview";
    RegisterClassW(&wc);
}

/* ------------------------------------------------------------------ */
/* скріншот: справжній кадр (не «лише OSD») у повній роздільності        */
/* ------------------------------------------------------------------ */

static void copy_bitmap_to_clipboard(const uint8_t *rgba, int w, int h)
{
    size_t px = (size_t)w * h;
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + px * 4);
    if (!hg) return;
    BITMAPINFOHEADER *bh = (BITMAPINFOHEADER *)GlobalLock(hg);
    memset(bh, 0, sizeof(*bh));
    bh->biSize = sizeof(*bh);
    bh->biWidth = w;
    bh->biHeight = h;   /* знизу догори */
    bh->biPlanes = 1;
    bh->biBitCount = 32;
    bh->biCompression = BI_RGB;
    uint8_t *d = (uint8_t *)(bh + 1);
    for (int y = 0; y < h; y++) {
        const uint8_t *s = rgba + (size_t)(h - 1 - y) * w * 4;
        for (int x = 0; x < w; x++, s += 4, d += 4) { d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = 255; }
    }
    GlobalUnlock(hg);
    if (OpenClipboard(g_app.hwnd)) {
        EmptyClipboard();
        if (SetClipboardData(CF_DIB, hg)) hg = NULL;
        CloseClipboard();
    }
    if (hg) GlobalFree(hg);
}

void preview_screenshot(void)
{
    wsosd_batch_item it;
    if (g_app.sel < 0 || !wsosd_batch_get(g_app.batch, g_app.sel, &it) || !it.video[0]) {
        MessageBeep(MB_ICONWARNING);
        preview_toast(T(S_SHOT_NOFILE));
        return;
    }
    settings_from_ui();
    char err[256] = "";
    wsosd_preview *pv = wsosd_preview_open(it.video, err, sizeof(err));
    if (!pv) {
        set_status(T(S_SHOT_FAIL));
        return;
    }
    wsosd_osd_file of;
    wsosd_srt_file sf;
    int have_osd = it.osd[0] && wsosd_osd_load(it.osd, &of, err, sizeof(err)) == 0;
    int have_srt = it.srt[0] && wsosd_srt_load(it.srt, &sf, err, sizeof(err)) == 0;
    int sw, sh;
    wsosd_preview_size(pv, &sw, &sh);
    int ow = sw, oh = sh;
    if (g_app.s.out_height > 0) {
        oh = g_app.s.out_height;
        ow = sw * oh / sh + 2;
    }
    uint8_t *rgba = (uint8_t *)malloc((size_t)(ow > sw ? ow : sw) * (oh > sh ? oh : sh) * 4 + 64);
    int w = 0, h = 0, ok = 0;
    SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_WAIT));
    if (rgba && wsosd_preview_render_ex(pv, g_t, &g_app.s, have_osd ? &of : NULL, have_srt ? &sf : NULL, g_app.font_path,
                                        0, rgba, &w, &h, err, sizeof(err)) == 0) {
        /* «Відео_01m23.4s.png» — поруч із результатами (або з відео) */
        char dir[1024], stem[1024], name[1200], path[2300];
        wsosd_output_dir(it.video, g_app.out_dir, &g_app.s, dir, sizeof(dir));   /* туди ж, куди й рендер */
        wsosd_path_strip_ext(wsosd_path_basename(it.video), stem, sizeof(stem));
        int m = (int)(g_t / 60);
        snprintf(name, sizeof(name), "%s_%02dm%04.1fs.png", stem, m, g_t - m * 60);
        wsosd_path_join(path, sizeof(path), dir, name);
        wsosd_mkdir_p(dir);
        if (wsosd_save_png(path, rgba, w, h, err, sizeof(err)) == 0) {
            copy_bitmap_to_clipboard(rgba, w, h);
            char b[1500];
            snprintf(b, sizeof(b), "%s: %s", T(S_SHOT_SAVED), name);
            set_status(b);
            snprintf(b, sizeof(b), "%s  —  %s", T(S_SHOT_DONE), name);
            preview_toast(b);
            MessageBeep(MB_OK);
            ok = 1;
        }
    }
    if (!ok) {
        char b[600];
        snprintf(b, sizeof(b), "%s: %s", T(S_SHOT_FAIL), err);
        set_status(b);
        preview_toast(b);
        MessageBeep(MB_ICONWARNING);
    }
    free(rgba);
    if (have_osd) wsosd_osd_free(&of);
    if (have_srt) wsosd_srt_free(&sf);
    wsosd_preview_close(pv);
}
