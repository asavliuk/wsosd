/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* wsosd для Windows: головне вікно (рідний Win32 API). */
#include "app.h"
#include "platform.h"   /* шляхи */

#include <shellapi.h>
#include <objbase.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

app_t g_app;

#define COMPRESS_H 74    /* блок «Стиснення» над «Старт», DIP */     /* ширина лівої панелі, DIP  */
#define RIGHT_W 430    /* ширина правої панелі, DIP */
#define TIMER_ID 1

#define N_COLS 3
#define EYE_COL_W 26   /* ширина колонки «око» в черзі, DIP */
static const wsosd_str k_cols[N_COLS] = {S_COL_FILE, S_COL_FLIGHT, S_COL_RESULT};
static const int k_col_w[N_COLS - 1] = {165, 165};   /* остання колонка займає решту */
static int g_was_running;

static const char *k_builtin[4] = {"builtin:auto", "builtin:betaflight", "builtin:inav", "builtin:ardupilot"};

/* інші прошивки — у списку «Інша прошивка» (0 — не вибрано) */
static const char *k_other_fc[][2] = {
    {"", "—"},
    {"builtin:fettec", "KISS / FETtec"},
    {"builtin:px4", "PX4"},
    {"builtin:emuflight", "EmuFlight"},
    {"builtin:quicksilver", "Quicksilver"},
    {"builtin:rotorflight", "Rotorflight"},
    {"builtin:drehmflight", "dRehmFlight"},
    {"builtin:librepilot", "LibrePilot / Tau Labs"},
};
#define N_OTHER_FC ((int)(sizeof(k_other_fc) / sizeof(k_other_fc[0])))

/* підсвічує кнопку вибраного вбудованого шрифту (жодну — якщо вибрано свій файл) */
static void update_font_buttons(void)
{
    int cur = -1;
    for (int i = 0; i < 4; i++)
        if (!strcmp(g_app.font_path, k_builtin[i])) cur = i;
    if (cur >= 0) g_app.font_builtin = cur;
    int other = 0;
    for (int i = 1; i < N_OTHER_FC; i++)
        if (!strcmp(g_app.font_path, k_other_fc[i][0])) other = i;
    HWND oc = ctl(ID_FONT_OTHER);
    if (oc) {
        g_app.updating_ui++;
        if (SendMessageW(oc, CB_GETCOUNT, 0, 0) != N_OTHER_FC) {
            SendMessageW(oc, CB_RESETCONTENT, 0, 0);
            for (int i = 0; i < N_OTHER_FC; i++) {
                wchar_t *w = u8_to_w(k_other_fc[i][1]);
                SendMessageW(oc, CB_ADDSTRING, 0, (LPARAM)w);
                free(w);
            }
        }
        SendMessageW(oc, CB_SETCURSEL, (WPARAM)other, 0);
        g_app.updating_ui--;
    }
    for (int i = 0; i < 4; i++)
        set_kind(ctl(ID_FONT_AUTO + i),
                 (i == cur ? CTRL_FONTBTN_ON : CTRL_FONTBTN) | ((LONG_PTR)i << CTRL_ICON_SHIFT));
}

/* ------------------------------------------------------------------ */
/* елементи                                                            */
/* ------------------------------------------------------------------ */

HWND add_ctrl(int panel, const wchar_t *cls, wsosd_str text, DWORD style, int id, int x, int y, int w, int h)
{
    HWND parent = panel < 0 ? g_app.hwnd : g_app.panels[panel];
    HWND c = CreateWindowExW(0, cls, L"", WS_CHILD | WS_VISIBLE | style, dpi_scale(x), dpi_scale(y), dpi_scale(w),
                             dpi_scale(h), parent, (HMENU)(INT_PTR)id, g_app.inst, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_app.font, TRUE);
    if (text != S_COUNT) set_text_u8(c, T(text));
    if (g_app.n_ctrls < MAX_CTRLS) {
        ctrl_t *t = &g_app.ctrls[g_app.n_ctrls++];
        t->hwnd = c;
        t->panel = panel;
        t->x = x;
        t->y = y;
        t->w = w;
        t->h = h;
        t->text = text;
    }
    return c;
}

/* елемент за ідентифікатором: у головному вікні або на одній із вкладок */
void update_check_all_btn(void);
static int g_chk_last = -1;   /* -1 — текст «Позначити всі» треба оновити (напр. після зміни мови) */

HWND ctl(int id)
{
    HWND h = GetDlgItem(g_app.hwnd, id);
    for (int p = 0; !h && p < N_TABS; p++) h = GetDlgItem(g_app.panels[p], id);
    return h;
}

void set_kind(HWND h, LONG_PTR kind)
{
    SetWindowLongPtrW(h, GWLP_USERDATA, kind);
    InvalidateRect(h, NULL, TRUE);
}

void fmt_time(double t, char *buf, size_t n, int frac)
{
    if (t < 0) t = 0;
    int m = (int)(t / 60);
    double sec = t - m * 60;
    if (frac) snprintf(buf, n, "%d:%04.1f", m, sec);
    else snprintf(buf, n, "%d:%02d", m, (int)sec);
}

static void apply_fonts(void)
{
    for (int i = 0; i < g_app.n_ctrls; i++) SendMessageW(g_app.ctrls[i].hwnd, WM_SETFONT, (WPARAM)g_app.font, TRUE);
    SendMessageW(g_app.list, WM_SETFONT, (WPARAM)g_app.font, TRUE);
}

/* під час рендеру — у рядку стану, яким кодером і на чому реально кодується файл */
static void show_encoder_status(void)
{
    static char last[160];
    int n = wsosd_batch_count(g_app.batch);
    wsosd_batch_item it;
    for (int i = 0; i < n; i++) {
        if (!wsosd_batch_get(g_app.batch, i, &it) || it.state != WSOSD_JOB_RUNNING || !it.progress.encoder[0]) continue;
        const char *e = it.progress.encoder;
        int gpu = strstr(e, "nvenc") || strstr(e, "_qsv") || strstr(e, "_amf") || strstr(e, "_mf");
        char b[400];
        int l = snprintf(b, sizeof(b), "%s: %s · %s %s (%s)", T(S_ST_RENDERING), wsosd_path_basename(it.video),
                         T(S_ST_ENCODER), e, T(gpu ? S_DEVICE_GPU_SHORT : S_DEVICE_CPU_SHORT));
        if (it.progress.out_h > 0)
            l += snprintf(b + l, sizeof(b) - (size_t)l, " · %dp", it.progress.out_h);
        if (it.progress.out_fps > 0) snprintf(b + l, sizeof(b) - (size_t)l, " %.0f fps", it.progress.out_fps);
        if (strcmp(b, last)) {
            snprintf(last, sizeof(last), "%s", b);
            set_status(b);
        }
        return;
    }
    last[0] = 0;
}

/* «Результат» — до самого правого краю таблиці (без порожньої смуги й горизонтальної прокрутки) */
static void fit_last_column(void)
{
    RECT lc;
    GetClientRect(g_app.list, &lc);
    int used = 0;
    for (int i = 0; i < N_COLS - 1; i++) used += (int)SendMessageW(g_app.list, LVM_GETCOLUMNWIDTH, i, 0);
    int want = lc.right - used, min = dpi_scale(70);
    if (want < min) {   /* перші колонки розтягнули забагато — стискаємо «Політ» */
        int w1 = (int)SendMessageW(g_app.list, LVM_GETCOLUMNWIDTH, 1, 0) - (min - want);
        if (w1 < dpi_scale(60)) w1 = dpi_scale(60);
        SendMessageW(g_app.list, LVM_SETCOLUMNWIDTH, 1, w1);
        used = 0;
        for (int i = 0; i < N_COLS - 1; i++) used += (int)SendMessageW(g_app.list, LVM_GETCOLUMNWIDTH, i, 0);
        want = lc.right - used;
        if (want < min) want = min;
    }
    if ((int)SendMessageW(g_app.list, LVM_GETCOLUMNWIDTH, N_COLS - 1, 0) != want)
        SendMessageW(g_app.list, LVM_SETCOLUMNWIDTH, N_COLS - 1, want);
}

static int layout_compress_later;

