/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Права панель: мова, шрифт OSD і вкладки налаштувань. */
#include "app.h"

#include <commdlg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LX 8      /* лівий край підписів            */
#define VX 196    /* лівий край полів значень       */
#define VW 132    /* ширина полів значень           */
#define RH 24     /* висота рядка                   */

static const int k_heights[] = {0, 480, 720, 1080, 1440, 2160};
static const int k_fps[] = {0, 60, 30, 25};
static const char *k_exts[] = {"", "mp4", "mov", "mkv", "webm"};
static const unsigned k_srt_bits[7] = {WSOSD_SRT_TIME, WSOSD_SRT_SBAT, WSOSD_SRT_GBAT, WSOSD_SRT_SIGNAL,
                                      WSOSD_SRT_LATENCY, WSOSD_SRT_BITRATE, WSOSD_SRT_DISTANCE};
static const wsosd_str k_srt_names[7] = {S_SRT_TIME, S_SRT_SBAT, S_SRT_GBAT, S_SRT_SIGNAL,
                                         S_SRT_LATENCY, S_SRT_BITRATE, S_SRT_DISTANCE};
static COLORREF g_custom_colors[16];

#define H(id) GetDlgItem(g_app.panels[panel_of(id)], id)

static int panel_of(int id)
{
    if (id >= ID_FONT && id <= ID_FONT_ARDU) return TAB_OSD;
    if (id >= ID_ENCODER && id < ID_OSD_ON) return TAB_ENCODING;
    if (id >= ID_OSD_ON && id < ID_SRT_ON) return TAB_OSD;
    if (id >= ID_SRT_ON && id < ID_FIT) return TAB_SRT;
    if (id >= ID_FIT && id < ID_SUFFIX) return TAB_COMPRESS;
    if (id >= ID_LOGO_ON && id < ID_INTRO) return TAB_LOGO;
    if (id == ID_FONT_OTHER) return TAB_OSD;
    if ((id >= ID_INTRO && id <= ID_OUTRO_CLEAR) || id == ID_TRANS || id == ID_TRANS_S || id == ID_TRANS_OUT ||
        (id >= ID_TRANS_IN0 && id < ID_TRANS_OUT0 + 4)) return TAB_INTRO;
    if ((id >= ID_UPD_CHECK && id <= ID_LICENSES) || id == ID_SET_LANG || id == ID_SET_THEME) return TAB_HELP;
    return TAB_OUTPUT;
}

/* повзунок у вкладці зі значенням праворуч */
static void slider(int p, int id, int x, int y, int w, int lo, int hi)
{
    HWND t = add_ctrl(p, TRACKBAR_CLASSW, S_COUNT, TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, id, x, y, w, RH + 4);
    SendMessageW(t, TBM_SETRANGEMIN, FALSE, lo);
    SendMessageW(t, TBM_SETRANGEMAX, TRUE, hi);
    SendMessageW(t, TBM_SETPAGESIZE, 0, 5);
    add_ctrl(p, WC_STATICW, S_COUNT, SS_LEFT | SS_CENTERIMAGE, id + 1, x + w + 6, y, 56, RH);
}

/* ------------------------------------------------------------------ */
/* панель вкладки: пересилає повідомлення головному вікну             */
/* ------------------------------------------------------------------ */

static LRESULT CALLBACK panel_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
    case WM_NOTIFY:
    case WM_HSCROLL:
    case WM_VSCROLL:
        return SendMessageW(g_app.hwnd, msg, wp, lp);
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        /* кольори підписів, полів і прапорців — за темою, фон як у панелі */
        return (LRESULT)theme_ctlcolor(msg, (HDC)wp, (HWND)lp, 1);
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *di = (const DRAWITEMSTRUCT *)lp;
        if (di->CtlType == ODT_BUTTON) theme_draw_button(di, 1);
        return TRUE;
    }
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(h, &rc);
        FillRect((HDC)wp, &rc, g_theme.b_panel);
        return 1;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void register_panel_class(void)
{
    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = panel_proc;
    wc.hInstance = g_app.inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"WsosdPanel";
    RegisterClassW(&wc);
}

/* ------------------------------------------------------------------ */
/* створення                                                           */
/* ------------------------------------------------------------------ */

#define LABEL(p, t, x, y, w) add_ctrl(p, WC_STATICW, t, SS_LEFT | SS_CENTERIMAGE, 0, x, y, w, RH)
#define CHECK(p, t, id, x, y, w) add_ctrl(p, WC_BUTTONW, t, BS_AUTOCHECKBOX | WS_TABSTOP | WS_GROUP, id, x, y, w, RH)
#define RADIO(p, t, id, x, y, w, first) \
    add_ctrl(p, WC_BUTTONW, t, BS_AUTORADIOBUTTON | WS_TABSTOP | ((first) ? WS_GROUP : 0), id, x, y, w, RH)
#define BUTTON(p, t, id, x, y, w, hh) add_ctrl(p, WC_BUTTONW, t, BS_OWNERDRAW | WS_TABSTOP | WS_GROUP, id, x, y, w, hh)
#define EDIT(p, id, x, y, w) \
    add_ctrl(p, WC_EDITW, S_COUNT, ES_AUTOHSCROLL | WS_TABSTOP | WS_BORDER | WS_GROUP, id, x, y, w, RH)
#define COMBO(p, id, x, y, w) \
    add_ctrl(p, WC_COMBOBOXW, S_COUNT, CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP | WS_GROUP, id, x, y, w, 240)

static void spin(int p, int id, int buddy, int lo, int hi)
{
    HWND s = add_ctrl(p, UPDOWN_CLASSW, S_COUNT,
                      UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS | UDS_NOTHOUSANDS, id, 0, 0, 0, 0);
    SendMessageW(s, UDM_SETBUDDY, (WPARAM)GetDlgItem(g_app.panels[p], buddy), 0);
    SendMessageW(s, UDM_SETRANGE32, (WPARAM)lo, (LPARAM)hi);
}

static void combo_add(HWND c, const char *s)
{
    wchar_t *w = u8_to_w(s);
    SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)w);
    free(w);
}

static void fill_translated_combos(void)
{
    g_app.updating_ui++;
    HWND hc = H(ID_HEIGHT);
    int sel = (int)SendMessageW(hc, CB_GETCURSEL, 0, 0);
    SendMessageW(hc, CB_RESETCONTENT, 0, 0);
    combo_add(hc, T(S_SOURCE));
    for (int i = 1; i < 6; i++) {
        char b[16];
        snprintf(b, sizeof(b), "%dp", k_heights[i]);
        combo_add(hc, b);
    }
    SendMessageW(hc, CB_SETCURSEL, sel < 0 ? 0 : sel, 0);

    static const wsosd_str dev[3] = {S_DEV_AUTO, S_DEV_GPU, S_DEV_CPU};
    HWND dc = H(ID_DEVICE);
    sel = (int)SendMessageW(dc, CB_GETCURSEL, 0, 0);
    SendMessageW(dc, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < 3; i++) combo_add(dc, T(dev[i]));
    SendMessageW(dc, CB_SETCURSEL, sel < 0 ? (int)g_app.s.device : sel, 0);
    HWND kc = H(ID_CODEC);
    if (SendMessageW(kc, CB_GETCOUNT, 0, 0) == 0) {
        combo_add(kc, "H.264 (AVC)");
        combo_add(kc, "H.265 (HEVC)");
        combo_add(kc, "AV1");
        SendMessageW(kc, CB_SETCURSEL, (WPARAM)g_app.s.codec, 0);
    }

    static const wsosd_str pos[5] = {S_POS_TL, S_POS_TR, S_POS_BL, S_POS_BR, S_POS_CENTER};
    HWND lp = H(ID_LOGO_POS);
    sel = (int)SendMessageW(lp, CB_GETCURSEL, 0, 0);
    SendMessageW(lp, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < 5; i++) combo_add(lp, T(pos[i]));
    SendMessageW(lp, CB_SETCURSEL, sel < 0 ? g_app.s.logo_pos : sel, 0);

    static const wsosd_str bl[WSOSD_BLEND_COUNT] = {S_BL_NORMAL, S_BL_MULTIPLY, S_BL_SCREEN, S_BL_OVERLAY,
                                                    S_BL_DIFFERENCE, S_BL_INVERT, S_BL_LIGHTEN, S_BL_DARKEN, S_BL_ADD};
    HWND lb = H(ID_LOGO_BLEND);
    sel = (int)SendMessageW(lb, CB_GETCURSEL, 0, 0);
    SendMessageW(lb, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < WSOSD_BLEND_COUNT; i++) combo_add(lb, T(bl[i]));
    SendMessageW(lb, CB_SETCURSEL, sel < 0 ? g_app.s.logo_blend : sel, 0);
    static const wsosd_str al[3] = {S_AL_LEFT, S_AL_CENTER, S_AL_RIGHT};
    HWND sa = H(ID_SRT_ALIGN);
    sel = (int)SendMessageW(sa, CB_GETCURSEL, 0, 0);
    SendMessageW(sa, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < 3; i++) combo_add(sa, T(al[i]));
    SendMessageW(sa, CB_SETCURSEL, sel < 0 ? g_app.s.srt_align : sel, 0);

    HWND fc = H(ID_MAX_FPS);
    sel = (int)SendMessageW(fc, CB_GETCURSEL, 0, 0);
    SendMessageW(fc, CB_RESETCONTENT, 0, 0);
    combo_add(fc, T(S_FPS_SOURCE));
    combo_add(fc, T(S_FPS_60));
    combo_add(fc, T(S_FPS_30));
    combo_add(fc, T(S_FPS_25));
    SendMessageW(fc, CB_SETCURSEL, sel < 0 ? 0 : sel, 0);

    HWND cc = H(ID_CONTAINER);
    if (SendMessageW(cc, CB_GETCOUNT, 0, 0) == 0) {
        combo_add(cc, "auto");
        for (int i = 1; i < 5; i++) combo_add(cc, k_exts[i]);
        SendMessageW(cc, CB_SETCURSEL, 0, 0);
    }
    g_app.updating_ui--;
    settings_fill_encoders();
}

/* рядок «Буде використано: …» під вибором пристрою й кодека */
static void update_enc_info(void)
{
    HWND info = H(ID_ENC_INFO);
    if (!info) return;
    if (!g_app.enc_ready) {
        set_text_u8(info, T(S_ENC_LOADING));
        return;
    }
    const wsosd_settings *s = &g_app.s;
    const char *name = strcmp(s->encoder, "auto") && s->encoder[0] ? s->encoder
                                                                  : wsosd_encoder_pick(s->device, s->codec, 1);
    char b[256];
    if (!name) {
        snprintf(b, sizeof(b), "%s: %s %s — %s", T(S_WILL_USE), wsosd_codec_name(s->codec), T(S_DEV_GPU),
                 T(S_NOT_AVAILABLE));
    } else {
        const char *label = name;
        for (int i = 0; i < g_app.n_enc; i++)
            if (!strcmp(g_app.enc[i].name, name)) label = g_app.enc[i].label;
        snprintf(b, sizeof(b), "%s: %s", T(S_WILL_USE), label);
    }
    if (s->target_kb > 0) {
        size_t n = strlen(b);
        snprintf(b + n, sizeof(b) - n, "\n%s", T(S_COMPRESS_USES_CPU));
    }
    set_text_u8(info, b);
}

void settings_fill_encoders(void)
{
    HWND c = H(ID_ENCODER);
    g_app.updating_ui++;
    SendMessageW(c, CB_RESETCONTENT, 0, 0);
    combo_add(c, g_app.enc_ready ? T(S_AUTO_BY_DEVICE) : T(S_ENC_LOADING));
    int cur = 0;
    for (int i = 0; i < g_app.n_enc; i++) {
        combo_add(c, g_app.enc[i].label);
        if (!strcmp(g_app.s.encoder, g_app.enc[i].name)) cur = i + 1;
    }
    SendMessageW(c, CB_SETCURSEL, cur, 0);
    EnableWindow(c, g_app.enc_ready);
    g_app.updating_ui--;
    update_enc_info();
}