/* розміри 10/25/50/100/Full — рівними кнопками від краю до краю панелі; «Макс. к/с» — до правого краю */
static void layout_compress(void)
{
    RECT pr;
    GetClientRect(g_app.panels[TAB_COMPRESS], &pr);
    int l = dpi_scale(8), r = pr.right - dpi_scale(8), gap = dpi_scale(6);
    int bw = (r - l - 4 * gap) / 5, y = dpi_scale(6), bh = dpi_scale(28);
    for (int i = 0; i < 5; i++) {
        int x = l + i * (bw + gap);
        SetWindowPos(ctl(i < 4 ? ID_P10 + i : ID_PFULL), NULL, x, y, i == 4 ? r - x : bw, bh, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    y += bh + dpi_scale(6);
    RECT er;
    HWND fl = ctl(ID_FPS_LABEL), cb = ctl(ID_MAX_FPS);
    GetWindowRect(fl, &er);
    MapWindowPoints(NULL, g_app.panels[TAB_COMPRESS], (POINT *)&er, 2);
    RECT cr;
    GetWindowRect(cb, &cr);
    MapWindowPoints(NULL, g_app.panels[TAB_COMPRESS], (POINT *)&cr, 2);
    SetWindowPos(cb, NULL, cr.left, cr.top, r - cr.left, dpi_scale(200), SWP_NOZORDER | SWP_NOACTIVATE);
}

static void apply_texts(void)
{
    for (int i = 0; i < g_app.n_ctrls; i++)
        if (g_app.ctrls[i].text != S_COUNT) set_text_u8(g_app.ctrls[i].hwnd, T(g_app.ctrls[i].text));
    g_chk_last = -1;
    update_check_all_btn();
    HWND hdr = (HWND)SendMessageW(g_app.list, LVM_GETHEADER, 0, 0);
    for (int i = 0; i < N_COLS; i++) {
        wchar_t *w = u8_to_w(T(k_cols[i]));
        HDITEMW hi;
        memset(&hi, 0, sizeof(hi));
        hi.mask = HDI_TEXT | HDI_FORMAT;
        hi.fmt = HDF_LEFT | HDF_OWNERDRAW;   /* заголовки малюємо самі (тема) */
        hi.pszText = w;
        SendMessageW(hdr, HDM_SETITEMW, (WPARAM)i, (LPARAM)&hi);
        free(w);
    }
    SetWindowTextW(ctl(ID_FONT_AUTO), L"");
    set_text_u8(ctl(ID_FONT_AUTO), T(S_FONT_AUTO));
    wchar_t *cue = u8_to_w(T(S_FONT_CUSTOM_CUE));
    SendMessageW(ctl(ID_FONT), EM_SETCUEBANNER, TRUE, (LPARAM)cue);
    free(cue);
    settings_apply_texts();
    preview_update_range();
    queue_refresh(1);
}

void set_status(const char *msg)
{
    snprintf(g_app.status_text, sizeof(g_app.status_text), "%s", msg);
    set_text_u8(g_app.status, msg);
}

static void set_progress(int v)
{
    if (v != g_app.total_pos) {
        g_app.total_pos = v;
        InvalidateRect(g_app.total, NULL, FALSE);
    }
}

/* ------------------------------------------------------------------ */
/* розкладка                                                           */
/* ------------------------------------------------------------------ */

static void place(int id, int x, int y, int w, int h)
{
    SetWindowPos(GetDlgItem(g_app.hwnd, id), NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
}

static void place_h(HWND h, int x, int y, int w, int hh)
{
    SetWindowPos(h, NULL, x, y, w, hh, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
}

static int g_top_h;         /* висота верхньої смуги вкладок */
static RECT g_panel_rect;   /* рамка панелі налаштувань */
static RECT g_comp_rect;   /* рамка навколо блоку «Стиснення» (малюється у WM_ERASEBKGND) */

const int k_vtabs[N_VTABS] = {TAB_OSD, TAB_SRT, TAB_LOGO, TAB_INTRO, TAB_ENCODING, TAB_OUTPUT, TAB_HELP};

void layout(void)
{
    RECT rc;
    GetClientRect(g_app.hwnd, &rc);
    int sh = dpi_scale(24);
    int W = rc.right, H = rc.bottom - sh;
    int m = dpi_scale(8), row = dpi_scale(24), btn = dpi_scale(30);
    int rw = dpi_scale(RIGHT_W);
    place_h(g_app.status, m, H, W - 2 * m, sh);

    /* праворуч одна колонка: файли, черга, стиснення, «Старт»; усе інше — робоча область */
    int rx = W - rw - m;
    /* зверху — смуга вкладок на всю ширину; під нею робоча область і черга */
    g_top_h = topbar_layout(W);
    int top = g_top_h + m;
    int third = (rw - 2 * m) / 3;
    /* над чергою: додати файли / прибрати файли / додати папку */
    place(ID_ADD_FILES, rx, top, third, btn);
    place(ID_REMOVE, rx + third + m, top, third, btn);
    place(ID_ADD_FOLDER, rx + 2 * (third + m), top, rw - 2 * (third + m), btn);

    int bottom = H - m;
    int start_h = dpi_scale(46), comp_h = dpi_scale(COMPRESS_H);
    /* «Показати в папці» — ліворуч від «Старт» */
    int show_w = rw * 36 / 100;
    place(ID_OPEN_RESULT, rx, bottom - start_h, show_w, start_h);
    place(ID_START, rx + show_w + m, bottom - start_h, rw - show_w - m, start_h);
    bottom -= start_h + m;
    place(ID_TOTAL, rx, bottom - dpi_scale(10), rw, dpi_scale(10));
    bottom -= dpi_scale(10) + m;
    SetRect(&g_comp_rect, rx, bottom - comp_h, rx + rw, bottom);
    SetWindowPos(g_app.panels[TAB_COMPRESS], HWND_TOP, rx + 1, bottom - comp_h + 1, rw - 2, comp_h - 2,
                 SWP_NOCOPYBITS);
    bottom -= comp_h + m;
    int ly = top + btn + m;
    place(ID_QUEUE, rx, ly, rw, bottom - ly);
    /* колонки — від справжньої ширини таблиці; завжди лишаємо місце під «Результат» */
    RECT lc;
    GetClientRect(g_app.list, &lc);
    int avail = lc.right;   /* клієнтська ширина вже без смуги прокрутки, якщо вона є */
    int want = 0;
    for (int i = 0; i < N_COLS - 1; i++) want += dpi_scale(k_col_w[i]);
    int last_min = dpi_scale(70);
    int used = 0;
    for (int i = 0; i < N_COLS - 1; i++) {
        int cw = dpi_scale(k_col_w[i]);
        if (want + last_min > avail) cw = cw * (avail - last_min) / want;
        SendMessageW(g_app.list, LVM_SETCOLUMNWIDTH, i, cw);
        used += cw;
    }
    (void)used;
    fit_last_column();
    int qx = rx;   /* для робочої області нижче */
    /* відкрита вкладка налаштувань — права колонка (черга, розмір, «Старт») ховається,
       а налаштування й перегляд займають усю ширину */
    {
        int side = g_app.cur_tab < 0;
        static const int ids[] = {ID_ADD_FILES, ID_REMOVE, ID_ADD_FOLDER, ID_QUEUE, ID_OPEN_RESULT, ID_START, ID_TOTAL};
        for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++)
            ShowWindow(GetDlgItem(g_app.hwnd, ids[i]), side ? SW_SHOWNA : SW_HIDE);
        ShowWindow(g_app.panels[TAB_COMPRESS], side ? SW_SHOWNA : SW_HIDE);
        if (!side) {
            SetRectEmpty(&g_comp_rect);
            qx = W;
        }
    }

    /* елементи вкладок — за таблицею, з поправкою на DPI */
    layout_compress_later = 1;   /* після розстановки за таблицею */
    for (int i = 0; i < g_app.n_ctrls; i++) {
        ctrl_t *c = &g_app.ctrls[i];
        if (c->panel < 0) continue;
        if (c->w == 0) {   /* лічильник (up-down): прив'язуємо заново до свого поля */
            SendMessageW(c->hwnd, UDM_SETBUDDY, (WPARAM)g_app.ctrls[i - 1].hwnd, 0);
            continue;
        }
        place_h(c->hwnd, dpi_scale(c->x), dpi_scale(c->y), dpi_scale(c->w), dpi_scale(c->h));
    }

    /* --- робоча область: перегляд і керування під ним --- */
    int cx = m, cwid = qx - m - cx;
    int trim_h = dpi_scale(64);
    int ctrl_h = trim_h + row * 3 + m * 4;
    int prev_h = H - top - m - ctrl_h;
    if (g_app.cur_tab >= 0) {   /* відкрита вкладка налаштувань — її панель ліворуч від перегляду */
        int pw = dpi_scale(PANEL_W);
        SetWindowPos(g_app.panels[g_app.cur_tab], HWND_TOP, cx, top, pw, prev_h, SWP_NOCOPYBITS | SWP_SHOWWINDOW);
        SetRect(&g_panel_rect, cx - 1, top - 1, cx + pw + 1, top + prev_h + 1);
        place(ID_PREVIEW, cx + pw + m, top, cwid - pw - m, prev_h);
    } else {
        SetRectEmpty(&g_panel_rect);
        place(ID_PREVIEW, cx, top, cwid, prev_h);
    }
    int by = H - ctrl_h;
    /* ліворуч від стрічки — «Грати» / «Пауза» */
    int pbw = dpi_scale(44);
    place(ID_PLAY, cx, by, pbw, trim_h);
    place(ID_TIME, cx + pbw + dpi_scale(4), by, cwid - pbw - dpi_scale(4), trim_h);
    by += trim_h + m;
    place(ID_TELEMETRY, cx, by, cwid - dpi_scale(140), row);
    place(ID_TIME_LABEL, cx + cwid - dpi_scale(136), by, dpi_scale(136), row);
    by += row + m;
    place(ID_RANGE_START, cx, by, dpi_scale(110), row + dpi_scale(2));
    place(ID_RANGE_END, cx + dpi_scale(116), by, dpi_scale(110), row + dpi_scale(2));
    place(ID_RANGE_CLEAR, cx + dpi_scale(232), by, dpi_scale(100), row + dpi_scale(2));
    place(ID_RANGE_LABEL, cx + dpi_scale(340), by, cwid - dpi_scale(340) - dpi_scale(126), row);
    place(ID_SHOT, cx + cwid - dpi_scale(120), by, dpi_scale(120), row + dpi_scale(2));
    by += row + m;
    place(ID_MASK_EDIT, cx, by, dpi_scale(190), row);
    place(ID_MASK_CLEAR, cx + dpi_scale(194), by, dpi_scale(120), row + dpi_scale(2));
    place(ID_MASK_BLUR, cx + dpi_scale(320), by, dpi_scale(160), row);
    place(ID_FAST_OSD, cx + dpi_scale(484), by, dpi_scale(170), row);
    place(ID_INFO, cx + dpi_scale(658), by, cwid - dpi_scale(658), row);
    if (layout_compress_later) layout_compress();
    /* переміщені елементи можуть лишити «привиди» старого зображення — перемальовуємо все */
    RedrawWindow(g_app.hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

/* ------------------------------------------------------------------ */
/* налаштування на диску (%APPDATA%\wsosd)                             */
/* ------------------------------------------------------------------ */

static void load_config(void)
{
    char p[1100];
    wsosd_settings_default(&g_app.s);
    appdata_path("settings.ini", p, sizeof(p));
    wsosd_settings_load(&g_app.s, p);
    g_app.jobs = 1;
    g_app.upd_auto = 1;
    g_app.lang = LANG_UK;
    g_app.target_mb = 0;
    g_app.theme_mode = THEME_SYSTEM;
    appdata_path("gui.ini", p, sizeof(p));
    wchar_t *wp = u8_to_w(p);
    FILE *f = wp ? _wfopen(wp, L"rb") : NULL;
    free(wp);
    if (f) {
        char line[1200];
        while (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (!strncmp(line, "font=", 5)) snprintf(g_app.font_path, sizeof(g_app.font_path), "%.1000s", line + 5);
            else if (!strncmp(line, "out_dir=", 8)) snprintf(g_app.out_dir, sizeof(g_app.out_dir), "%.1000s", line + 8);
            else if (!strncmp(line, "jobs=", 5)) g_app.jobs = atoi(line + 5);
            else if (!strncmp(line, "lang=", 5)) g_app.lang = atoi(line + 5);
            else if (!strncmp(line, "target_mb=", 10)) g_app.target_mb = (float)atof(line + 10);
            else if (!strncmp(line, "fit=", 4)) g_app.fit = atoi(line + 4);
            else if (!strncmp(line, "size_mask=", 10)) g_app.size_mask = atoi(line + 10);
            else if (!strncmp(line, "custom_mb=", 10)) g_app.custom_mb = (float)atof(line + 10);
            else if (!strncmp(line, "theme=", 6)) g_app.theme_mode = atoi(line + 6);
            else if (!strncmp(line, "fast_osd=", 9)) g_app.fast_osd = atoi(line + 9);
            else if (!strncmp(line, "upd_auto=", 9)) g_app.upd_auto = atoi(line + 9);
            else if (!strncmp(line, "upd_last=", 9)) g_app.upd_last = atoll(line + 9);
            else if (!strncmp(line, "upd_skip=", 9)) snprintf(g_app.upd_skip, sizeof(g_app.upd_skip), "%.60s", line + 9);
        }
        fclose(f);
    }
    if (g_app.jobs < 1 || g_app.jobs > 8) g_app.jobs = 1;
    /* свій шрифт, якого вже немає на диску, — повертаємося до вбудованого «Авто» */
    if (!g_app.font_path[0] || (!wsosd_font_is_builtin(g_app.font_path) && wsosd_file_size(g_app.font_path) < 0))
        snprintf(g_app.font_path, sizeof(g_app.font_path), "%s", WSOSD_FONT_AUTO);
    if (g_app.theme_mode < 0 || g_app.theme_mode > 2) g_app.theme_mode = THEME_SYSTEM;
    if (g_app.s.target_kb > 0) g_app.target_mb = g_app.s.target_kb / 1000.0f;
    if (g_app.target_mb <= 0) g_app.target_mb = 25.0f;
    if (!g_app.size_mask) {   /* перший запуск нової версії: перенести старий єдиний розмір */
        static const float pm[4] = {10, 25, 50, 100};
        g_app.fit = g_app.s.target_kb > 0;
        for (int i = 0; i < 4; i++) if (g_app.target_mb == pm[i]) g_app.size_mask = 1 << i;
        if (!g_app.size_mask) { g_app.size_mask = 2; g_app.custom_mb = g_app.s.target_kb > 0 ? g_app.target_mb : 0; }
        if (g_app.s.keep_full) g_app.size_mask |= 16;
    }
    normalize_sizes();
    compute_sizes(&g_app.s);
    i18n_set((wsosd_lang)g_app.lang);
}

static void save_config(void)
{
    char p[1100];
    appdata_path("settings.ini", p, sizeof(p));
    wsosd_settings_save(&g_app.s, p);
    appdata_path("gui.ini", p, sizeof(p));
    wchar_t *wp = u8_to_w(p);
    FILE *f = wp ? _wfopen(wp, L"wb") : NULL;
    free(wp);
    if (!f) return;
    fprintf(f, "font=%s\nout_dir=%s\njobs=%d\nlang=%d\ntarget_mb=%.3f\ntheme=%d\nfast_osd=%d\n", g_app.font_path,
            g_app.out_dir, g_app.jobs, g_app.lang, g_app.target_mb, g_app.theme_mode, g_app.fast_osd);
    fprintf(f, "fit=%d\nsize_mask=%d\ncustom_mb=%g\n", g_app.fit, g_app.size_mask, g_app.custom_mb);
    fprintf(f, "upd_auto=%d\nupd_last=%lld\nupd_skip=%s\n", g_app.upd_auto, g_app.upd_last, g_app.upd_skip);
    fclose(f);
}

/* ------------------------------------------------------------------ */
/* черга                                                               */
/* ------------------------------------------------------------------ */

static const char *base_name(const char *p)
{
    const char *b = p;
    for (; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
    return b;
}


/* «24.11 14:32 · 3:12 · 1,2 км» або з відрізком «24.11 14:32 · 0:12–1:30 з 3:12» */
static void flight_text(const wsosd_batch_item *it, char *b, size_t n)
{
    char when[32] = "", dur[48] = "", dist[32] = "";
    if (it->info.file_time > 0) {
        ULARGE_INTEGER u;
        u.QuadPart = ((ULONGLONG)it->info.file_time + 11644473600ULL) * 10000000ULL;
        FILETIME ft = {u.LowPart, u.HighPart}, lt;
        SYSTEMTIME st;
        if (FileTimeToLocalFileTime(&ft, &lt) && FileTimeToSystemTime(&lt, &st))
            snprintf(when, sizeof(when), "%02d.%02d %02d:%02d", st.wDay, st.wMonth, st.wHour, st.wMinute);
    }
    if (it->start_s > 0 || it->end_s > 0) {
        char a[16], c[16], t[16];
        fmt_time(it->start_s, a, sizeof(a), 0);
        fmt_time(it->end_s > 0 ? it->end_s : it->info.duration_s, c, sizeof(c), 0);
        fmt_time(it->info.duration_s, t, sizeof(t), 0);
        (void)t;
        snprintf(dur, sizeof(dur), "[%s–%s]", a, c);
    } else if (it->info.duration_s > 0) {
        fmt_time(it->info.duration_s, dur, sizeof(dur), 0);
    }
    if (it->info.max_distance_m >= 1000)
        snprintf(dist, sizeof(dist), "%.1f %s", it->info.max_distance_m / 1000.0, T(S_U_KM));
    else if (it->info.max_distance_m > 0)
        snprintf(dist, sizeof(dist), "%d %s", it->info.max_distance_m, T(S_U_M));
    snprintf(b, n, "%s%s%s%s%s", when, when[0] && dur[0] ? " · " : "", dur, dist[0] ? " · " : "", dist);
}

static void lv_set(int row, int col, const char *text)
{
    wchar_t cur[600];
    LVITEMW it;
    memset(&it, 0, sizeof(it));
    it.iSubItem = col;
    it.pszText = cur;
    it.cchTextMax = 600;
    SendMessageW(g_app.list, LVM_GETITEMTEXTW, (WPARAM)row, (LPARAM)&it);
    wchar_t *w = u8_to_w(text);
    if (w && wcscmp(cur, w) != 0) {
        it.pszText = w;
        SendMessageW(g_app.list, LVM_SETITEMTEXTW, (WPARAM)row, (LPARAM)&it);
    }
    free(w);
}

void queue_refresh(int force)
{
    /* стан «працює» беремо ДО рядків: інакше завдання може завершитися між
       читанням рядків і цією перевіркою, і таблиця відстане від підсумку */
    int running = wsosd_batch_running(g_app.batch);
    int n = wsosd_batch_count(g_app.batch);
    int rows = (int)SendMessageW(g_app.list, LVM_GETITEMCOUNT, 0, 0);
    if (force && rows != n) {
        SendMessageW(g_app.list, LVM_DELETEALLITEMS, 0, 0);
        rows = 0;
    }
    for (; rows < n; rows++) {
        LVITEMW it;
        memset(&it, 0, sizeof(it));
        it.mask = LVIF_TEXT;
        it.iItem = rows;
        it.pszText = L"";
        SendMessageW(g_app.list, LVM_INSERTITEMW, 0, (LPARAM)&it);
    }
    while (rows > n) SendMessageW(g_app.list, LVM_DELETEITEM, (WPARAM)--rows, 0);

    double total = 0;
    int finished = 0, counted = 0;
    for (int i = 0; i < n; i++) {
        wsosd_batch_item it;
        if (!wsosd_batch_get(g_app.batch, i, &it)) continue;
        char b[600];
        if (!g_app.editing) lv_set(i, 0, base_name(it.video[0] ? it.video : it.osd));
        if (ListView_GetCheckState(g_app.list, i) != (it.checked != 0)) {
            g_app.updating_ui++;
            ListView_SetCheckState(g_app.list, i, it.checked != 0);
            g_app.updating_ui--;
        }
        flight_text(&it, b, sizeof(b));
        lv_set(i, 1, b);
        b[0] = 0;
        if (it.state == WSOSD_JOB_RUNNING) {
            /* як у торент-клієнті: відсоток, швидкість і скільки лишилось */
            double p = it.progress.progress, el = it.progress.elapsed;
            int l = it.progress.frames_done == 0 && p <= 0 ? snprintf(b, sizeof(b), "%s", T(S_ST_PREPARING))
                                                          : snprintf(b, sizeof(b), "%.0f%%", p * 100.0);
            if (it.progress.attempt > 1) l += snprintf(b + l, sizeof(b) - (size_t)l, " · %s", T(S_RETRYING));
            else if (it.progress.fps > 0) l += snprintf(b + l, sizeof(b) - (size_t)l, " · %.0f %s", it.progress.fps, "fps");
            if (p > 0.02 && el > 1) {
                char eta[16];
                fmt_time(el * (1.0 - p) / p, eta, sizeof(eta), 0);
                snprintf(b + l, sizeof(b) - (size_t)l, " · %s %s", T(S_ST_RENDER_SHORT), eta);
            }
        } else if (it.state == WSOSD_JOB_PENDING) {
            if (it.checked) snprintf(b, sizeof(b), "%s", T(S_ST_WAIT_SHORT));
        } else if (it.state == WSOSD_JOB_CANCELLED) {
            snprintf(b, sizeof(b), "%s", T(S_ST_CANCELLED));
        } else if (it.state == WSOSD_JOB_DONE) {
            if (it.n_outs > 1) {   /* кілька розмірів: «9.8 + 24.5 + Full 120 МБ» */
                int l = 0;
                for (int k = 0; k < it.n_outs && l < (int)sizeof(b) - 40; k++)
                    l += snprintf(b + l, sizeof(b) - (size_t)l, "%s%s%.1f", k ? " + " : "",
                                  !strcmp(it.outs[k], it.out_full) ? "Full " : "", wsosd_file_size(it.outs[k]) / 1e6);
                snprintf(b + l, sizeof(b) - (size_t)l, " %s, %.1f %s", T(S_MB), it.seconds, T(S_SEC));
            } else
                snprintf(b, sizeof(b), "%.2f %s, %.1f %s — %s", wsosd_file_size(it.out) / 1e6, T(S_MB), it.seconds,
                         T(S_SEC), base_name(it.out));
        } else if (it.state == WSOSD_JOB_FAILED) {
            snprintf(b, sizeof(b), "%s: %s", T(S_ST_FAILED), it.message);
        } else if (it.state == WSOSD_JOB_SKIPPED) {
            snprintf(b, sizeof(b), "%s", it.message[0] ? it.message : T(S_ST_SKIPPED));
        }
        lv_set(i, 2, b);
        /* тло рядка (смуга, кольори) залежить від стану — перемальовуємо весь рядок, коли щось змінилося */
        {
            static int *sig;
            static int sig_n;
            if (n > sig_n) {
                int *ns = (int *)realloc(sig, sizeof(int) * (size_t)n);
                if (ns) {
                    for (int k = sig_n; k < n; k++) ns[k] = -1;
                    sig = ns;
                    sig_n = n;
                }
            }
            int v = (int)it.state * 1000000 + (it.checked ? 500000 : 0) + (int)(it.progress.progress * 1000) +
                    (int)(it.start_s * 7 + it.end_s * 13) * 1000 + it.mask_off * 7;
            if (i < sig_n && sig[i] != v) {
                sig[i] = v;
                ListView_RedrawItems(g_app.list, i, i);
            }
        }
        int done = it.state == WSOSD_JOB_DONE || it.state == WSOSD_JOB_SKIPPED || it.state == WSOSD_JOB_FAILED;
        if (!it.checked && it.state == WSOSD_JOB_PENDING) continue;   /* непозначені не рахуємо */
        counted++;
        total += done ? 1.0 : (it.state == WSOSD_JOB_RUNNING ? it.progress.progress : 0.0);
        finished += done;
    }
    set_progress(counted ? (int)(total / counted * 1000.0) : 0);

    set_text_u8(g_app.start, running ? T(S_STOP) : T(S_START));
    if ((GetWindowLongPtrW(g_app.start, GWLP_USERDATA) & CTRL_KIND_MASK) != (running ? CTRL_STOP : CTRL_START))
        set_kind(g_app.start, running ? CTRL_STOP : CTRL_START);
    EnableWindow(GetDlgItem(g_app.hwnd, ID_REMOVE), !running);
    update_check_all_btn();
    if (g_was_running && !running) {
        wsosd_batch_wait(g_app.batch);
        char b[128];
        snprintf(b, sizeof(b), "%s (%d / %d)", T(S_ALL_DONE), finished, counted);
        set_status(b);
        FlashWindow(g_app.hwnd, TRUE);
    }
    g_was_running = running;
}

static void add_path(const char *path)
{
    int before = wsosd_batch_count(g_app.batch);
    int n = wsosd_batch_add(g_app.batch, path, g_app.out_dir, &g_app.s);
    /* відео без .osd (наприклад, уже готові результати) за замовчуванням не позначаємо,
       якщо в черзі є польоти з OSD; позначити можна прапорцем */
    int total = wsosd_batch_count(g_app.batch), any_osd = 0;
    for (int i = 0; i < total; i++) {
        wsosd_batch_item it;
        if (wsosd_batch_get(g_app.batch, i, &it) && (it.osd[0] || it.srt[0])) any_osd = 1;
    }
    for (int i = before; any_osd && i < total; i++) {
        wsosd_batch_item it;
        if (wsosd_batch_get(g_app.batch, i, &it) && !it.osd[0] && !it.srt[0]) wsosd_batch_set_checked(g_app.batch, i, 0);
    }
    char b[1200];
    snprintf(b, sizeof(b), "%s: %d — %s", T(S_ADDED), n, base_name(path));
    set_status(b);
    queue_refresh(0);
    if (g_app.sel < 0 && wsosd_batch_count(g_app.batch) > 0) {
        ListView_SetItemState(g_app.list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        preview_select(0);
    }
}

/* сховані комірки спільні для всіх файлів (налаштовуються один раз); у файлу — лише «око»:
 * чи діють вони для нього. Вибрали файл — перегляд показує його стан «ока». */
void mask_load(int index)
{
    wsosd_batch_item it;
    g_app.mask_off = index >= 0 && wsosd_batch_get(g_app.batch, index, &it) && it.mask_off;
}

/* чи сховано хоч одну комірку */
int mask_any(void)
{
    for (int i = 0; i < WSOSD_CELLS; i++) if (g_app.s.mask[i]) return 1;
    return 0;
}

/* комірки змінили: для вибраного файлу «око» вмикаємо (інакше змін не видно), черга — перемалювати */
void mask_store(void)
{
    if (g_app.sel >= 0 && g_app.mask_off) {
        wsosd_batch_set_mask_on(g_app.batch, g_app.sel, 1);
        g_app.mask_off = 0;
    }
    InvalidateRect(g_app.list, NULL, FALSE);
    InvalidateRect((HWND)SendMessageW(g_app.list, LVM_GETHEADER, 0, 0), NULL, FALSE);
}

int queue_check_state(void)
{
    int n = wsosd_batch_count(g_app.batch), c = 0;
    wsosd_batch_item it;
    for (int i = 0; i < n; i++)
        if (wsosd_batch_get(g_app.batch, i, &it) && it.checked) c++;
    return c == 0 ? 0 : (c == n ? 2 : 1);
}

void update_check_all_btn(void);

/* «Позначити всі» ↔ «Зняти всі» — за станом черги */
void update_check_all_btn(void)
{
    int a = queue_check_state();
    if (a == g_chk_last) return;
    g_chk_last = a;
    InvalidateRect((HWND)SendMessageW(g_app.list, LVM_GETHEADER, 0, 0), NULL, FALSE);   /* прапорець у заголовку */
}

static void start_or_stop(void)
{
    if (wsosd_batch_running(g_app.batch)) {
        wsosd_batch_cancel(g_app.batch);
        return;
    }
    if (wsosd_batch_count(g_app.batch) == 0) return;
    /* нічого не позначено — рендеримо файл, на якому стоїмо (з його підрізкою) */
    {
        int n = wsosd_batch_count(g_app.batch), any = 0;
        wsosd_batch_item it;
        for (int i = 0; i < n && !any; i++) any = wsosd_batch_get(g_app.batch, i, &it) && it.checked;
        if (!any && g_app.sel >= 0 && g_app.sel < n) {
            wsosd_batch_set_checked(g_app.batch, g_app.sel, 1);
            queue_refresh(0);
        }
    }
    settings_from_ui();
    wsosd_settings s = g_app.s;
    if (!g_app.font_path[0]) snprintf(g_app.font_path, sizeof(g_app.font_path), "%s", WSOSD_FONT_AUTO);
    set_status(T(S_ST_STARTING));
    wsosd_batch_set_output(g_app.batch, g_app.out_dir, &s);
    /* уже відрендерені: показати параметри й розмір, спитати, що робити */
    if (!g_app.autostart && !queue_confirm_rerender()) {
        set_status("");
        return;
    }
    wsosd_batch_set_output(g_app.batch, g_app.out_dir, &s);   /* перерендер — з новими іменами */
    wsosd_batch_start(g_app.batch, &s, g_app.font_path, g_app.jobs);
    save_config();
    g_was_running = 1;
    queue_refresh(0);
}

/* відрізок вибраного відео: «Початок тут» / «Кінець тут» / «Усе відео» */
static void set_range(int which)
{
    wsosd_batch_item it;
    if (g_app.sel < 0 || !wsosd_batch_get(g_app.batch, g_app.sel, &it)) return;
    double t = preview_time(), a = it.start_s, b = it.end_s;
    if (which == 0) {
        a = t;
        if (b > 0 && b <= a) b = 0;
    } else if (which == 1) {
        b = t;
        if (b <= a) a = 0;
        if (preview_duration() > 0 && b >= preview_duration() - 0.05) b = 0;   /* до самого кінця */
    } else {
        a = b = 0;
    }
    wsosd_batch_set_range(g_app.batch, g_app.sel, a, b);
    preview_update_range();
    queue_refresh(0);
}

/* ------------------------------------------------------------------ */
/* перевірка кодерів у фоні                                            */
/* ------------------------------------------------------------------ */

static wsosd_encoder_info g_enc_tmp[64];
static int g_enc_tmp_n;

static DWORD WINAPI enc_probe(LPVOID arg)
{
    (void)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    g_enc_tmp_n = wsosd_encoders_list(g_enc_tmp, 64, 1);
    PostMessageW(g_app.hwnd, WM_APP_ENCODERS, 0, 0);
    return 0;
}

/* інтерактивна інструкція: app\guide\index.html поруч із програмою, у браузері за замовчуванням */
void open_guide(void)
{
    wchar_t exe[MAX_PATH * 2], path[MAX_PATH * 2 + 64];
    GetModuleFileNameW(NULL, exe, MAX_PATH * 2);
    wchar_t *sl = wcsrchr(exe, L'\\');
    if (sl) *sl = 0;
    _snwprintf(path, MAX_PATH * 2 + 64, L"%s\\guide\\index.html", exe);
    if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES &&
        (INT_PTR)ShellExecuteW(g_app.hwnd, L"open", path, NULL, NULL, SW_SHOWNORMAL) > 32)
        return;
    /* файлу немає (зібрано без нього) — онлайн-версія */
    ShellExecuteW(g_app.hwnd, L"open", L"https://asavliuk.github.io/wsosd/guide/", NULL, NULL, SW_SHOWNORMAL);
}

/* ліцензії: папка app\licenses у Провіднику; якщо її немає — сторінка ліцензії на GitHub */
void open_licenses(void)
{
    wchar_t exe[MAX_PATH * 2], path[MAX_PATH * 2 + 32];
    GetModuleFileNameW(NULL, exe, MAX_PATH * 2);
    wchar_t *sl = wcsrchr(exe, L'\\');
    if (sl) *sl = 0;
    _snwprintf(path, MAX_PATH * 2 + 32, L"%s\\licenses", exe);
    DWORD a = GetFileAttributesW(path);
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) &&
        (INT_PTR)ShellExecuteW(g_app.hwnd, L"open", path, NULL, NULL, SW_SHOWNORMAL) > 32)
        return;
    ShellExecuteW(g_app.hwnd, L"open", L"https://github.com/asavliuk/wsosd/blob/main/THIRD_PARTY.md", NULL, NULL, SW_SHOWNORMAL);
}

/* перелік робочих кодерів — один раз, у фоні */
void encoders_probe_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    HANDLE th = CreateThread(NULL, 0, enc_probe, NULL, 0, NULL);
    if (th) CloseHandle(th);
}

/* ------------------------------------------------------------------ */
/* таблиця черги: заголовки малюємо самі                               */
/* ------------------------------------------------------------------ */

static LRESULT CALLBACK list_subclass(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref)
{
    (void)id;
    (void)ref;
    if (msg == WM_DRAWITEM) {
        const DRAWITEMSTRUCT *di = (const DRAWITEMSTRUCT *)lp;
        if (di->CtlType == ODT_HEADER) {
            theme_draw_header(di);
            return TRUE;
        }
    }
    return DefSubclassProc(h, msg, wp, lp);
}

static LRESULT CALLBACK header_subclass(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref)
{
    (void)id;
    (void)ref;
    if (msg == WM_ERASEBKGND) {   /* порожнє місце праворуч від останньої колонки */
        RECT rc;
        GetClientRect(h, &rc);
        FillRect((HDC)wp, &rc, g_theme.b_panel);
        return 1;
    }
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {   /* «око» в заголовку «Файл» */
        RECT c0;
        SendMessageW(h, HDM_GETITEMRECT, 0, (LPARAM)&c0);
        int x = (short)LOWORD(lp);
        int ex = c0.left + queue_label_left();
        if (queue_eye_state() >= 0 && x >= ex && x < ex + dpi_scale(EYE_COL_W)) {
            queue_eye_all();
            return 0;
        }
    }
    if ((msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) && (short)LOWORD(lp) < queue_label_left()) {
        /* прапорець у заголовку «Файл»: позначити всі / зняти всі */
        SendMessageW(g_app.hwnd, WM_COMMAND, MAKEWPARAM(ID_CHECK_ALL, BN_CLICKED), 0);
        return 0;
    }
    if (msg == WM_PAINT) {
        /* після звичайного малювання зафарбовуємо смугу праворуч від останньої колонки */
        LRESULT r = DefSubclassProc(h, msg, wp, lp);
        int n = (int)SendMessageW(h, HDM_GETITEMCOUNT, 0, 0);
        RECT last = {0, 0, 0, 0}, rc;
        if (n > 0) SendMessageW(h, HDM_GETITEMRECT, (WPARAM)(n - 1), (LPARAM)&last);
        GetClientRect(h, &rc);
        if (last.right < rc.right) {
            rc.left = last.right;
            HDC dc = GetDC(h);
            FillRect(dc, &rc, g_theme.b_panel);
            ReleaseDC(h, dc);
        }
        return r;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

/* ------------------------------------------------------------------ */
/* створення вікна                                                     */
/* ------------------------------------------------------------------ */

#define PUSH (BS_OWNERDRAW | WS_TABSTOP)

/* ------------------------------------------------------------------ */
/* підказки при наведенні                                              */
/* ------------------------------------------------------------------ */

static HWND g_tip;
static struct { HWND h; wsosd_str s; wchar_t *w; } g_tips[64];
static int g_ntips;

static void tip_set_text(int i)
{
    free(g_tips[i].w);
    g_tips[i].w = u8_to_w(T(g_tips[i].s));
    TOOLINFOW ti;
    memset(&ti, 0, sizeof(ti));
    ti.cbSize = sizeof(ti);
    ti.hwnd = GetParent(g_tips[i].h);
    ti.uId = (UINT_PTR)g_tips[i].h;
    ti.lpszText = g_tips[i].w;
    SendMessageW(g_tip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
}

static void tip_add(HWND ctl, wsosd_str str)
{
    if (!g_tip || !ctl || g_ntips >= 64) return;
    TOOLINFOW ti;
    memset(&ti, 0, sizeof(ti));
    ti.cbSize = sizeof(ti);
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = GetParent(ctl);
    ti.uId = (UINT_PTR)ctl;
    ti.lpszText = L"";
    SendMessageW(g_tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    g_tips[g_ntips].h = ctl;
    g_tips[g_ntips].s = str;
    tip_set_text(g_ntips++);
}

static void tips_texts(void)
{
    for (int i = 0; i < g_ntips; i++) tip_set_text(i);
}

static void create_tips(void)
{
    g_tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, g_app.hwnd, NULL, g_app.inst, NULL);
    if (!g_tip) return;
    SendMessageW(g_tip, TTM_SETMAXTIPWIDTH, 0, dpi_scale(420));   /* багаторядкові підказки */
    SendMessageW(g_tip, TTM_SETDELAYTIME, TTDT_AUTOPOP, 30000);
    tip_add(ctl(ID_TAB_HOME), S_TIP_HOME);
    tip_add(ctl(ID_GUIDE), S_TIP_GUIDE);
    tip_add(ctl(ID_LICENSES), S_TIP_LICENSES);
    {
        static const wsosd_str tn[4] = {S_TIP_TRANS_NONE, S_TIP_TRANS_DISSOLVE, S_TIP_TRANS_BLACK, S_TIP_TRANS_WHITE};
        for (int i = 0; i < 4; i++) {
            tip_add(ctl(ID_TRANS_IN0 + i), tn[i]);
            tip_add(ctl(ID_TRANS_OUT0 + i), tn[i]);
        }
    }
    tip_add(ctl(ID_JOBS_LABEL), S_TIP_PARALLEL);
    tip_add(ctl(ID_JOBS), S_TIP_PARALLEL);
    tip_add(ctl(ID_FPS_LABEL), S_TIP_FPS);
    tip_add(ctl(ID_MAX_FPS), S_TIP_FPS);
    for (int i = 0; i < 4; i++) tip_add(ctl(ID_P10 + i), S_TIP_SIZES);
    tip_add(ctl(ID_PFULL), S_TIP_SIZES);
    tip_add(ctl(ID_SIZE_MB), S_TIP_CUSTOM);
    tip_add(ctl(ID_SHOT), S_TIP_SHOT);
    tip_add(ctl(ID_PLAY), S_TIP_PLAY);
    tip_add(ctl(ID_MASK_BLUR), S_TIP_MASK_BLUR);
    tip_add(ctl(ID_MASK_EDIT), S_TIP_MASK);
    tip_add(ctl(ID_ADD_FILES), S_TIP_ADD_FILES);
    tip_add(ctl(ID_ADD_FOLDER), S_TIP_ADD_FOLDER);
    tip_add(ctl(ID_REMOVE), S_TIP_REMOVE);
    tip_add(ctl(ID_OPEN_RESULT), S_TIP_OPEN_RESULT);
    tip_add(ctl(ID_OUT_DIR), S_TIP_OUT_DIR);
    tip_add(ctl(ID_OUT_BROWSE), S_TIP_BROWSE);
    tip_add(g_app.start, S_TIP_START);
    tip_add(ctl(ID_RANGE_START), S_TIP_RANGE_START);
    tip_add(ctl(ID_RANGE_END), S_TIP_RANGE_END);
    tip_add(ctl(ID_RANGE_CLEAR), S_TIP_RANGE_CLEAR);
    tip_add(ctl(ID_MASK_CLEAR), S_TIP_MASK_CLEAR);
    tip_add(ctl(ID_FAST_OSD), S_TIP_FAST_OSD);
    /* на заголовок списку, а не на весь список — щоб не заважало клацати по рядках */
    tip_add((HWND)SendMessageW(g_app.list, LVM_GETHEADER, 0, 0), S_TIP_QUEUE);
    tip_add(g_app.time_bar, S_TIP_TRIM);
    /* кнопки вікна налаштувань */
    tip_add(ctl(ID_FONT_AUTO), S_TIP_FONT_AUTO);
    for (int i = 1; i < 4; i++) tip_add(ctl(ID_FONT_AUTO + i), S_TIP_FONT_FC);
    tip_add(ctl(ID_FONT_OTHER), S_TIP_FONT_OTHER);
    tip_add(ctl(ID_FONT_FILE), S_TIP_FONT_FILE);
    tip_add(ctl(ID_FONT_FOLDER), S_TIP_FONT_FOLDER);
    tip_add(ctl(ID_CENTER), S_TIP_CENTER);
    tip_add(ctl(ID_RESET_TIME), S_TIP_RESET_TIME);
    tip_add(ctl(ID_CHROMA), S_TIP_CHROMA);
    tip_add(ctl(ID_LOGO_BROWSE), S_TIP_LOGO_PICK);
    tip_add(ctl(ID_LOGO_CLEAR), S_TIP_LOGO_CLEAR);
    tip_add(ctl(ID_INTRO_BROWSE), S_TIP_INTRO_PICK);
    tip_add(ctl(ID_INTRO_CLEAR), S_TIP_INTRO_CLEAR);
    tip_add(ctl(ID_OUTRO_BROWSE), S_TIP_INTRO_PICK);
    tip_add(ctl(ID_OUTRO_CLEAR), S_TIP_INTRO_CLEAR);
}

static void create_controls(void)
{
    HWND h = g_app.hwnd;
    /* 0..4 — у цьому порядку, layout() звертається до них за номером */
    add_ctrl(-1, WC_BUTTONW, S_ADD_FILES, PUSH, ID_ADD_FILES, 0, 0, 1, 1);                     /* 0 */
    add_ctrl(-1, WC_BUTTONW, S_ADD_FOLDER, PUSH, ID_ADD_FOLDER, 0, 0, 1, 1);                   /* 1 */
    add_ctrl(-1, WC_BUTTONW, S_START, PUSH, ID_START, 0, 0, 1, 1);                             /* 2 */
    g_app.start = g_app.ctrls[2].hwnd;
    set_kind(g_app.start, CTRL_START);

    g_app.list = add_ctrl(-1, WC_LISTVIEWW, S_COUNT,
                          LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL | LVS_EDITLABELS | WS_BORDER | WS_TABSTOP,
                          ID_QUEUE, 0, 0, 1, 1);
    SendMessageW(g_app.list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                 LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP | LVS_EX_LABELTIP);
    for (int i = 0; i < N_COLS; i++) {
        LVCOLUMNW col;
        memset(&col, 0, sizeof(col));
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.cx = 80;
        col.pszText = L"";
        SendMessageW(g_app.list, LVM_INSERTCOLUMNW, (WPARAM)i, (LPARAM)&col);
    }
    SetWindowSubclass(g_app.list, list_subclass, 1, 0);
    SetWindowSubclass((HWND)SendMessageW(g_app.list, LVM_GETHEADER, 0, 0), header_subclass, 2, 0);
    add_ctrl(-1, WC_BUTTONW, S_REMOVE, PUSH, ID_REMOVE, 0, 0, 1, 1);
    add_ctrl(-1, WC_BUTTONW, S_M_SHOW, PUSH, ID_OPEN_RESULT, 0, 0, 1, 1);   /* готовий результат у Провіднику */
    g_app.total = add_ctrl(-1, WC_STATICW, S_COUNT, SS_OWNERDRAW, ID_TOTAL, 0, 0, 1, 1);

    g_app.preview = add_ctrl(-1, L"WsosdPreview", S_COUNT, WS_TABSTOP, ID_PREVIEW, 0, 0, 1, 1);
    g_app.time_bar = add_ctrl(-1, L"WsosdTrim", S_COUNT, WS_TABSTOP, ID_TIME, 0, 0, 1, 1);   /* стрічка підрізки */
    add_ctrl(-1, WC_STATICW, S_COUNT, SS_RIGHT | SS_CENTERIMAGE, ID_TIME_LABEL, 0, 0, 1, 1);
    set_kind(add_ctrl(-1, WC_STATICW, S_COUNT, SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, ID_TELEMETRY, 0, 0, 1, 1),
             CTRL_DIM);
    add_ctrl(-1, WC_BUTTONW, S_RANGE_START, PUSH, ID_RANGE_START, 0, 0, 1, 1);
    add_ctrl(-1, WC_BUTTONW, S_RANGE_END, PUSH, ID_RANGE_END, 0, 0, 1, 1);
    add_ctrl(-1, WC_BUTTONW, S_RANGE_CLEAR, PUSH, ID_RANGE_CLEAR, 0, 0, 1, 1);
    add_ctrl(-1, WC_STATICW, S_COUNT, SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, ID_RANGE_LABEL, 0, 0, 1, 1);
    add_ctrl(-1, WC_BUTTONW, S_EDIT_MASK, BS_AUTOCHECKBOX | WS_TABSTOP, ID_MASK_EDIT, 0, 0, 1, 1);
    add_ctrl(-1, WC_BUTTONW, S_CLEAR_MASK, PUSH, ID_MASK_CLEAR, 0, 0, 1, 1);
    add_ctrl(-1, WC_BUTTONW, S_FAST_OSD, BS_AUTOCHECKBOX | WS_TABSTOP, ID_FAST_OSD, 0, 0, 1, 1);
    add_ctrl(-1, WC_BUTTONW, S_MASK_BLUR, BS_AUTOCHECKBOX | WS_TABSTOP, ID_MASK_BLUR, 0, 0, 1, 1);
    add_ctrl(-1, WC_BUTTONW, S_SHOT, PUSH, ID_SHOT, 0, 0, 1, 1);
    set_kind(add_ctrl(-1, WC_BUTTONW, S_COUNT, PUSH, ID_PLAY, 0, 0, 1, 1), CTRL_PLAY);
    set_kind(add_ctrl(-1, WC_STATICW, S_COUNT, SS_RIGHT | SS_CENTERIMAGE | SS_ENDELLIPSIS, ID_INFO, 0, 0, 1, 1),
             CTRL_DIM);
    SendMessageW(GetDlgItem(h, ID_MASK_EDIT), BM_SETCHECK, g_app.mask_edit ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(GetDlgItem(h, ID_FAST_OSD), BM_SETCHECK, g_app.fast_osd ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(GetDlgItem(h, ID_MASK_BLUR), BM_SETCHECK, g_app.s.mask_blur ? BST_CHECKED : BST_UNCHECKED, 0);

    g_app.status = add_ctrl(-1, WC_STATICW, S_COUNT, SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, ID_STATUS, 0, 0, 1, 1);
    set_kind(g_app.status, CTRL_DIM);

    settings_create();
    /* «Паралельно» — на вкладці «Кодування» */
    SendMessageW(ctl(ID_JOBS_SPIN), UDM_SETBUDDY, (WPARAM)ctl(ID_JOBS), 0);
    SendMessageW(ctl(ID_JOBS_SPIN), UDM_SETRANGE32, 1, 8);
    SendMessageW(ctl(ID_JOBS_SPIN), UDM_SETPOS32, 0, g_app.jobs);
    setwnd_create();   /* вікно налаштувань: мова, вигляд, кодування */
    create_tips();
    /* шрифт OSD (елементи — на вкладці OSD) */
    g_app.updating_ui++;
    set_text_u8(ctl(ID_FONT), wsosd_font_is_builtin(g_app.font_path) ? "" : g_app.font_path);
    g_app.updating_ui--;
    update_font_buttons();
    apply_fonts();
    apply_texts();
    settings_to_ui();
    settings_show_tab(g_app.shot_tab);
    theme_apply(g_app.theme_mode);
    set_status(T(S_READY));
}

/* ------------------------------------------------------------------ */
/* обробка повідомлень                                                 */
/* ------------------------------------------------------------------ */

static void on_command(HWND h, WPARAM wp, LPARAM lp)
{
    int id = LOWORD(wp), code = HIWORD(wp);
    if (id >= ID_M_OPEN && id <= ID_M_MASK_ALL) {
        queue_menu_command(id);
        return;
    }
    if (id >= ID_TAB0 && id < ID_TAB0 + N_VTABS) {   /* повторний клік по вкладці — сховати панель */
        int t = k_vtabs[id - ID_TAB0];
        settings_show_tab(t == g_app.cur_tab ? -1 : t);
        return;
    }
    if (id == ID_TAB_HOME) {
        settings_show_tab(-1);
        return;
    }
    if (id == ID_SET_LANG || id == ID_SET_THEME) {   /* вкладка «Програма» */
        if (code == CBN_SELCHANGE && !g_app.updating_ui) {
            int v = (int)SendMessageW(ctl(id), CB_GETCURSEL, 0, 0);
            if (id == ID_SET_LANG) PostMessageW(h, WM_COMMAND, MAKEWPARAM(ID_M_LANG0 + (v == LANG_UK), 0), 0);
            else PostMessageW(h, WM_COMMAND, MAKEWPARAM(ID_M_THEME0 + v, 0), 0);
        }
        return;
    }
    switch (id) {
    case ID_ADD_FILES: {
        char **paths;
        int n;
        if (pick_files(h, &paths, &n)) {
            for (int i = 0; i < n; i++) add_path(paths[i]);
            free_paths(paths, n);
        }
        return;
    }
    case ID_ADD_FOLDER: {
        char dir[1024] = "";
        if (pick_folder(h, T(S_ADD_FOLDER), dir, sizeof(dir))) add_path(dir);
        return;
    }
    case ID_REMOVE: {
        /* позначені файли (якщо їх кілька) — прибрати всі, спитавши; інакше — вибраний */
        int n = wsosd_batch_count(g_app.batch), nc = 0;
        wsosd_batch_item it;
        for (int i = 0; i < n; i++) nc += wsosd_batch_get(g_app.batch, i, &it) && it.checked;
        if (nc > 1) {
            char q[256];
            snprintf(q, sizeof(q), T(S_ASK_REMOVE_CHECKED), nc);
            wchar_t *w = u8_to_w(q);
            int r = MessageBoxW(h, w, L"UA_OSD", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
            free(w);
            if (r != IDYES) return;
            preview_select(-1);
            for (int i = n - 1; i >= 0; i--)
                if (wsosd_batch_get(g_app.batch, i, &it) && it.checked && it.state != WSOSD_JOB_RUNNING)
                    wsosd_batch_remove(g_app.batch, i);
            queue_refresh(1);
            int c = wsosd_batch_count(g_app.batch);
            if (c > 0) ListView_SetItemState(g_app.list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            preview_select(c > 0 ? 0 : -1);
            return;
        }
        if (g_app.sel >= 0) {
            wsosd_batch_remove(g_app.batch, g_app.sel);
            queue_refresh(1);
            int c = wsosd_batch_count(g_app.batch);
            int s = g_app.sel < c ? g_app.sel : c - 1;
            if (s >= 0) ListView_SetItemState(g_app.list, s, LVIS_SELECTED, LVIS_SELECTED);
            preview_select(s);
        }
        return;
    }
    case ID_LICENSES:
        open_licenses();
        return;
    case ID_GUIDE:
        open_guide();
        return;
    case ID_UPD_CHECK:
        update_check(1);
        return;
    case ID_UPD_AUTO:
        g_app.upd_auto = SendMessageW(ctl(ID_UPD_AUTO), BM_GETCHECK, 0, 0) == BST_CHECKED;
        save_config();
        return;
    case ID_CHECK_ALL:   /* прапорець у заголовку: позначити всі / зняти всі позначки */
        queue_check_all(queue_check_state() != 2);
        update_check_all_btn();
        return;
    case ID_OUT_BROWSE:
        if (pick_folder(h, T(S_OUTPUT_DIR), g_app.out_dir, sizeof(g_app.out_dir)))
            set_text_u8(ctl(ID_OUT_DIR), g_app.out_dir);
        return;
    case ID_OUT_DIR:
        if (code == EN_CHANGE) get_text_u8(ctl(ID_OUT_DIR), g_app.out_dir, sizeof(g_app.out_dir));
        return;
    case ID_JOBS:
        if (code == EN_CHANGE) {
            char b[16];
            get_text_u8(ctl(ID_JOBS), b, sizeof(b));
            int j = atoi(b);
            if (j >= 1 && j <= 8) g_app.jobs = j;
        }
        return;
    case ID_START:
        start_or_stop();
        return;
    case ID_RANGE_START: set_range(0); return;
    case ID_RANGE_END:   set_range(1); return;
    case ID_RANGE_CLEAR: set_range(2); return;
    case ID_PLAY:
        preview_play_toggle();
        return;
    case ID_SHOT:
        preview_screenshot();
        return;
    case ID_MASK_BLUR:
        g_app.s.mask_blur = SendMessageW(GetDlgItem(h, ID_MASK_BLUR), BM_GETCHECK, 0, 0) == BST_CHECKED;
        mask_store();
        if (g_app.s.mask_blur && !g_app.mask_edit) {   /* одразу показати сітку, щоб вибрати комірки */
            g_app.mask_edit = 1;
            SendMessageW(GetDlgItem(h, ID_MASK_EDIT), BM_SETCHECK, BST_CHECKED, 0);
        }
        InvalidateRect(g_app.preview, NULL, FALSE);
        preview_request();
        return;
    case ID_MASK_EDIT:
        g_app.mask_edit = SendMessageW(GetDlgItem(h, ID_MASK_EDIT), BM_GETCHECK, 0, 0) == BST_CHECKED;
        InvalidateRect(g_app.preview, NULL, FALSE);
        return;
    case ID_FAST_OSD:
        g_app.fast_osd = SendMessageW(GetDlgItem(h, ID_FAST_OSD), BM_GETCHECK, 0, 0) == BST_CHECKED;
        preview_request();
        return;
    case ID_MASK_CLEAR:
        memset(g_app.s.mask, 0, sizeof(g_app.s.mask));
        mask_store();
        InvalidateRect(g_app.preview, NULL, FALSE);
        preview_request();
        return;
    case ID_GEAR:
        setwnd_show();
        return;
    case ID_M_LANG0:
    case ID_M_LANG1:
        g_app.lang = id - ID_M_LANG0;
        i18n_set((wsosd_lang)g_app.lang);
        apply_texts();
        setwnd_texts();
        tips_texts();
        set_status(T(S_READY));
        save_config();
        return;
    case ID_M_THEME0:
    case ID_M_THEME1:
    case ID_M_THEME2:
        g_app.theme_mode = id - ID_M_THEME0;
        theme_apply(g_app.theme_mode);
        setwnd_texts();
        save_config();
        return;
    case ID_TRANS_IN0: case ID_TRANS_IN0 + 1: case ID_TRANS_IN0 + 2: case ID_TRANS_IN0 + 3:
    case ID_TRANS_OUT0: case ID_TRANS_OUT0 + 1: case ID_TRANS_OUT0 + 2: case ID_TRANS_OUT0 + 3:
        if (id < ID_TRANS_OUT0) g_app.s.join_transition = id - ID_TRANS_IN0;
        else g_app.s.join_transition_out = id - ID_TRANS_OUT0;
        trans_buttons_update();
        save_config();
        return;
    case ID_FONT_OTHER:
        if (code == CBN_SELCHANGE && !g_app.updating_ui) {
            int v = (int)SendMessageW(ctl(ID_FONT_OTHER), CB_GETCURSEL, 0, 0);
            if (v > 0 && v < N_OTHER_FC) snprintf(g_app.font_path, sizeof(g_app.font_path), "%s", k_other_fc[v][0]);
            else snprintf(g_app.font_path, sizeof(g_app.font_path), "%s", k_builtin[0]);
            g_app.updating_ui++;
            SetWindowTextW(ctl(ID_FONT), L"");
            g_app.updating_ui--;
            update_font_buttons();
            preview_request();
        }
        return;
    case ID_FONT_AUTO:
    case ID_FONT_BF:
    case ID_FONT_INAV:
    case ID_FONT_ARDU:
        g_app.font_builtin = id - ID_FONT_AUTO;
        snprintf(g_app.font_path, sizeof(g_app.font_path), "%s", k_builtin[g_app.font_builtin]);
        g_app.updating_ui++;
        SetWindowTextW(ctl(ID_FONT), L"");
        g_app.updating_ui--;
        update_font_buttons();
        preview_request();
        return;
    case ID_FONT:
        if (code == EN_CHANGE && !g_app.updating_ui) {
            char b[1024];
            get_text_u8(ctl(ID_FONT), b, sizeof(b));
            if (b[0]) snprintf(g_app.font_path, sizeof(g_app.font_path), "%s", b);
            else snprintf(g_app.font_path, sizeof(g_app.font_path), "%s", k_builtin[g_app.font_builtin]);
            update_font_buttons();
            preview_request();
        }
        return;
    case ID_FONT_FILE: {
        char b[1024] = "";
        if (pick_png(h, b, sizeof(b))) set_text_u8(ctl(ID_FONT), b);
        return;
    }
    case ID_FONT_FOLDER: {
        char b[1024] = "";
        if (pick_folder(h, T(S_FONT), b, sizeof(b))) set_text_u8(ctl(ID_FONT), b);
        return;
    }
    }
    settings_command(h, wp, lp);
}

/* ------------------------------------------------------------------ */
/* рядки черги (кольори прапора): позначені — блідо-жовті; рендер — смуга прогресу */
/* (як у торент-клієнті); готові — жовті, відрізане підрізкою — блакитне; помилка — червоне */
/* ------------------------------------------------------------------ */

static void fill_c(HDC dc, int l, int t, int r, int b, COLORREF c)
{
    if (r <= l) return;
    RECT x = {l, t, r, b};
    HBRUSH br = CreateSolidBrush(c);
    FillRect(dc, &x, br);
    DeleteObject(br);
}

/* гарячі клавіші-літери не перехоплюємо, коли друкують у полі, і з Ctrl/Alt */
static int hotkey_blocked(HWND w)
{
    if (GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0) return 1;
    if (GetAncestor(w, GA_ROOT) != g_app.hwnd) return 1;   /* вікно налаштувань, діалоги */
    wchar_t cls[32];
    if (!GetClassNameW(w, cls, 32)) return 0;
    if (!_wcsicmp(cls, L"Edit") || !_wcsicmp(cls, L"ComboBox")) return 1;
    if (!_wcsicmp(cls, WC_LISTVIEWW) && ListView_GetEditControl(w)) return 1;   /* перейменування */
    return 0;
}

static void press(HWND h, int id)
{
    SendMessageW(h, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), (LPARAM)GetDlgItem(h, id));
}

static void toggle(HWND h, int id)
{
    HWND c = GetDlgItem(h, id);
    if (!IsWindowEnabled(c)) return;
    SendMessageW(c, BM_SETCHECK, SendMessageW(c, BM_GETCHECK, 0, 0) == BST_CHECKED ? BST_UNCHECKED : BST_CHECKED, 0);
    press(h, id);
}

/* гарячі клавіші головного вікна (усі вказані в підказках кнопок) */
static int handle_hotkey(HWND h, const MSG *m)
{
    WPARAM k = m->wParam;
    int ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    if (GetAncestor(m->hwnd, GA_ROOT) != h) return 0;   /* вікно налаштувань, діалоги */
    if (k == VK_F12) { preview_screenshot(); return 1; }
    if (k == VK_F1) { open_guide(); return 1; }
    if (k == VK_F5 || (ctrl && k == VK_RETURN)) { press(h, ID_START); return 1; }
    if (ctrl && k == 'O') { press(h, shift ? ID_ADD_FOLDER : ID_ADD_FILES); return 1; }
    if (ctrl && k == VK_OEM_COMMA) { setwnd_show(); return 1; }
    if (hotkey_blocked(m->hwnd)) return 0;
    switch (k) {
    case VK_SPACE: {   /* грати / пауза (на кнопці чи прапорці пробіл лишається їхнім) */
        wchar_t cls[32] = L"";
        GetClassNameW(m->hwnd, cls, 32);
        if (!_wcsicmp(cls, L"Button")) return 0;
        preview_play_toggle();
        return 1;
    }
    case 'I': press(h, ID_RANGE_START); return 1;   /* як у відеоредакторах */
    case 'O': press(h, ID_RANGE_END); return 1;
    case 'X': press(h, ID_RANGE_CLEAR); return 1;
    case 'M': toggle(h, ID_MASK_EDIT); return 1;
    case 'B': toggle(h, ID_MASK_BLUR); return 1;
    case 'F': toggle(h, ID_FAST_OSD); return 1;
    }
    return 0;
}

static int g_sel_row;   /* рядок, що малюється, вибраний */

/* колір стану на вибраному рядку змішуємо з сірим */
static COLORREF sel_mix(COLORREF c)
{
    if (!g_sel_row) return c;
    COLORREF g = g_theme.dark ? RGB(78, 78, 82) : RGB(170, 170, 170);
    return RGB((GetRValue(c) + GetRValue(g)) / 2, (GetGValue(c) + GetGValue(g)) / 2, (GetBValue(c) + GetBValue(g)) / 2);
}

/* «око»: розплющене — комірки діють; закрите (тьмяне, перекреслене) — вимкнені */
static void draw_eye(HDC dc, int cx, int cy, int on, COLORREF col)
{
    int ew = dpi_scale(9), eh = dpi_scale(5), pr = dpi_scale(2);
    HPEN pen = CreatePen(PS_SOLID, dpi_scale(1), col);
    HBRUSH pb = CreateSolidBrush(col);
    HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, pb);
    POINT up[4] = {{cx - ew, cy}, {cx - ew / 2, cy - eh * 3 / 2}, {cx + ew / 2, cy - eh * 3 / 2}, {cx + ew, cy}};
    POINT dn[4] = {{cx - ew, cy}, {cx - ew / 2, cy + eh * 3 / 2}, {cx + ew / 2, cy + eh * 3 / 2}, {cx + ew, cy}};
    PolyBezier(dc, up, 4);
    PolyBezier(dc, dn, 4);
    Ellipse(dc, cx - pr, cy - pr, cx + pr + 1, cy + pr + 1);
    if (!on) {   /* перекреслене */
        HPEN p2 = CreatePen(PS_SOLID, dpi_scale(2), col);
        SelectObject(dc, p2);
        MoveToEx(dc, cx - ew + 1, cy + eh + 1, NULL);
        LineTo(dc, cx + ew - 1, cy - eh - 1);
        SelectObject(dc, pen);
        DeleteObject(p2);
    }
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(pen);
    DeleteObject(pb);
}

/* прапорець у стилі програми: порожній, «—» (частково) або галочка */
void draw_check_box(HDC dc, int x, int y, int st)
{
    int sz = dpi_scale(13);
    RECT b = {x, y, x + sz, y + sz};
    fill_c(dc, b.left, b.top, b.right, b.bottom, st == 2 ? g_theme.accent : g_theme.edit_bg);
    HBRUSH fr = CreateSolidBrush(st == 2 ? g_theme.accent : g_theme.text_dim);
    FrameRect(dc, &b, fr);
    DeleteObject(fr);
    if (st == 1) {
        fill_c(dc, x + dpi_scale(3), y + sz / 2 - 1, x + sz - dpi_scale(3), y + sz / 2 + 1, g_theme.text);
    } else if (st == 2) {
        HPEN p = CreatePen(PS_SOLID, dpi_scale(2), RGB(255, 255, 255));
        HGDIOBJ op = SelectObject(dc, p);
        MoveToEx(dc, x + dpi_scale(3), y + sz / 2, NULL);
        LineTo(dc, x + sz / 2 - 1, y + sz - dpi_scale(4));
        LineTo(dc, x + sz - dpi_scale(3), y + dpi_scale(3));
        SelectObject(dc, op);
        DeleteObject(p);
    }
}

/* ліва межа тексту першої колонки (після системного прапорця) — щоб заголовок збігався з рядками */
static int g_lab_left = -1;

int queue_label_left(void)
{
    if (g_lab_left < 0 && ListView_GetItemCount(g_app.list) > 0) {
        RECT l0;
        ListView_GetSubItemRect(g_app.list, 0, 0, LVIR_LABEL, &l0);
        g_lab_left = l0.left;
    }
    return g_lab_left >= 0 ? g_lab_left : dpi_scale(20);
}


/* розкладка першої колонки: «око» — окремою колонкою одразу після прапорця, далі назва файлу */
static void row_file_layout(HDC dc, int row, const wsosd_batch_item *it, RECT *text, RECT *eye)
{
    (void)dc;
    (void)it;
    RECT lab;
    ListView_GetSubItemRect(g_app.list, row, 0, LVIR_LABEL, &lab);
    g_lab_left = lab.left;
    *text = lab;
    SetRect(eye, lab.left, lab.top, lab.left + dpi_scale(EYE_COL_W), lab.bottom);
    text->left = eye->right + dpi_scale(2);
}

static void draw_row_content(HDC dc, int row, const wsosd_batch_item *it)
{
    HGDIOBJ of = SelectObject(dc, (HFONT)SendMessageW(g_app.list, WM_GETFONT, 0, 0));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, g_theme.text);
    RECT lab, eye;
    row_file_layout(dc, row, it, &lab, &eye);
    /* прапорець — у місці системного (там його й клацають) */
    RECT full;
    ListView_GetItemRect(g_app.list, row, &full, LVIR_BOUNDS);
    RECT l0;
    ListView_GetSubItemRect(g_app.list, row, 0, LVIR_LABEL, &l0);
    int sz = dpi_scale(13);
    draw_check_box(dc, full.left + (l0.left - full.left - sz) / 2, (full.top + full.bottom - sz) / 2, it->checked ? 2 : 0);
    for (int c = 0; c < N_COLS; c++) {
        wchar_t t[600];
        ListView_GetItemText(g_app.list, row, c, t, 600);
        RECT r;
        if (c == 0) r = lab;
        else {
            ListView_GetSubItemRect(g_app.list, row, c, LVIR_LABEL, &r);
            r.left += dpi_scale(6);
            r.right -= dpi_scale(2);
        }
        DrawTextW(dc, t, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    {
        /* сховані комірки є: розплющене — діють, перекреслене — вимкнені; немає — ледь помітне */
        int has = mask_any();
        COLORREF faint = RGB((GetRValue(g_theme.text_dim) + GetRValue(g_theme.edit_bg) * 2) / 3,
                             (GetGValue(g_theme.text_dim) + GetGValue(g_theme.edit_bg) * 2) / 3,
                             (GetBValue(g_theme.text_dim) + GetBValue(g_theme.edit_bg) * 2) / 3);
        draw_eye(dc, (eye.left + eye.right) / 2, (eye.top + eye.bottom) / 2, !has || !it->mask_off,
                 !has ? faint : (it->mask_off ? g_theme.text_dim : g_theme.text));
    }
    SelectObject(dc, of);
}

/* клік по «оку» у рядку: увімкнути / вимкнути комірки цього файлу */
static int eye_hit(int row, POINT pt)
{
    wsosd_batch_item it;
    if (row < 0 || !wsosd_batch_get(g_app.batch, row, &it)) return 0;
    HDC dc = GetDC(g_app.list);
    RECT t, e;
    row_file_layout(dc, row, &it, &t, &e);
    ReleaseDC(g_app.list, dc);
    return mask_any() && PtInRect(&e, pt);
}

static void eye_toggle(int row)
{
    wsosd_batch_item it;
    if (!wsosd_batch_get(g_app.batch, row, &it)) return;
    wsosd_batch_set_mask_on(g_app.batch, row, it.mask_off);
    ListView_RedrawItems(g_app.list, row, row);
    InvalidateRect((HWND)SendMessageW(g_app.list, LVM_GETHEADER, 0, 0), NULL, FALSE);
    if (row == g_app.sel) {
        g_app.mask_off = !it.mask_off;
        preview_request();
    }
}

/* «око» в заголовку: стан по всіх файлах зі схованими комірками (-1 — таких немає, 0 — всі вимкнені,
 * 1 — частина, 2 — всі ввімкнені) */
int queue_eye_state(void)
{
    int n = wsosd_batch_count(g_app.batch), with = 0, on = 0;
    wsosd_batch_item it;
    for (int i = 0; i < n; i++)
        if (mask_any() && wsosd_batch_get(g_app.batch, i, &it)) {
            with++;
            on += !it.mask_off;
        }
    return with == 0 ? -1 : (on == 0 ? 0 : (on == with ? 2 : 1));
}

void queue_eye_all(void)
{
    int st = queue_eye_state(), n = wsosd_batch_count(g_app.batch);
    if (st < 0) return;
    for (int i = 0; i < n; i++) wsosd_batch_set_mask_on(g_app.batch, i, st == 0);
    g_app.mask_off = st != 0 && g_app.sel >= 0;
    if (g_app.sel >= 0) {
        wsosd_batch_item it;
        if (wsosd_batch_get(g_app.batch, g_app.sel, &it)) g_app.mask_off = it.mask_off;
    }
    InvalidateRect(g_app.list, NULL, FALSE);
    InvalidateRect((HWND)SendMessageW(g_app.list, LVM_GETHEADER, 0, 0), NULL, FALSE);
    preview_request();
}

void header_draw_eye(HDC dc, const RECT *col)
{
    int st = queue_eye_state();
    COLORREF c = st < 0 ? g_theme.text_dim : (st == 2 ? g_theme.text : g_theme.text_dim);
    draw_eye(dc, col->left + queue_label_left() + dpi_scale(EYE_COL_W) / 2, (col->top + col->bottom) / 2, st != 0, c);
}

static LRESULT queue_customdraw(NMLVCUSTOMDRAW *cd)
{
    DWORD st = cd->nmcd.dwDrawStage;
    if (st == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    int row = (int)cd->nmcd.dwItemSpec;
    if (st == CDDS_ITEMPREPAINT) {
        wsosd_batch_item it;
        if (!wsosd_batch_get(g_app.batch, row, &it)) return CDRF_DODEFAULT;
        const int dark = g_theme.dark;
        const COLORREF pale = dark ? RGB(70, 62, 26) : RGB(255, 245, 200);       /* позначено */
        const COLORREF yellow = dark ? RGB(130, 106, 0) : RGB(255, 213, 0);      /* готово (жовтий прапора) */
        const COLORREF yellow_hi = dark ? RGB(200, 165, 0) : RGB(230, 180, 0);
        const COLORREF blue = dark ? RGB(0, 70, 140) : RGB(140, 195, 245);       /* відрізано (блакитний) */
        const COLORREF red = dark ? RGB(150, 38, 38) : RGB(245, 150, 150);   /* помилка */
        RECT r;
        ListView_GetItemRect(g_app.list, row, &r, LVIR_BOUNDS);
        HDC dc = cd->nmcd.hdc;
        /* вибраний рядок — сірий; кольори стану на ньому лише притемнюються */
        g_sel_row = ListView_GetItemState(g_app.list, row, LVIS_SELECTED) != 0;
        fill_c(dc, r.left, r.top, r.right, r.bottom, g_sel_row ? (dark ? RGB(78, 78, 82) : RGB(205, 205, 205)) : g_theme.edit_bg);
        /* відрізок вибраного часу на шкалі рядка */
        double dur = it.info.duration_s > 0 ? it.info.duration_s : 0;
        int w = r.right - r.left, xa = r.left, xb = r.right;
        if (dur > 0 && (it.start_s > 0 || it.end_s > 0)) {
            xa = r.left + (int)(w * it.start_s / dur);
            xb = r.left + (int)(w * (it.end_s > 0 ? it.end_s : dur) / dur);
        }
        if (it.state == WSOSD_JOB_RUNNING) {
            /* поза відрізком — блакитним (не обробляється), в межах — прогрес жовтим */
            fill_c(dc, r.left, r.top, xa, r.bottom, sel_mix(blue));
            fill_c(dc, xb, r.top, r.right, r.bottom, sel_mix(blue));
            int xp = xa + (int)((xb - xa) * it.progress.progress);
            fill_c(dc, xa, r.top, xp, r.bottom, sel_mix(yellow));
            fill_c(dc, xa, r.bottom - dpi_scale(3), xp, r.bottom, sel_mix(yellow_hi));   /* яскрава смужка внизу */
        } else if (it.state == WSOSD_JOB_DONE) {
            fill_c(dc, r.left, r.top, xa, r.bottom, sel_mix(blue));     /* відрізано на початку */
            fill_c(dc, xa, r.top, xb, r.bottom, sel_mix(yellow));       /* оброблено */
            fill_c(dc, xb, r.top, r.right, r.bottom, sel_mix(blue));    /* відрізано в кінці */
        } else if (it.state == WSOSD_JOB_FAILED) {
            fill_c(dc, r.left, r.top, r.right, r.bottom, sel_mix(red));
        } else if (it.checked) {
            fill_c(dc, r.left, r.top, r.right, r.bottom, sel_mix(pale));   /* позначено для рендеру */
        }
        /* увесь рядок малюємо самі (прапорець, текст, «око») і не даємо темі Windows нічого
         * домальовувати: інакше підсвічування вибору/наведення зафарбовує рядок і текст зникає */
        draw_row_content(dc, row, &it);
        return CDRF_SKIPDEFAULT;
    }
    return CDRF_DODEFAULT;
}

static LRESULT on_notify(NMHDR *nh)
{
    if (nh->idFrom == ID_QUEUE && nh->code == NM_CUSTOMDRAW) {
        return queue_customdraw((NMLVCUSTOMDRAW *)nh);
    }
    if (nh->code == NM_CUSTOMDRAW && nh->idFrom >= ID_LOGO_ON && nh->idFrom < ID_INTRO) {
        return theme_trackbar_customdraw((NMCUSTOMDRAW *)nh);   /* повзунки вкладки «Лого» */
    } else if (nh->idFrom == ID_QUEUE && nh->code == LVN_ITEMCHANGED) {
        NMLISTVIEW *lv = (NMLISTVIEW *)nh;
        queue_on_item_changed(lv);
        if ((lv->uChanged & LVIF_STATE) && (lv->uNewState & LVIS_SELECTED) && !(lv->uOldState & LVIS_SELECTED))
            preview_select(lv->iItem);
    } else if (nh->idFrom == ID_QUEUE && nh->code == NM_RCLICK) {
        NMITEMACTIVATE *ia = (NMITEMACTIVATE *)nh;
        DWORD pos = GetMessagePos();
        if (ia->iItem >= 0) preview_select(ia->iItem);
        queue_context_menu(ia->iItem, (short)LOWORD(pos), (short)HIWORD(pos));
    } else if (nh->idFrom == ID_QUEUE && nh->code == LVN_KEYDOWN) {
        queue_on_key(((NMLVKEYDOWN *)nh)->wVKey);
    } else if (nh->idFrom == ID_QUEUE && (nh->code == LVN_BEGINLABELEDITW || nh->code == LVN_ENDLABELEDITW)) {
        return queue_on_label_edit(nh);
    } else if ((nh->code == HDN_BEGINTRACKW || nh->code == HDN_BEGINTRACKA || nh->code == HDN_DIVIDERDBLCLICKW ||
                nh->code == HDN_DIVIDERDBLCLICKA) && ((NMHEADERW *)nh)->iItem == N_COLS - 1) {
        return TRUE;   /* правий край таблиці зафіксований */
    } else if (nh->code == HDN_ENDTRACKW || nh->code == HDN_ENDTRACKA) {
        if (GetParent(nh->hwndFrom) == g_app.list) PostMessageW(g_app.hwnd, WM_APP_FITCOLS, 0, 0);
    } else if (nh->idFrom == ID_QUEUE && nh->code == NM_CLICK) {
        NMITEMACTIVATE *ia = (NMITEMACTIVATE *)nh;
        if (eye_hit(ia->iItem, ia->ptAction)) eye_toggle(ia->iItem);
    } else if (nh->idFrom == ID_QUEUE && nh->code == NM_DBLCLK) {
        /* подвійний клік — поставити або зняти позначку (сам прапорець перемикається одинарним) */
        NMITEMACTIVATE *ia = (NMITEMACTIVATE *)nh;
        if (eye_hit(ia->iItem, ia->ptAction)) return 0;   /* це був клік по «оку» */
        LVHITTESTINFO ht;
        memset(&ht, 0, sizeof(ht));
        ht.pt = ia->ptAction;
        ListView_SubItemHitTest(g_app.list, &ht);
        wsosd_batch_item it;
        if (ia->iItem >= 0 && !(ht.flags & LVHT_ONITEMSTATEICON) && wsosd_batch_get(g_app.batch, ia->iItem, &it)) {
            wsosd_batch_set_checked(g_app.batch, ia->iItem, !it.checked);
            queue_refresh(0);
        }
    }
    return 0;
}

static void on_drop(HDROP drop)
{
    UINT n = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
    for (UINT i = 0; i < n; i++) {
        UINT len = DragQueryFileW(drop, i, NULL, 0);
        wchar_t *w = (wchar_t *)malloc(sizeof(wchar_t) * (len + 1));
        if (!w) continue;
        DragQueryFileW(drop, i, w, len + 1);
        char *u = w_to_u8(w);
        const char *ext = u ? wsosd_path_ext(u) : "";
        static const char *imgs[] = {".png", ".svg", ".gif", ".psd", ".jpg", ".jpeg", ".bmp", ".tga"};
        int is_img = 0;
        for (size_t k = 0; k < sizeof(imgs) / sizeof(imgs[0]); k++) if (!wsosd_strcasecmp(ext, imgs[k])) is_img = 1;
        if (u && is_img) {
            /* картинка — це лого: вмикаємо й показуємо вкладку «Лого» */
            g_app.s.logo_enable = 1;
            snprintf(g_app.s.logo_path, sizeof(g_app.s.logo_path), "%s", u);
            settings_to_ui();
            settings_show_tab(TAB_LOGO);
            setwnd_show();
            char b[1200];
            snprintf(b, sizeof(b), "%s: %s", T(S_LOGO_SET), wsosd_path_basename(u));
            set_status(b);
            preview_request();
        } else if (u) add_path(u);
        free(u);
        free(w);
    }
    DragFinish(drop);
}

static void on_timer(void)
{
    queue_refresh(0);
    show_encoder_status();
    fit_last_column();   /* з'явилась/зникла смуга прокрутки */
    g_app.ticks++;
    if (g_app.autostart && g_app.ticks == 6) start_or_stop();
    if (g_app.rename_to && g_app.ticks == 3) {
        set_status(queue_rename(0, g_app.rename_to) ? "rename ok" : "rename failed");
        g_app.rename_to = NULL;
    }
    if (g_app.rerender_demo && g_app.ticks == 10) {
        g_app.rerender_demo = 0;
        settings_from_ui();
        wsosd_batch_set_output(g_app.batch, g_app.out_dir, &g_app.s);
        queue_confirm_rerender();
    }
    if (g_app.gear_demo && g_app.ticks == 8) {
        g_app.gear_demo = 0;
        setwnd_show();
    }
    /* автоперевірка оновлень — трохи згодом після запуску (не в тестових запусках) */
    if (g_app.ticks == 120 && !g_app.shot_path && !g_app.autostart) update_auto();   /* через ~30 с */
    if (g_app.play_demo && g_app.ticks == 6) {
        g_app.play_demo = 0;
        preview_seek(0);
        preview_play(1);
    }
    if (g_app.eye_demo && g_app.ticks == 5 && wsosd_batch_count(g_app.batch) > 1) {
        g_app.eye_demo = 0;
        wsosd_batch_set_mask_on(g_app.batch, 1, 0);
        wsosd_batch_set_checked(g_app.batch, 1, 0);
        InvalidateRect(g_app.list, NULL, FALSE);
        InvalidateRect((HWND)SendMessageW(g_app.list, LVM_GETHEADER, 0, 0), NULL, FALSE);
    }
    if (g_app.blur_demo && g_app.ticks == 4) {   /* розмити вшитий OSD угорі ліворуч у вибраному файлі */
        g_app.blur_demo = 0;
        g_app.s.mask_blur = 1;
        for (int c = 1; c <= 7; c++) g_app.s.mask[1 * WSOSD_GRID_W + c] = 1;
        g_app.s.mask[2 * WSOSD_GRID_W + 1] = g_app.s.mask[2 * WSOSD_GRID_W + 2] = 1;
        SendMessageW(GetDlgItem(g_app.hwnd, ID_MASK_BLUR), BM_SETCHECK, BST_CHECKED, 0);
        mask_store();
        preview_request();
    }
    if (g_app.shot_demo && g_app.ticks == 10) {
        g_app.shot_demo = 0;
        preview_screenshot();
    }
    if (g_app.menu_demo && g_app.ticks == 8) {
        g_app.menu_demo = 0;
        queue_context_menu(0, -1, -1);   /* модальне; знімок зробить цей самий таймер */
    }
    if (g_app.shot_path) {
        int busy = wsosd_batch_running(g_app.batch);
        int ready = g_app.ticks > g_app.shot_delay && g_app.shot_force ? 1 : g_app.ticks > g_app.shot_delay && (!g_app.autostart || (g_app.ticks > 6 && !busy));
        if (ready || g_app.ticks > 2400) {
            /* спершу домалювати все, що чекає в черзі WM_PAINT, інакше знімок відстане */
            RedrawWindow(g_app.hwnd, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            save_window_bmp(g_app.hwnd, g_app.shot_path);
            g_app.shot_path = NULL;
            PostMessageW(g_app.hwnd, WM_CLOSE, 0, 0);
        }
    }
}

/* колесо над кадром або повзунком — перемотка */
/* ручки стрічки підрізки перетягнуто */
void on_trim_range(double a, double b, int final)
{
    if (g_app.sel < 0) return;
    wsosd_batch_set_range(g_app.batch, g_app.sel, a, b);
    preview_update_range();
    if (final) queue_refresh(0);
}

static int wheel_over_preview(LPARAM lp)
{
    POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
    RECT a, b;
    GetWindowRect(g_app.preview, &a);
    GetWindowRect(g_app.time_bar, &b);
    return PtInRect(&a, pt) || PtInRect(&b, pt);
}

static LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        g_app.hwnd = h;
        g_app.dpi = window_dpi(h);
        make_fonts();
        create_controls();
        DragAcceptFiles(h, TRUE);
        SetTimer(h, TIMER_ID, 250, NULL);
        return 0;
    case WM_SIZE:
        if (g_app.status) layout();
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = dpi_scale(1200);
        mm->ptMinTrackSize.y = dpi_scale(680);
        return 0;
    }
    case WM_DPICHANGED: {
        g_app.dpi = HIWORD(wp);
        make_fonts();
        apply_fonts();
        RECT *r = (RECT *)lp;
        SetWindowPos(h, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        return 0;
    }
    case WM_SETTINGCHANGE:
        /* користувач перемкнув тему Windows */
        if (g_app.theme_mode == THEME_SYSTEM && lp && !wcscmp((const wchar_t *)lp, L"ImmersiveColorSet"))
            theme_apply(THEME_SYSTEM);
        break;
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(h, &rc);
        FillRect((HDC)wp, &rc, g_theme.b_bg);
        RECT bar = {0, 0, rc.right, g_top_h};   /* смуга вкладок */
        FillRect((HDC)wp, &bar, g_theme.b_panel);
        RECT bl = {0, g_top_h - 1, rc.right, g_top_h};
        FillRect((HDC)wp, &bl, g_theme.b_border);
        FrameRect((HDC)wp, &g_comp_rect, g_theme.b_border);
        if (!IsRectEmpty(&g_panel_rect)) FrameRect((HDC)wp, &g_panel_rect, g_theme.b_border);
        return 1;
    }
    case WM_COMMAND:
        on_command(h, wp, lp);
        return 0;
    case WM_NOTIFY:
        return on_notify((NMHDR *)lp);
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *di = (const DRAWITEMSTRUCT *)lp;
        if (di->CtlType == ODT_BUTTON) theme_draw_button(di, 0);
        else if (di->CtlID == ID_TOTAL) theme_draw_progress(di, g_app.total_pos);
        return TRUE;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORBTN:
        return (LRESULT)theme_ctlcolor(msg, (HDC)wp, (HWND)lp, 0);
    case WM_HSCROLL:
        if (lp) settings_on_scroll((HWND)lp);   /* повзунки на вкладках */
        return 0;
    case WM_MOUSEWHEEL:
        if (wheel_over_preview(lp)) {
            int steps = GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
            WORD keys = GET_KEYSTATE_WPARAM(wp);
            double step = (keys & MK_SHIFT) ? 10.0 : (keys & MK_CONTROL) ? 0.1 : 2.0;
            preview_step(-steps * step);   /* від себе — назад, на себе — вперед */
            return 0;
        }
        break;
    case WM_CONTEXTMENU:
        if ((HWND)wp == g_app.list && lp == -1) {   /* клавіша меню або Shift+F10 */
            queue_context_menu(g_app.sel, -1, -1);
            return 0;
        }
        break;
    case WM_DROPFILES:
        on_drop((HDROP)wp);
        return 0;
    case WM_TIMER:
        if (wp == PLAY_TIMER_ID) {
            preview_play_tick();
            return 0;
        }
        on_timer();
        return 0;
    case WM_APP_THUMBS:
        preview_on_thumbs(lp);
        return 0;
    case WM_APP_PREVIEW:
        preview_on_result();
        return 0;
    case WM_APP_FITCOLS:
        fit_last_column();
        return 0;
    case WM_APP_UPDATE:
        update_on_message(wp, lp);
        return 0;
    case WM_APP_ENCODERS:
        memcpy(g_app.enc, g_enc_tmp, sizeof(g_enc_tmp));
        g_app.n_enc = g_enc_tmp_n;
        g_app.enc_ready = 1;
        settings_fill_encoders();
        settings_to_ui();
        return 0;
    case WM_CLOSE:
        if (wsosd_batch_running(g_app.batch)) wsosd_batch_cancel(g_app.batch);
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        KillTimer(h, TIMER_ID);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* ------------------------------------------------------------------ */
/* точка входу                                                         */
/* ------------------------------------------------------------------ */

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
    (void)prev;
    (void)cmd;
    /* DPI задає маніфест; це — запасний варіант для старіших систем */
    typedef BOOL(WINAPI * dpi_ctx_fn)(HANDLE);
    dpi_ctx_fn set_ctx = (dpi_ctx_fn)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),
                                                             "SetProcessDpiAwarenessContext");
    if (set_ctx) set_ctx((HANDLE)-4);   /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_WIN95_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES |
                                                 ICC_UPDOWN_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    g_app.inst = inst;
    g_app.sel = -1;
    g_app.shot_delay = 12;
    g_app.shot_tab = -1;   /* під час запуску — «Головна» */
    load_config();
    theme_apply(g_app.theme_mode);   /* палітра потрібна ще до створення вікна */
    wsosd_log_quiet(1);
    g_app.batch = wsosd_batch_create();

    /* командний рядок: файли/папки в чергу та ключі для автоматичних перевірок */
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    char *queued[64];
    int nq = 0;
    double r0 = 0, r1 = 0;
    for (int i = 1; argv && i < argc; i++) {
        char *a = w_to_u8(argv[i]);
        if (!a) continue;
        char *next = i + 1 < argc ? w_to_u8(argv[i + 1]) : NULL;
        if (!strcmp(a, "--font") && next) { snprintf(g_app.font_path, sizeof(g_app.font_path), "%s", next); i++; }
        else if (!strcmp(a, "--lang") && next) { g_app.lang = !strcmp(next, "en") ? LANG_EN : LANG_UK; i++; }
        else if (!strcmp(a, "--theme") && next) { g_app.theme_mode = !strcmp(next, "dark") ? THEME_DARK : !strcmp(next, "light") ? THEME_LIGHT : THEME_SYSTEM; i++; }
        else if (!strcmp(a, "--screenshot") && next) { g_app.shot_path = next; next = NULL; i++; }
        else if (!strcmp(a, "--tab") && next) { g_app.shot_tab = atoi(next); i++; }
        else if (!strcmp(a, "--size") && next) {   /* для перевірок: «2» або «2,full» */
            g_app.custom_mb = (float)atof(next);
            g_app.size_mask = g_app.custom_mb > 0 ? 0 : 16;
            compute_sizes(&g_app.s);
            i++;
        }
        else if (!strcmp(a, "--range") && next) { sscanf(next, "%lf:%lf", &r0, &r1); i++; }
        else if (!strcmp(a, "--autostart")) g_app.autostart = 1;
        else if (!strcmp(a, "--menu-demo")) g_app.menu_demo = 1;
        else if (!strcmp(a, "--gear-demo")) g_app.gear_demo = 1;
        else if (!strcmp(a, "--shot-now")) g_app.shot_force = 1;
        else if (!strcmp(a, "--shot-delay") && next) { g_app.shot_delay = atoi(next) * 4; i++; }
        else if (!strcmp(a, "--rerender-demo")) g_app.rerender_demo = 1;
        else if (!strcmp(a, "--rename") && next) { g_app.rename_to = next; next = NULL; i++; }
        else if (!strcmp(a, "--fast-osd")) g_app.fast_osd = 1;
        else if (!strcmp(a, "--blur-demo")) { g_app.mask_edit = 1; g_app.blur_demo = 1; }   /* для перевірки */
        else if (!strcmp(a, "--shot-demo")) g_app.shot_demo = 1;
        else if (!strcmp(a, "--eye-demo")) g_app.eye_demo = 1;
        else if (!strcmp(a, "--play-demo")) g_app.play_demo = 1;   /* для перевірки: увімкнути відтворення */   /* для перевірки: друге «око» закрите */
        else if (!strcmp(a, "--update-zip") && next) {   /* для перевірок: встановити оновлення з архіву */
            exit(update_install_local(next) ? 1 : 0);
        }
        else if (!strcmp(a, "--mask-demo")) { g_app.mask_edit = 1; g_app.s.mask[17 * WSOSD_GRID_W + 2] = g_app.s.mask[17 * WSOSD_GRID_W + 3] = 1; }
        else if (a[0] != '-' && nq < 64) { queued[nq++] = a; a = NULL; }
        free(a);
        free(next);
    }
    LocalFree(argv);
    i18n_set((wsosd_lang)g_app.lang);

    preview_register_class(inst);
    trim_register_class(inst);
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = NULL;   /* фон малюємо самі (тема) */
    wc.lpszClassName = L"WsosdMain";
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    preview_start_thread();
    UINT sys_dpi = window_dpi(NULL);
    /* не більше за робочу область екрана (ноутбуки з масштабом 150 % тощо) */
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int ww = MulDiv(1480, (int)sys_dpi, 96), wh = MulDiv(900, (int)sys_dpi, 96);
    int fit = ww > wa.right - wa.left || wh > wa.bottom - wa.top;
    if (ww > wa.right - wa.left) ww = wa.right - wa.left;
    if (wh > wa.bottom - wa.top) wh = wa.bottom - wa.top;
    HWND h = CreateWindowExW(0, L"WsosdMain", L"UA_OSD " WSOSD_VERSION_STRING_W L" — NFKIYVHX", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                             fit ? wa.left : CW_USEDEFAULT, fit ? wa.top : CW_USEDEFAULT, ww, wh, NULL, NULL, inst,
                             NULL);
    if (!h) return 1;
    ShowWindow(h, g_app.shot_path ? SW_SHOWNORMAL : (fit && show == SW_SHOWDEFAULT ? SW_MAXIMIZE : show));
    UpdateWindow(h);
    layout();

    for (int i = 0; i < nq; i++) {
        add_path(queued[i]);
        free(queued[i]);
    }
    if ((r0 > 0 || r1 > 0) && wsosd_batch_count(g_app.batch) > 0) {
        wsosd_batch_set_range(g_app.batch, 0, r0, r1);
        preview_update_range();
    }
    /* перевірка апаратних кодерів (пробні сесії NVENC/QSV/AMF/MF) навантажує драйвер відеокарти,
       тому не під час запуску: лише коли відкривають вкладку «Кодування» (рендер вибирає кодер сам) */

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (m.message == WM_KEYDOWN && handle_hotkey(h, &m)) continue;
        if (IsDialogMessageW(h, &m)) continue;   /* Tab між елементами */
        if (g_app.settings_wnd && IsDialogMessageW(g_app.settings_wnd, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    wsosd_batch_wait(g_app.batch);
    preview_stop_thread();
    save_config();
    wsosd_batch_destroy(g_app.batch);
    CoUninitialize();
    return 0;
}