void settings_create(void)
{
    register_panel_class();
    for (int p = 0; p < N_TABS; p++) {
        g_app.panels[p] = CreateWindowExW(WS_EX_CONTROLPARENT, L"WsosdPanel", L"", WS_CHILD | WS_CLIPCHILDREN,
                                          0, 0, 10, 10, g_app.hwnd, NULL, g_app.inst, NULL);
    }
    int y;

    /* --- Кодування --- */
    y = 8;
    LABEL(0, S_DEVICE, LX, y, 180);
    COMBO(0, ID_DEVICE, VX - 60, y, VW + 64);
    y += 30;
    LABEL(0, S_CODEC, LX, y, 180);
    COMBO(0, ID_CODEC, VX - 60, y, VW + 64);
    y += 30;
    LABEL(0, S_ENCODER_ADV, LX, y, 180);
    COMBO(0, ID_ENCODER, VX - 60, y, VW + 64);
    y += 30;
    set_kind(add_ctrl(0, WC_STATICW, S_COUNT, SS_LEFT, ID_ENC_INFO, LX, y, 330, 36), CTRL_DIM);
    y += 44;
    RADIO(0, S_QUALITY_MODE, ID_RATE_Q, LX, y, 150, 1);
    RADIO(0, S_BITRATE_MODE, ID_RATE_B, 170, y, 150, 0);
    y += 32;
    LABEL(0, S_QUALITY, LX, y, 180);
    EDIT(0, ID_QUALITY, VX, y, 80);
    spin(0, ID_QUALITY_SPIN, ID_QUALITY, 0, 63);
    y += 30;
    LABEL(0, S_BITRATE_MBPS, LX, y, 180);
    EDIT(0, ID_BITRATE, VX, y, 80);
    spin(0, ID_BITRATE_SPIN, ID_BITRATE, 1, 400);
    y += 30;
    LABEL(0, S_PRESET, LX, y, 180);
    EDIT(0, ID_PRESET, VX, y, VW);
    y += 30;
    LABEL(0, S_UPSCALE, LX, y, 180);
    COMBO(0, ID_HEIGHT, VX, y, VW);
    y += 34;
    CHECK(0, S_HWDEC, ID_HWDEC, LX, y, 320);
    y += 26;
    CHECK(0, S_COPY_AUDIO, ID_AUDIO, LX, y, 320);
    y += 34;
    LABEL(0, S_MODE, LX, y, 320);
    y += 24;
    RADIO(0, S_MODE_OVERLAY, ID_MODE_OVERLAY, LX, y, 320, 1);
    y += 26;
    RADIO(0, S_MODE_ALPHA, ID_MODE_ALPHA, LX, y, 320, 0);
    y += 26;
    RADIO(0, S_MODE_CHROMA, ID_MODE_CHROMA, LX, y, 320, 0);
    y += 32;
    LABEL(0, S_CHROMA_COLOR, LX, y, 180);
    BUTTON(0, S_KEY_COLOR_PICK, ID_CHROMA, VX, y, VW, RH + 2);
    y += 40;
    /* скільки відео обробляти одночасно */
    add_ctrl(0, WC_STATICW, S_PARALLEL, SS_LEFT | SS_CENTERIMAGE | SS_NOTIFY, ID_JOBS_LABEL, LX, y, 180, RH);
    add_ctrl(0, WC_EDITW, S_COUNT, ES_NUMBER | WS_BORDER | WS_TABSTOP, ID_JOBS, VX, y, 70, RH);
    add_ctrl(0, UPDOWN_CLASSW, S_COUNT, UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS, ID_JOBS_SPIN, 0, 0, 0, 0);
    y += 28;
    set_kind(add_ctrl(0, WC_STATICW, S_PARALLEL_HINT, SS_LEFT, 0, LX, y, 384, 34), CTRL_DIM);

    /* --- OSD --- */
    y = 8;
    CHECK(1, S_DRAW_OSD, ID_OSD_ON, LX, y, 320);
    y += 30;
    LABEL(1, S_FONT_OSD, LX, y, 320);
    y += 24;
    {
        static const char *fnames[4] = {"", "Betaflight", "INAV", "ArduPilot"};
        for (int i = 0; i < 4; i++) {
            HWND fb = BUTTON(1, i == 0 ? S_FONT_AUTO : S_COUNT, ID_FONT_AUTO + i, LX + i * 98, y, 92, 54);
            if (i) set_text_u8(fb, fnames[i]);
        }
    }
    y += 62;
    LABEL(1, S_FONT_OTHER, LX, y, 180);
    COMBO(1, ID_FONT_OTHER, VX, y, 200);
    y += 34;
    EDIT(1, ID_FONT, LX, y, 236);
    BUTTON(1, S_FONT_FILE, ID_FONT_FILE, LX + 242, y - 1, 72, RH + 2);
    BUTTON(1, S_FONT_FOLDER, ID_FONT_FOLDER, LX + 320, y - 1, 72, RH + 2);
    y += 40;
    LABEL(1, S_OFFSET_X, LX, y, 180);
    EDIT(1, ID_OFF_X, VX, y, 90);
    spin(1, ID_OFF_X_SPIN, ID_OFF_X, -2000, 2000);
    y += 30;
    LABEL(1, S_OFFSET_Y, LX, y, 180);
    EDIT(1, ID_OFF_Y, VX, y, 90);
    spin(1, ID_OFF_Y_SPIN, ID_OFF_Y, -2000, 2000);
    y += 30;
    LABEL(1, S_SCALE, LX, y, 180);
    EDIT(1, ID_OSD_SCALE, VX, y, 90);
    y += 30;
    LABEL(1, S_DELAY, LX, y, 180);
    EDIT(1, ID_DELAY, VX, y, 90);
    spin(1, ID_DELAY_SPIN, ID_DELAY, -10000, 10000);
    y += 30;
    LABEL(1, S_SPEED, LX, y, 180);
    EDIT(1, ID_SPEED, VX, y, 90);
    y += 40;
    BUTTON(1, S_CENTER, ID_CENTER, LX, y, 156, RH + 4);
    BUTTON(1, S_RESET, ID_RESET_TIME, LX + 164, y, 156, RH + 4);

    /* --- SRT --- */
    y = 8;
    CHECK(2, S_DRAW_SRT, ID_SRT_ON, LX, y, 320);
    y += 34;
    for (int i = 0; i < 7; i++)
        CHECK(2, k_srt_names[i], ID_SRT_F0 + i, LX + (i % 2) * 164, y + (i / 2) * 26, 156);
    y += 4 * 26 + 12;
    LABEL(2, S_POS_X, LX, y, 180);
    EDIT(2, ID_SRT_X, VX, y, 90);
    y += 30;
    LABEL(2, S_POS_Y, LX, y, 180);
    EDIT(2, ID_SRT_Y, VX, y, 90);
    y += 30;
    LABEL(2, S_SCALE, LX, y, 180);
    EDIT(2, ID_SRT_SCALE, VX, y, 90);
    y += 30;
    LABEL(2, S_SRT_ALIGN, LX, y, 180);
    COMBO(2, ID_SRT_ALIGN, VX, y, 170);

    /* --- Лого --- */
    y = 8;
    CHECK(TAB_LOGO, S_LOGO_ON, ID_LOGO_ON, LX, y, 320);
    y += 32;
    LABEL(TAB_LOGO, S_LOGO_FILE, LX, y, 320);
    y += 24;
    EDIT(TAB_LOGO, ID_LOGO_PATH, LX, y, 250);
    BUTTON(TAB_LOGO, S_LOGO_PICK, ID_LOGO_BROWSE, LX + 256, y - 1, 90, RH + 2);
    BUTTON(TAB_LOGO, S_COUNT, ID_LOGO_CLEAR, LX + 352, y - 1, 40, RH + 2);
    set_text_u8(H(ID_LOGO_CLEAR), "×");
    y += 30;
    set_kind(add_ctrl(TAB_LOGO, WC_STATICW, S_LOGO_HINT, SS_LEFT, 0, LX, y, 384, 34), CTRL_DIM);
    y += 42;
    LABEL(TAB_LOGO, S_LOGO_OPACITY, LX, y, 140);
    slider(TAB_LOGO, ID_LOGO_OPACITY, 150, y - 2, 180, 5, 100);
    y += 34;
    LABEL(TAB_LOGO, S_LOGO_SIZE, LX, y, 140);
    slider(TAB_LOGO, ID_LOGO_SIZE, 150, y - 2, 180, 2, 60);
    y += 34;
    LABEL(TAB_LOGO, S_LOGO_MARGIN, LX, y, 140);
    slider(TAB_LOGO, ID_LOGO_MARGIN, 150, y - 2, 180, 0, 20);
    y += 36;
    LABEL(TAB_LOGO, S_LOGO_POS, LX, y, 140);
    COMBO(TAB_LOGO, ID_LOGO_POS, 150, y, 180);
    y += 32;
    LABEL(TAB_LOGO, S_LOGO_BLEND, LX, y, 140);
    COMBO(TAB_LOGO, ID_LOGO_BLEND, 150, y, 230);
    y += 40;
    set_kind(add_ctrl(TAB_LOGO, WC_STATICW, S_LOGO_DROP, SS_LEFT, 0, LX, y, 384, 34), CTRL_DIM);

    /* --- Стиснення --- */
    /* компактно: панель завжди видно над кнопкою «Старт» */
    y = 6;
    /* розмір файлу — вибирається один: 10/25/50/100 МБ або Full (повний, без стиснення) */
    for (int i = 0; i < 5; i++)
        BUTTON(TAB_COMPRESS, i < 4 ? S_COUNT : S_FULL_BTN, i < 4 ? ID_P10 + i : ID_PFULL, LX + i * 80, y, 74, RH + 4);
    y += 34;
    LABEL(TAB_COMPRESS, S_CUSTOM_MB, LX, y, 70);
    EDIT(TAB_COMPRESS, ID_SIZE_MB, LX + 72, y, 50);
    add_ctrl(TAB_COMPRESS, WC_STATICW, S_MAX_FPS_SHORT, SS_RIGHT | SS_CENTERIMAGE | SS_NOTIFY, ID_FPS_LABEL, LX + 128, y, 70, RH);
    COMBO(TAB_COMPRESS, ID_MAX_FPS, LX + 204, y, 194);

    /* --- Заставка --- */
    /* рядок 1: [відео на початку][…][×][перехід →]; рядок 2: [→ перехід][відео в кінці][…][×] —
       перехід стоїть там, де він відбувається на шкалі часу */
    y = 8;
    LABEL(TAB_INTRO, S_INTRO, LX, y, 236);
    LABEL(TAB_INTRO, S_TRANS_AFTER, LX + 342, y, 158);
    y += 24;
    EDIT(TAB_INTRO, ID_INTRO, LX, y, 236);
    BUTTON(TAB_INTRO, S_BROWSE, ID_INTRO_BROWSE, LX + 242, y - 1, 44, RH + 2);
    BUTTON(TAB_INTRO, S_COUNT, ID_INTRO_CLEAR, LX + 292, y - 1, 44, RH + 2);
    set_text_u8(H(ID_INTRO_CLEAR), "×");
    for (int i = 0; i < 4; i++)   /* значки переходу — замість списку */
        set_kind(BUTTON(TAB_INTRO, S_COUNT, ID_TRANS_IN0 + i, LX + 342 + i * 40, y - 1, 36, RH + 2),
                 CTRL_TRANS | ((LONG_PTR)i << CTRL_ICON_SHIFT));
    y += 40;
    LABEL(TAB_INTRO, S_TRANS_BEFORE, LX, y, 158);
    LABEL(TAB_INTRO, S_OUTRO, LX + 164, y, 236);
    y += 24;
    for (int i = 0; i < 4; i++)
        set_kind(BUTTON(TAB_INTRO, S_COUNT, ID_TRANS_OUT0 + i, LX + i * 40, y - 1, 36, RH + 2),
                 CTRL_TRANS | ((LONG_PTR)i << CTRL_ICON_SHIFT));
    EDIT(TAB_INTRO, ID_OUTRO, LX + 164, y, 236);
    BUTTON(TAB_INTRO, S_BROWSE, ID_OUTRO_BROWSE, LX + 406, y - 1, 44, RH + 2);
    BUTTON(TAB_INTRO, S_COUNT, ID_OUTRO_CLEAR, LX + 456, y - 1, 44, RH + 2);
    set_text_u8(H(ID_OUTRO_CLEAR), "×");
    y += 44;
    LABEL(TAB_INTRO, S_TRANSITION_S, LX, y, 140);
    EDIT(TAB_INTRO, ID_TRANS_S, VX, y, 70);
    y += 40;
    set_kind(add_ctrl(TAB_INTRO, WC_STATICW, S_INTRO_HINT, SS_LEFT, 0, LX, y, 384, 34), CTRL_DIM);

    /* --- Вихід --- */
    y = 8;
    LABEL(TAB_OUTPUT, S_SUFFIX, LX, y, 180);
    EDIT(TAB_OUTPUT, ID_SUFFIX, VX, y, VW);
    y += 30;
    LABEL(TAB_OUTPUT, S_CONTAINER, LX, y, 180);
    COMBO(TAB_OUTPUT, ID_CONTAINER, VX, y, VW);
    y += 40;
    CHECK(TAB_OUTPUT, S_BY_DATE, ID_BY_DATE, LX, y, 384);
    y += 40;
    LABEL(TAB_OUTPUT, S_OUTPUT_DIR, LX, y, 320);
    y += 24;
    EDIT(TAB_OUTPUT, ID_OUT_DIR, LX, y, 340);
    BUTTON(TAB_OUTPUT, S_BROWSE, ID_OUT_BROWSE, LX + 346, y - 1, 44, RH + 2);
    set_text_u8(H(ID_OUT_DIR), g_app.out_dir);
    y += 28;
    set_kind(add_ctrl(TAB_OUTPUT, WC_STATICW, S_OUT_NEXT_TO, SS_LEFT, 0, LX, y, 384, RH), CTRL_DIM);

    /* --- Програма: мова, тема, гарячі клавіші, оновлення --- */
    y = 8;
    LABEL(TAB_HELP, S_LANGUAGE, LX, y, 140);
    COMBO(TAB_HELP, ID_SET_LANG, 150, y, 220);
    y += 32;
    LABEL(TAB_HELP, S_THEME, LX, y, 140);
    COMBO(TAB_HELP, ID_SET_THEME, 150, y, 220);
    y += 38;
    /* інтерактивна інструкція — відкривається в браузері */
    set_kind(BUTTON(TAB_HELP, S_GUIDE, ID_GUIDE, LX, y, 490, RH + 10), CTRL_PRIMARY);
    y += 46;
    LABEL(TAB_HELP, S_HK_TITLE, LX, y, 320);
    y += 26;
    /* дві багаторядкові колонки з однаковою кількістю рядків — клавіша | дія */
    add_ctrl(TAB_HELP, WC_STATICW, S_HK_KEYS, SS_LEFT, ID_HK_KEYS, LX, y, 130, 21 * 15);
    add_ctrl(TAB_HELP, WC_STATICW, S_HK_DESC, SS_LEFT, ID_HK_DESC, LX + 136, y, 360, 21 * 15);
    y += 21 * 15 + 10;
    LABEL(TAB_HELP, S_UPD_HEAD, LX, y, 320);
    y += 26;
    add_ctrl(TAB_HELP, WC_STATICW, S_COUNT, SS_LEFT | SS_CENTERIMAGE, 0, LX, y, 370, RH);
    set_text_u8(g_app.ctrls[g_app.n_ctrls - 1].hwnd, WSOSD_APP_NAME " " WSOSD_VERSION_STRING " · " WSOSD_AUTHOR " · GPL-3.0");
    BUTTON(TAB_HELP, S_LICENSES, ID_LICENSES, LX + 380, y - 2, 110, RH + 4);   /* ліцензії свої й сторонні */
    y += 30;
    BUTTON(TAB_HELP, S_UPD_CHECK_BTN, ID_UPD_CHECK, LX, y, 200, RH + 6);
    CHECK(TAB_HELP, S_UPD_AUTO, ID_UPD_AUTO, LX + 212, y + 3, 290);
    y += 38;
    set_kind(add_ctrl(TAB_HELP, WC_STATICW, S_COUNT, SS_LEFT, ID_UPD_STATUS, LX, y, 490, 36), CTRL_DIM);
    y += 40;
    set_kind(add_ctrl(TAB_HELP, WC_STATICW, S_UPD_INFO, SS_LEFT, 0, LX, y, 490, 52), CTRL_DIM);

    fill_translated_combos();
}

void settings_apply_texts(void)
{
    for (int i = 0; i < 4; i++) {
        static const int mb[4] = {10, 25, 50, 100};
        char b[24];
        snprintf(b, sizeof(b), "%d %s", mb[i], T(S_MB));
        set_text_u8(H(ID_P10 + i), b);
    }
    fill_translated_combos();
}

/* значки переходів: вибраний — з рамкою акцентного кольору */
void trans_buttons_update(void)
{
    for (int k = 0; k < 2; k++) {
        int cur = k ? g_app.s.join_transition_out : g_app.s.join_transition;
        for (int i = 0; i < 4; i++) {
            HWND b = H((k ? ID_TRANS_OUT0 : ID_TRANS_IN0) + i);
            LONG_PTR want = (i == cur ? CTRL_TRANS_ON : CTRL_TRANS) | ((LONG_PTR)i << CTRL_ICON_SHIFT);
            if (b && GetWindowLongPtrW(b, GWLP_USERDATA) != want) set_kind(b, want);
        }
    }
    EnableWindow(H(ID_TRANS_S), g_app.s.join_transition != WSOSD_TRANS_NONE ||
                                    g_app.s.join_transition_out != WSOSD_TRANS_NONE);
}

void settings_show_tab(int tab)
{
    /* вкладка верхньої панелі: її панель — ліворуч від перегляду; -1 — «Головна», панелі немає */
    if (tab == TAB_COMPRESS || tab >= N_TABS) tab = -1;
    g_app.cur_tab = tab;
    for (int i = 0; i < N_VTABS; i++) {
        ShowWindow(g_app.panels[k_vtabs[i]], k_vtabs[i] == tab ? SW_SHOW : SW_HIDE);
        set_kind(g_app.tabs[i], k_vtabs[i] == tab ? CTRL_TOPTAB_ON : CTRL_TOPTAB);
    }
    set_kind(GetDlgItem(g_app.hwnd, ID_TAB_HOME), tab < 0 ? CTRL_HOME_ON : CTRL_HOME);
    if (tab == TAB_ENCODING) encoders_probe_start();
    layout();
}

/* ------------------------------------------------------------------ */
/* налаштування -> елементи                                            */
/* ------------------------------------------------------------------ */

static void set_int(int id, int v)
{
    char b[32];
    snprintf(b, sizeof(b), "%d", v);
    set_text_u8(H(id), b);
}

static void set_float(int id, double v, const char *fmt)
{
    char b[32];
    snprintf(b, sizeof(b), fmt, v);
    set_text_u8(H(id), b);
}

static void set_check(int id, int on)
{
    SendMessageW(H(id), BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
}

static int get_check(int id)
{
    return SendMessageW(H(id), BM_GETCHECK, 0, 0) == BST_CHECKED;
}

static int get_int(int id, int def)
{
    char b[64];
    get_text_u8(H(id), b, sizeof(b));
    return (int)parse_double(b, def);
}

static double get_float(int id, double def)
{
    char b[64];
    get_text_u8(H(id), b, sizeof(b));
    return parse_double(b, def);
}

static void update_enabled(void)
{
    const wsosd_settings *s = &g_app.s;
    int fit = s->target_kb > 0;
    EnableWindow(H(ID_RATE_Q), !fit);
    EnableWindow(H(ID_RATE_B), !fit);
    EnableWindow(H(ID_QUALITY), !fit && s->rate_mode == WSOSD_RATE_QUALITY);
    EnableWindow(H(ID_QUALITY_SPIN), !fit && s->rate_mode == WSOSD_RATE_QUALITY);
    EnableWindow(H(ID_BITRATE), !fit && s->rate_mode == WSOSD_RATE_BITRATE);
    EnableWindow(H(ID_BITRATE_SPIN), !fit && s->rate_mode == WSOSD_RATE_BITRATE);
    EnableWindow(H(ID_CHROMA), s->mode == WSOSD_MODE_CHROMA);
    /* на процесорі декодуємо теж процесором */
    EnableWindow(H(ID_HWDEC), s->device != WSOSD_DEVICE_CPU);
    EnableWindow(H(ID_CODEC), !strcmp(s->encoder, "auto") || !s->encoder[0]);
    update_enc_info();
    /* перемикачі розмірів: вибрані — акцентним кольором */
    for (int i = 0; i < 5; i++) {
        HWND hb = H(i < 4 ? ID_P10 + i : ID_PFULL);
        /* стиснення вимкнено — результат повного розміру, тож світиться Full */
        int on = (g_app.size_mask & (1 << i)) != 0;
        LONG_PTR want = on ? CTRL_PRIMARY : CTRL_NORMAL;
        if ((GetWindowLongPtrW(hb, GWLP_USERDATA) & CTRL_KIND_MASK) != want) set_kind(hb, want);
    }
    EnableWindow(H(ID_MAX_FPS), g_app.fit);
    for (int i = 0; i < 7; i++) EnableWindow(H(ID_SRT_F0 + i), s->srt_enable);
    /* значення повзунків лого */
    char b[32];
    snprintf(b, sizeof(b), "%d %%", s->logo_opacity);
    set_text_u8(H(ID_LOGO_OPACITY_VAL), b);
    snprintf(b, sizeof(b), "%d %%", s->logo_size);
    set_text_u8(H(ID_LOGO_SIZE_VAL), b);
    snprintf(b, sizeof(b), "%d %%", s->logo_margin);
    set_text_u8(H(ID_LOGO_MARGIN_VAL), b);
    for (int id = ID_LOGO_PATH; id <= ID_LOGO_POS; id++) EnableWindow(H(id), s->logo_enable);
}

void settings_to_ui(void)
{
    const wsosd_settings *s = &g_app.s;
    g_app.updating_ui++;
    settings_fill_encoders();
    SendMessageW(H(ID_DEVICE), CB_SETCURSEL, (WPARAM)s->device, 0);
    SendMessageW(H(ID_CODEC), CB_SETCURSEL, (WPARAM)s->codec, 0);
    set_check(ID_RATE_Q, s->rate_mode == WSOSD_RATE_QUALITY);
    set_check(ID_RATE_B, s->rate_mode == WSOSD_RATE_BITRATE);
    set_int(ID_QUALITY, s->quality);
    set_int(ID_BITRATE, s->bitrate_kbps / 1000);
    set_text_u8(H(ID_PRESET), s->preset);
    int hc = 0;
    for (int i = 0; i < 6; i++) if (s->out_height == k_heights[i]) hc = i;
    SendMessageW(H(ID_HEIGHT), CB_SETCURSEL, hc, 0);
    set_check(ID_HWDEC, s->hw_decode);
    set_check(ID_AUDIO, s->copy_audio);
    set_check(ID_MODE_OVERLAY, s->mode == WSOSD_MODE_OVERLAY);
    set_check(ID_MODE_ALPHA, s->mode == WSOSD_MODE_ALPHA);
    set_check(ID_MODE_CHROMA, s->mode == WSOSD_MODE_CHROMA);
    char b[32];
    snprintf(b, sizeof(b), "#%02X%02X%02X", s->chroma_rgb[0], s->chroma_rgb[1], s->chroma_rgb[2]);
    set_text_u8(H(ID_CHROMA), b);

    set_check(ID_OSD_ON, s->osd_enable);
    set_int(ID_OFF_X, s->osd_offset_x);
    set_int(ID_OFF_Y, s->osd_offset_y);
    set_float(ID_OSD_SCALE, s->osd_scale, "%.2f");
    set_int(ID_DELAY, s->osd_time_offset_ms);
    set_float(ID_SPEED, s->osd_speed, "%.4f");

    set_check(ID_SRT_ON, s->srt_enable);
    for (int i = 0; i < 7; i++) set_check(ID_SRT_F0 + i, (s->srt_fields & k_srt_bits[i]) != 0);
    set_float(ID_SRT_X, s->srt_x, "%.1f");
    set_float(ID_SRT_Y, s->srt_y, "%.1f");
    set_float(ID_SRT_SCALE, s->srt_scale, "%.2f");

    if (g_app.custom_mb > 0) set_float(ID_SIZE_MB, g_app.custom_mb, "%g");
    else set_text_u8(H(ID_SIZE_MB), "");
    int fc = 0;
    for (int i = 0; i < 4; i++) if (s->max_fps == k_fps[i]) fc = i;
    SendMessageW(H(ID_MAX_FPS), CB_SETCURSEL, fc, 0);

    set_check(ID_LOGO_ON, s->logo_enable);
    set_text_u8(H(ID_LOGO_PATH), s->logo_path);
    SendMessageW(H(ID_LOGO_OPACITY), TBM_SETPOS, TRUE, s->logo_opacity);
    SendMessageW(H(ID_LOGO_SIZE), TBM_SETPOS, TRUE, s->logo_size);
    SendMessageW(H(ID_LOGO_MARGIN), TBM_SETPOS, TRUE, s->logo_margin);
    SendMessageW(H(ID_LOGO_POS), CB_SETCURSEL, (WPARAM)s->logo_pos, 0);
    SendMessageW(H(ID_LOGO_BLEND), CB_SETCURSEL, (WPARAM)s->logo_blend, 0);
    SendMessageW(H(ID_SRT_ALIGN), CB_SETCURSEL, (WPARAM)s->srt_align, 0);
    set_text_u8(H(ID_INTRO), s->intro_path);
    trans_buttons_update();
    set_float(ID_TRANS_S, s->join_transition_s, "%.1f");
    EnableWindow(H(ID_TRANS_S), s->join_transition != WSOSD_TRANS_NONE || s->join_transition_out != WSOSD_TRANS_NONE);
    set_text_u8(H(ID_OUTRO), s->outro_path);
    set_check(ID_BY_DATE, s->out_by_date);
    set_check(ID_UPD_AUTO, g_app.upd_auto);

    set_text_u8(H(ID_SUFFIX), s->out_suffix);
    int ec = 0;
    for (int i = 1; i < 5; i++) if (!strcmp(s->out_ext, k_exts[i])) ec = i;
    SendMessageW(H(ID_CONTAINER), CB_SETCURSEL, ec, 0);
    update_enabled();
    g_app.updating_ui--;
}

/* ------------------------------------------------------------------ */
/* елементи -> налаштування                                            */
/* ------------------------------------------------------------------ */

void settings_from_ui(void)
{
    if (g_app.updating_ui) return;
    wsosd_settings *s = &g_app.s;
    int ec = (int)SendMessageW(H(ID_ENCODER), CB_GETCURSEL, 0, 0);
    if (g_app.enc_ready && ec >= 0) {
        const char *name = ec == 0 ? "auto" : g_app.enc[ec - 1].name;
        if (strcmp(s->encoder, name)) {
            snprintf(s->encoder, sizeof(s->encoder), "%s", name);
            s->preset[0] = 0;   /* пресети в кожного кодера свої */
            set_text_u8(H(ID_PRESET), "");
        }
    }
    int dv = (int)SendMessageW(H(ID_DEVICE), CB_GETCURSEL, 0, 0);
    if (dv >= 0 && dv <= 2) s->device = (wsosd_device)dv;
    int kd = (int)SendMessageW(H(ID_CODEC), CB_GETCURSEL, 0, 0);
    if (kd >= 0 && kd <= 2) s->codec = (wsosd_codec)kd;
    s->rate_mode = get_check(ID_RATE_B) ? WSOSD_RATE_BITRATE : WSOSD_RATE_QUALITY;
    s->quality = get_int(ID_QUALITY, s->quality);
    s->bitrate_kbps = get_int(ID_BITRATE, s->bitrate_kbps / 1000) * 1000;
    get_text_u8(H(ID_PRESET), s->preset, sizeof(s->preset));
    int hc = (int)SendMessageW(H(ID_HEIGHT), CB_GETCURSEL, 0, 0);
    s->out_height = hc >= 0 && hc < 6 ? k_heights[hc] : 0;
    if (s->device != WSOSD_DEVICE_CPU) s->hw_decode = get_check(ID_HWDEC);
    s->copy_audio = get_check(ID_AUDIO);
    s->mode = get_check(ID_MODE_ALPHA) ? WSOSD_MODE_ALPHA
            : get_check(ID_MODE_CHROMA) ? WSOSD_MODE_CHROMA : WSOSD_MODE_OVERLAY;

    s->osd_enable = get_check(ID_OSD_ON);
    s->osd_offset_x = get_int(ID_OFF_X, s->osd_offset_x);
    s->osd_offset_y = get_int(ID_OFF_Y, s->osd_offset_y);
    s->osd_scale = (float)get_float(ID_OSD_SCALE, s->osd_scale);
    if (s->osd_scale < 0.3f) s->osd_scale = 0.3f;
    if (s->osd_scale > 3.0f) s->osd_scale = 3.0f;
    s->osd_time_offset_ms = get_int(ID_DELAY, s->osd_time_offset_ms);
    s->osd_speed = (float)get_float(ID_SPEED, s->osd_speed);
    if (s->osd_speed < 0.5f || s->osd_speed > 2.0f) s->osd_speed = 1.0f;

    s->srt_enable = get_check(ID_SRT_ON);
    unsigned f = 0;
    for (int i = 0; i < 7; i++) if (get_check(ID_SRT_F0 + i)) f |= k_srt_bits[i];
    s->srt_fields = f;
    s->srt_x = (float)get_float(ID_SRT_X, s->srt_x);
    s->srt_y = (float)get_float(ID_SRT_Y, s->srt_y);
    s->srt_scale = (float)get_float(ID_SRT_SCALE, s->srt_scale);

    double mb = get_float(ID_SIZE_MB, 0);
    float cmb = (mb >= 0.5 && mb <= 4000) ? (float)mb : 0;
    if (cmb > 0 && cmb != g_app.custom_mb) g_app.size_mask = 0;               /* свій розмір замість пресета */
    if (cmb <= 0 && g_app.custom_mb > 0 && !g_app.size_mask) g_app.size_mask = 16;   /* стерли — повний */
    g_app.custom_mb = cmb;
    compute_sizes(s);
    int fc = (int)SendMessageW(H(ID_MAX_FPS), CB_GETCURSEL, 0, 0);
    s->max_fps = fc >= 0 && fc < 4 ? k_fps[fc] : 0;

    s->logo_enable = get_check(ID_LOGO_ON);
    get_text_u8(H(ID_LOGO_PATH), s->logo_path, sizeof(s->logo_path));
    s->logo_opacity = (int)SendMessageW(H(ID_LOGO_OPACITY), TBM_GETPOS, 0, 0);
    s->logo_size = (int)SendMessageW(H(ID_LOGO_SIZE), TBM_GETPOS, 0, 0);
    s->logo_margin = (int)SendMessageW(H(ID_LOGO_MARGIN), TBM_GETPOS, 0, 0);
    int lp = (int)SendMessageW(H(ID_LOGO_POS), CB_GETCURSEL, 0, 0);
    if (lp >= 0 && lp < 5) s->logo_pos = lp;
    int lb = (int)SendMessageW(H(ID_LOGO_BLEND), CB_GETCURSEL, 0, 0);
    if (lb >= 0 && lb < WSOSD_BLEND_COUNT) s->logo_blend = lb;
    int sa = (int)SendMessageW(H(ID_SRT_ALIGN), CB_GETCURSEL, 0, 0);
    if (sa >= 0 && sa < 3) s->srt_align = sa;
    get_text_u8(H(ID_INTRO), s->intro_path, sizeof(s->intro_path));
    double trs = get_float(ID_TRANS_S, 0.5);
    s->join_transition_s = (float)(trs < 0.2 ? 0.2 : (trs > 3 ? 3 : trs));
    EnableWindow(H(ID_TRANS_S), s->join_transition != WSOSD_TRANS_NONE || s->join_transition_out != WSOSD_TRANS_NONE);
    get_text_u8(H(ID_OUTRO), s->outro_path, sizeof(s->outro_path));
    s->out_by_date = get_check(ID_BY_DATE);

    get_text_u8(H(ID_SUFFIX), s->out_suffix, sizeof(s->out_suffix));
    int xc = (int)SendMessageW(H(ID_CONTAINER), CB_GETCURSEL, 0, 0);
    snprintf(s->out_ext, sizeof(s->out_ext), "%s", xc > 0 && xc < 5 ? k_exts[xc] : "");
    update_enabled();
}

/* ------------------------------------------------------------------ */
/* обробка команд                                                      */
/* ------------------------------------------------------------------ */

static void pick_chroma(void)
{
    CHOOSECOLORW cc;
    memset(&cc, 0, sizeof(cc));
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = g_app.hwnd;
    cc.rgbResult = RGB(g_app.s.chroma_rgb[0], g_app.s.chroma_rgb[1], g_app.s.chroma_rgb[2]);
    cc.lpCustColors = g_custom_colors;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (ChooseColorW(&cc)) {
        g_app.s.chroma_rgb[0] = GetRValue(cc.rgbResult);
        g_app.s.chroma_rgb[1] = GetGValue(cc.rgbResult);
        g_app.s.chroma_rgb[2] = GetBValue(cc.rgbResult);
        settings_to_ui();
        preview_request();
    }
}

/* повзунки у вкладках (WM_HSCROLL від панелі) */
/* вибрані розміри -> налаштування: target_kb — найменший, sizes_kb — усі (0 = Full) */
void compute_sizes(wsosd_settings *s)
{
    static const int kb[4] = {10000, 25000, 50000, 100000};
    s->n_sizes = 0;
    s->target_kb = 0;
    /* один розмір: свій (якщо введено) або пресет; Full — без стиснення */
    int ckb = (int)(g_app.custom_mb * 1000.0f + 0.5f);
    if (ckb > 0) s->target_kb = ckb;
    else
        for (int i = 0; i < 4; i++) if (g_app.size_mask == (1 << i)) s->target_kb = kb[i];
    g_app.fit = s->target_kb > 0;
}

/* старі налаштування (кілька розмірів, прапорець «Стиснення») — до одного вибору */
void normalize_sizes(void)
{
    /* стиснення було вимкнене — повний розмір, навіть якщо в полі «Свій» лишилось старе число
       (інакше воно мовчки вмикало б стиснення, а з ним і повільніше кодування на процесорі) */
    if (!g_app.fit) {
        g_app.size_mask = 16;
        g_app.custom_mb = 0;
    } else if (g_app.custom_mb > 0) g_app.size_mask = 0;
    else {
        int m = 16;
        for (int i = 0; i < 4; i++) if (g_app.size_mask & (1 << i)) { m = 1 << i; break; }
        g_app.size_mask = m;
    }
}

void settings_on_scroll(HWND bar)
{
    if (g_app.updating_ui) return;
    int id = GetDlgCtrlID(bar);
    if (id == ID_LOGO_OPACITY || id == ID_LOGO_SIZE || id == ID_LOGO_MARGIN) {
        settings_from_ui();
        preview_request();
    }
}

LRESULT settings_command(HWND h, WPARAM wp, LPARAM lp)
{
    (void)h;
    (void)lp;
    int id = LOWORD(wp), code = HIWORD(wp);
    if (g_app.updating_ui) return 0;
    switch (id) {
    case ID_CHROMA:
        if (code == BN_CLICKED) pick_chroma();
        return 0;
    case ID_CENTER:
        g_app.s.osd_offset_x = g_app.s.osd_offset_y = 0;
        g_app.s.osd_scale = 1.0f;
        settings_to_ui();
        preview_request();
        return 0;
    case ID_RESET_TIME:
        g_app.s.osd_time_offset_ms = 0;
        g_app.s.osd_speed = 1.0f;
        settings_to_ui();
        preview_request();
        return 0;
    case ID_P10: case ID_P10 + 1: case ID_P10 + 2: case ID_P10 + 3: case ID_PFULL: {
        /* перемикач розміру: вибирається лише один; свій розмір при цьому скидається */
        int bit = id == ID_PFULL ? 4 : id - ID_P10;
        g_app.size_mask = 1 << bit;
        g_app.custom_mb = 0;
        compute_sizes(&g_app.s);
        settings_to_ui();
        preview_request();
        return 0;
    }
    case ID_LOGO_BROWSE: {
        char b[1024] = "";
        if (pick_file(g_app.hwnd, T(S_LOGO_FILE), T(S_FILTER_IMAGES),
                      L"*.png;*.svg;*.gif;*.psd;*.jpg;*.jpeg;*.bmp;*.tga", b, sizeof(b))) {
            g_app.s.logo_enable = 1;
            snprintf(g_app.s.logo_path, sizeof(g_app.s.logo_path), "%s", b);
            settings_to_ui();
            preview_request();
        }
        return 0;
    }
    case ID_LOGO_CLEAR:
        g_app.s.logo_path[0] = 0;
        g_app.s.logo_enable = 0;
        settings_to_ui();
        preview_request();
        return 0;
    case ID_INTRO_BROWSE:
    case ID_OUTRO_BROWSE: {
        char b[1024] = "";
        if (pick_file(g_app.hwnd, T(id == ID_INTRO_BROWSE ? S_INTRO : S_OUTRO), T(S_FILTER_VIDEOS),
                      L"*.mp4;*.mov;*.mkv;*.avi;*.webm;*.m4v", b, sizeof(b))) {
            char *dst = id == ID_INTRO_BROWSE ? g_app.s.intro_path : g_app.s.outro_path;
            snprintf(dst, sizeof(g_app.s.intro_path), "%s", b);
            settings_to_ui();
        }
        return 0;
    }
    case ID_INTRO_CLEAR:
        g_app.s.intro_path[0] = 0;
        settings_to_ui();
        return 0;
    case ID_OUTRO_CLEAR:
        g_app.s.outro_path[0] = 0;
        settings_to_ui();
        return 0;
    case ID_SRT_ALIGN:
        if (code == CBN_SELCHANGE) {
            /* вирівнювання одразу ставить рядок до відповідного краю або в центр */
            static const float xs[3] = {2.0f, 50.0f, 98.0f};
            int a = (int)SendMessageW(H(ID_SRT_ALIGN), CB_GETCURSEL, 0, 0);
            if (a >= 0 && a < 3) {
                g_app.s.srt_align = a;
                g_app.s.srt_x = xs[a];
                settings_to_ui();
                preview_request();
            }
        }
        return 0;
    case ID_OPEN_RESULT: {
        wsosd_batch_item it;
        if (g_app.sel >= 0 && wsosd_batch_get(g_app.batch, g_app.sel, &it) && it.state == WSOSD_JOB_DONE)
            show_in_explorer(it.out);
        else
            set_status(T(S_NO_RESULT));
        return 0;
    }
    }
    /* будь-яка інша зміна значення */
    if (code == EN_CHANGE || code == BN_CLICKED || code == CBN_SELCHANGE) {
        int before_fit = g_app.s.target_kb > 0;
        settings_from_ui();
        if (id == ID_SIZE_MB || (g_app.s.target_kb > 0) != before_fit) {
            g_app.updating_ui++;   /* не чіпаємо поле, в яке друкують */
            for (int i = 0; i < 5; i++) {
                HWND hb = H(i < 4 ? ID_P10 + i : ID_PFULL);
                LONG_PTR want = (g_app.size_mask & (1 << i)) ? CTRL_PRIMARY : CTRL_NORMAL;
                if ((GetWindowLongPtrW(hb, GWLP_USERDATA) & CTRL_KIND_MASK) != want) set_kind(hb, want);
            }
            EnableWindow(H(ID_MAX_FPS), g_app.fit);
            g_app.updating_ui--;
        }
        preview_request();
    }
    return 0;
}
