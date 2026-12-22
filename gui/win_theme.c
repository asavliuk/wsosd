/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Оформлення: світла / темна / системна тема.
 *
 * Класичні елементи Windows не мають офіційної темної теми, тому:
 *  - вкладки, кнопки, прогрес, рядок стану, заголовки таблиці й повзунок часу
 *    малюємо самі (однаково в обох темах);
 *  - полям, спискам і прапорцям задаємо кольори через WM_CTLCOLOR*;
 *  - де Windows 10 1809+ / 11 має темні варіанти (DarkMode_Explorer, DarkMode_CFD,
 *    темний заголовок вікна) — вмикаємо їх; на старіших системах ці виклики
 *    просто не знаходяться і пропускаються. */
#include "app.h"

#include <uxtheme.h>
#include <math.h>
#include <string.h>

theme_t g_theme;

/* ------------------------------------------------------------------ */
/* недокументовані функції uxtheme (Windows 10 1809+)                 */
/* ------------------------------------------------------------------ */

typedef int(WINAPI *set_app_mode_fn)(int);            /* №135 SetPreferredAppMode    */
typedef BOOL(WINAPI *allow_dark_fn)(HWND, BOOL);      /* №133 AllowDarkModeForWindow */
typedef void(WINAPI *flush_fn)(void);                 /* №136 FlushMenuThemes        */
typedef HRESULT(WINAPI *dwm_attr_fn)(HWND, DWORD, LPCVOID, DWORD);
typedef LONG(WINAPI *rtl_ver_fn)(OSVERSIONINFOW *);

static set_app_mode_fn p_set_app_mode;
static allow_dark_fn p_allow_dark;
static flush_fn p_flush_menu;
static dwm_attr_fn p_dwm_attr;
static int g_win_build;

static void load_apis(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    rtl_ver_fn rv = (rtl_ver_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (rv) {
        OSVERSIONINFOW vi;
        memset(&vi, 0, sizeof(vi));
        vi.dwOSVersionInfoSize = sizeof(vi);
        if (rv(&vi) == 0) g_win_build = (int)vi.dwBuildNumber;
    }
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (dwm) p_dwm_attr = (dwm_attr_fn)(void *)GetProcAddress(dwm, "DwmSetWindowAttribute");
    /* недокументовані номери — лише на збірках, де вони точно такі */
    if (g_win_build >= 17763) {
        HMODULE ux = LoadLibraryW(L"uxtheme.dll");
        if (ux) {
            p_allow_dark = (allow_dark_fn)(void *)GetProcAddress(ux, MAKEINTRESOURCEA(133));
            p_set_app_mode = (set_app_mode_fn)(void *)GetProcAddress(ux, MAKEINTRESOURCEA(135));
            p_flush_menu = (flush_fn)(void *)GetProcAddress(ux, MAKEINTRESOURCEA(136));
        }
    }
}

int theme_system_is_dark(void)
{
    DWORD v = 1, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &v, &sz) != ERROR_SUCCESS)
        return 0;
    return v == 0;
}

/* ------------------------------------------------------------------ */
/* палітра                                                             */
/* ------------------------------------------------------------------ */

static void set_brush(HBRUSH *b, COLORREF c)
{
    if (*b) DeleteObject(*b);
    *b = CreateSolidBrush(c);
}

static void make_palette(int dark)
{
    g_theme.dark = dark;
    if (dark) {
        g_theme.bg = RGB(32, 32, 32);
        g_theme.panel = RGB(43, 43, 43);
        g_theme.text = RGB(240, 240, 240);
        g_theme.text_dim = RGB(160, 160, 160);
        g_theme.edit_bg = RGB(28, 28, 28);
        g_theme.border = RGB(70, 70, 70);
        g_theme.btn = RGB(55, 55, 55);
        g_theme.btn_down = RGB(75, 75, 75);
        g_theme.accent = RGB(76, 194, 255);
        g_theme.accent_text = RGB(0, 0, 0);
        g_theme.sel = RGB(52, 77, 99);
    } else {
        g_theme.bg = RGB(243, 243, 243);
        g_theme.panel = RGB(251, 251, 251);
        g_theme.text = RGB(27, 27, 27);
        g_theme.text_dim = RGB(100, 100, 100);
        g_theme.edit_bg = RGB(255, 255, 255);
        g_theme.border = RGB(208, 208, 208);
        g_theme.btn = RGB(253, 253, 253);
        g_theme.btn_down = RGB(230, 230, 230);
        g_theme.accent = RGB(0, 103, 192);
        g_theme.accent_text = RGB(255, 255, 255);
        g_theme.sel = RGB(204, 228, 247);
    }
    set_brush(&g_theme.b_bg, g_theme.bg);
    set_brush(&g_theme.b_panel, g_theme.panel);
    set_brush(&g_theme.b_edit, g_theme.edit_bg);
    set_brush(&g_theme.b_btn, g_theme.btn);
    set_brush(&g_theme.b_border, g_theme.border);
    set_brush(&g_theme.b_accent, g_theme.accent);
}

/* ------------------------------------------------------------------ */
/* застосування до вікон                                               */
/* ------------------------------------------------------------------ */

static void theme_window(HWND h, const wchar_t *dark_theme)
{
    if (p_allow_dark) p_allow_dark(h, g_theme.dark);
    if (g_theme.dark && dark_theme) SetWindowTheme(h, dark_theme, NULL);
    else SetWindowTheme(h, NULL, NULL);
}

void theme_control(HWND h)
{
    wchar_t cls[64];
    GetClassNameW(h, cls, 64);
    if (!_wcsicmp(cls, WC_BUTTONW)) {
        LONG st = GetWindowLongW(h, GWL_STYLE) & BS_TYPEMASK;
        if (st == BS_AUTOCHECKBOX || st == BS_CHECKBOX || st == BS_AUTORADIOBUTTON || st == BS_RADIOBUTTON) {
            /* тематичні прапорці ігнорують колір тексту; у темній темі — класичний вигляд */
            if (g_theme.dark) SetWindowTheme(h, L"", L"");
            else SetWindowTheme(h, NULL, NULL);
        }
    } else if (!_wcsicmp(cls, WC_EDITW) || !_wcsicmp(cls, WC_COMBOBOXW)) {
        theme_window(h, L"DarkMode_CFD");
    } else if (!_wcsicmp(cls, WC_LISTVIEWW)) {
        theme_window(h, L"DarkMode_Explorer");
        if (!g_theme.dark) SetWindowTheme(h, L"Explorer", NULL);
        SendMessageW(h, LVM_SETBKCOLOR, 0, (LPARAM)g_theme.edit_bg);
        SendMessageW(h, LVM_SETTEXTBKCOLOR, 0, (LPARAM)g_theme.edit_bg);
        SendMessageW(h, LVM_SETTEXTCOLOR, 0, (LPARAM)g_theme.text);
        HWND hdr = (HWND)SendMessageW(h, LVM_GETHEADER, 0, 0);
        if (hdr) theme_window(hdr, L"DarkMode_ItemsView");
    } else if (!_wcsicmp(cls, UPDOWN_CLASSW) || !_wcsicmp(cls, TRACKBAR_CLASSW)) {
        theme_window(h, L"DarkMode_Explorer");
    }
}

static BOOL CALLBACK enum_child(HWND h, LPARAM lp)
{
    (void)lp;
    theme_control(h);
    return TRUE;
}

void theme_apply(int mode)
{
    load_apis();
    int dark = mode == THEME_DARK || (mode == THEME_SYSTEM && theme_system_is_dark());
    make_palette(dark);
    if (p_set_app_mode) p_set_app_mode(dark ? 2 : 3);   /* ForceDark / ForceLight */
    if (p_flush_menu) p_flush_menu();
    HWND wins[2] = {g_app.hwnd, g_app.settings_wnd};   /* головне вікно й вікно налаштувань */
    for (int i = 0; i < 2; i++) {
        HWND w = wins[i];
        if (!w) continue;
        if (p_allow_dark) p_allow_dark(w, dark);
        if (p_dwm_attr) {
            BOOL v = dark;
            /* 20 — DWMWA_USE_IMMERSIVE_DARK_MODE; 19 — те саме на Windows 10 до 20H1 */
            if (FAILED(p_dwm_attr(w, 20, &v, sizeof(v)))) p_dwm_attr(w, 19, &v, sizeof(v));
        }
        EnumChildWindows(w, enum_child, 0);
        RedrawWindow(w, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
    }
}

/* ------------------------------------------------------------------ */
/* кольори стандартних елементів                                       */
/* ------------------------------------------------------------------ */

HBRUSH theme_ctlcolor(UINT msg, HDC dc, HWND ctl, int on_panel)
{
    switch (msg) {
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        SetTextColor(dc, g_theme.text);
        SetBkColor(dc, g_theme.edit_bg);
        return g_theme.b_edit;
    case WM_CTLCOLORSTATIC: {
        /* поле тільки для читання або вимкнене — як поле, а не як підпис */
        wchar_t cls[32];
        GetClassNameW(ctl, cls, 32);
        if (!_wcsicmp(cls, WC_EDITW)) {
            SetTextColor(dc, g_theme.text_dim);
            SetBkColor(dc, g_theme.edit_bg);
            return g_theme.b_edit;
        }
        int dim = (GetWindowLongPtrW(ctl, GWLP_USERDATA) & CTRL_DIM) != 0;
        SetTextColor(dc, dim ? g_theme.text_dim : g_theme.text);
        SetBkColor(dc, on_panel ? g_theme.panel : g_theme.bg);
        SetBkMode(dc, TRANSPARENT);
        return on_panel ? g_theme.b_panel : g_theme.b_bg;
    }
    case WM_CTLCOLORBTN:
        SetTextColor(dc, g_theme.text);
        SetBkColor(dc, on_panel ? g_theme.panel : g_theme.bg);
        return on_panel ? g_theme.b_panel : g_theme.b_bg;
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* власне малювання                                                    */
/* ------------------------------------------------------------------ */

static void fill(HDC dc, const RECT *r, COLORREF c)
{
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, r, b);
    DeleteObject(b);
}

static void frame(HDC dc, const RECT *r, COLORREF c)
{
    HBRUSH b = CreateSolidBrush(c);
    FrameRect(dc, r, b);
    DeleteObject(b);
}

static COLORREF mix(COLORREF a, COLORREF b, int k /* 0..255 частка b */)
{
    return RGB((GetRValue(a) * (255 - k) + GetRValue(b) * k) / 255, (GetGValue(a) * (255 - k) + GetGValue(b) * k) / 255,
               (GetBValue(a) * (255 - k) + GetBValue(b) * k) / 255);
}

/* системний шрифт значків (Windows 11 — Segoe Fluent Icons, Windows 10 — Segoe MDL2 Assets); NULL — немає */
static HFONT icon_font_get(HDC dc, int px)
{
    static HFONT f_cache[2];
    static int px_cache[2], none;
    int slot = px > dpi_scale(17);
    if (f_cache[slot] && px_cache[slot] == px) return f_cache[slot];
    if (none) return NULL;
    if (f_cache[slot]) DeleteObject(f_cache[slot]);
    f_cache[slot] = NULL;
    static const wchar_t *faces[2] = {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"};
    for (int i = 0; i < 2 && !f_cache[slot]; i++) {
        HFONT f = CreateFontW(-px, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, faces[i]);
        wchar_t got[64] = L"";
        HGDIOBJ prev = SelectObject(dc, f);
        GetTextFaceW(dc, 64, got);
        SelectObject(dc, prev);
        if (!_wcsicmp(got, faces[i])) f_cache[slot] = f;
        else DeleteObject(f);
    }
    if (!f_cache[slot]) none = 1;
    px_cache[slot] = px;
    return f_cache[slot];
}

/* простий будиночок, якщо системного шрифту значків немає */
static void draw_house(HDC dc, int cx, int cy, COLORREF c)
{
    int s = dpi_scale(8);
    HPEN p = CreatePen(PS_SOLID, dpi_scale(2), c);
    HGDIOBJ op = SelectObject(dc, p), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    POINT roof[3] = {{cx - s - 2, cy - 1}, {cx, cy - s - 2}, {cx + s + 2, cy - 1}};
    Polyline(dc, roof, 3);
    Rectangle(dc, cx - s + 2, cy - 2, cx + s - 1, cy + s);
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(p);
}

/* кнопки (BS_OWNERDRAW), включно з кнопками-вкладками */
void theme_draw_button(const DRAWITEMSTRUCT *di, int on_panel)
{
    HDC dc = di->hDC;
    RECT r = di->rcItem;
    int kind = (int)(GetWindowLongPtrW(di->hwndItem, GWLP_USERDATA) & CTRL_KIND_MASK);
    int pressed = (di->itemState & ODS_SELECTED) != 0;
    int disabled = (di->itemState & ODS_DISABLED) != 0;
    int focus = (di->itemState & ODS_FOCUS) != 0 && !(di->itemState & ODS_NOFOCUSRECT);
    wchar_t text[256];
    GetWindowTextW(di->hwndItem, text, 256);
    COLORREF base = on_panel ? g_theme.panel : g_theme.bg;
    HGDIOBJ of = SelectObject(dc, g_app.font);
    SetBkMode(dc, TRANSPARENT);

    if (kind == CTRL_TRANS || kind == CTRL_TRANS_ON) {
        /* одноколірний значок переходу (кадр-прямокутник):
           0 — різкий стик (вертикальна риска через кадр), 1 — наплив (заливка, що «розчиняється»),
           2 — через чорний (залитий нижній трикутник), 3 — через білий (залитий верхній трикутник) */
        int type = (int)((GetWindowLongPtrW(di->hwndItem, GWLP_USERDATA) >> CTRL_ICON_SHIFT) & 0xFF);
        int on = kind == CTRL_TRANS_ON;
        COLORREF fg = disabled ? g_theme.text_dim : (on ? g_theme.accent : g_theme.text);
        fill(dc, &r, on ? mix(base, g_theme.accent, 40) : base);
        int h = r.bottom - r.top;
        int fw = dpi_scale(22), fh = dpi_scale(12);
        if (fh > h - dpi_scale(8)) fh = h - dpi_scale(8);
        int x0 = (r.left + r.right - fw) / 2, y0 = (r.top + r.bottom - fh) / 2, x1 = x0 + fw, y1 = y0 + fh;
        int pw = dpi_scale(2) > 1 ? dpi_scale(2) - 1 : 1;
        HPEN pen = CreatePen(PS_SOLID, pw, fg);
        HBRUSH br = CreateSolidBrush(fg);
        HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, x0, y0, x1 + 1, y1 + 1);
        SelectObject(dc, br);
        if (type == 0) {
            int cx = (x0 + x1) / 2, ex = dpi_scale(4);
            RECT ln = {cx - pw / 2 - 1, y0 - ex, cx + pw / 2 + 1, y1 + ex + 1};
            fill(dc, &ln, fg);
        } else if (type == 1) {
            RECT fl = {x0, y0, x0 + fw * 2 / 5, y1 + 1};
            fill(dc, &fl, fg);
            /* смужки, що тоншають і коротшають — «розчинення» */
            int xs = x0 + fw * 2 / 5 + dpi_scale(2);
            for (int k = 0; k < 3; k++) {
                int bw = k == 0 ? dpi_scale(2) : 1, inset = fh * (k + 1) / 8;
                RECT st = {xs, y0 + inset, xs + bw, y1 + 1 - inset};
                fill(dc, &st, fg);
                xs += bw + dpi_scale(2) + k;
            }
        } else {
            POINT tri[3];
            if (type == 2) { tri[0].x = x0; tri[0].y = y0; tri[1].x = x0; tri[1].y = y1; tri[2].x = x1; tri[2].y = y1; }
            else { tri[0].x = x0; tri[0].y = y0; tri[1].x = x1; tri[1].y = y0; tri[2].x = x1; tri[2].y = y1; }
            Polygon(dc, tri, 3);
        }
        SelectObject(dc, op);
        SelectObject(dc, ob);
        DeleteObject(pen);
        DeleteObject(br);
        /* рамка кнопки: вибрана — акцентна */
        HBRUSH fr = CreateSolidBrush(on ? g_theme.accent : g_theme.border);
        FrameRect(dc, &r, fr);
        if (on) {
            RECT o = r;
            InflateRect(&o, -1, -1);
            FrameRect(dc, &o, fr);
        }
        DeleteObject(fr);
        SelectObject(dc, of);
        return;
    }
    if (kind == CTRL_PLAY) {
        /* «Грати» — трикутник; під час відтворення «Пауза» — дві смужки */
        COLORREF bg = pressed ? mix(g_theme.btn, g_theme.text, 30) : (focus ? mix(g_theme.btn, g_theme.text, 12) : g_theme.btn);
        if (disabled) bg = g_theme.btn;
        fill(dc, &r, base);
        HBRUSH bb = CreateSolidBrush(bg);
        HPEN bp = CreatePen(PS_SOLID, 1, g_theme.border);
        HGDIOBJ ob = SelectObject(dc, bb), op = SelectObject(dc, bp);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, dpi_scale(8), dpi_scale(8));
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(bb);
        DeleteObject(bp);
        COLORREF fg = disabled ? g_theme.text_dim : g_theme.text;
        int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, s = dpi_scale(9);
        HBRUSH ib = CreateSolidBrush(fg);
        HPEN ip = CreatePen(PS_SOLID, 1, fg);
        ob = SelectObject(dc, ib);
        op = SelectObject(dc, ip);
        if (preview_playing()) {
            int bw = dpi_scale(4), gap = dpi_scale(3);
            Rectangle(dc, cx - gap - bw, cy - s, cx - gap, cy + s);
            Rectangle(dc, cx + gap, cy - s, cx + gap + bw, cy + s);
        } else {
            POINT tri[3] = {{cx - s * 2 / 3, cy - s}, {cx - s * 2 / 3, cy + s}, {cx + s, cy}};
            Polygon(dc, tri, 3);
        }
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(ib);
        DeleteObject(ip);
        SelectObject(dc, of);
        return;
    }
    if (kind == CTRL_HOME || kind == CTRL_HOME_ON || kind == CTRL_TOPTAB || kind == CTRL_TOPTAB_ON) {
        /* верхня смуга вкладок: значок + підпис; «Головна» — лише значок, активна — зелена */
        int on = kind == CTRL_HOME_ON || kind == CTRL_TOPTAB_ON, home = kind == CTRL_HOME || kind == CTRL_HOME_ON;
        COLORREF bg = g_theme.panel;
        if (home && on) bg = RGB(0x2e, 0xa0, 0x43);
        else if (on) bg = mix(g_theme.panel, g_theme.text, 28);
        else if (pressed) bg = mix(g_theme.panel, g_theme.text, 40);
        fill(dc, &r, g_theme.panel);
        RECT b = r;
        HBRUSH bb = CreateSolidBrush(bg);
        HPEN np = (HPEN)GetStockObject(NULL_PEN);
        HGDIOBJ obb = SelectObject(dc, bb), opp = SelectObject(dc, np);
        RoundRect(dc, b.left, b.top, b.right + 1, b.bottom + 1, dpi_scale(6), dpi_scale(6));
        SelectObject(dc, obb);
        SelectObject(dc, opp);
        DeleteObject(bb);
        COLORREF fg = home && on ? RGB(255, 255, 255) : (on ? g_theme.text : g_theme.text_dim);
        wchar_t g = topbar_glyph((int)di->CtlID);
        HFONT icf = icon_font_get(dc, dpi_scale(16));
        int ix = home ? (r.left + r.right) / 2 : r.left + dpi_scale(17), cy = (r.top + r.bottom) / 2;
        SetTextColor(dc, fg);
        if (icf && g) {
            SelectObject(dc, icf);
            RECT ir = {ix - dpi_scale(12), r.top, ix + dpi_scale(12), r.bottom};
            DrawTextW(dc, &g, 1, &ir, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (home) {
            draw_house(dc, ix, cy, fg);
        }
        if (!home) {
            SelectObject(dc, on ? g_app.font_bold : g_app.font);
            RECT tr = r;
            tr.left += (icf && g) ? dpi_scale(32) : dpi_scale(12);
            DrawTextW(dc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        if (on && !home) {   /* акцентна риска знизу */
            RECT u = {r.left + dpi_scale(10), r.bottom - dpi_scale(3), r.right - dpi_scale(10), r.bottom};
            fill(dc, &u, g_theme.accent);
        }
        SelectObject(dc, of);
        return;
    }
    if (kind == CTRL_TAB || kind == CTRL_TAB_ON) {
        int on = kind == CTRL_TAB_ON;
        fill(dc, &r, on ? g_theme.panel : base);
        if (on) {
            RECT u = {r.left + dpi_scale(8), r.bottom - dpi_scale(3), r.right - dpi_scale(8), r.bottom};
            fill(dc, &u, g_theme.accent);
            SelectObject(dc, g_app.font_bold);
        }
        SetTextColor(dc, on ? g_theme.text : g_theme.text_dim);
        DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else if (kind == CTRL_GEAR) {
        /* шестерня: зубці по колу + отвір */
        fill(dc, &r, base);
        COLORREF bg = pressed ? g_theme.btn_down : g_theme.btn;
        HBRUSH bb = CreateSolidBrush(bg);
        FillRect(dc, &r, bb);
        DeleteObject(bb);
        int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        /* системна іконка налаштувань (Windows 11 — Segoe Fluent Icons, Windows 10 — Segoe MDL2 Assets);
           якщо такого шрифту немає — малюємо шестерню самі */
        static HFONT icon_font;
        static UINT icon_dpi;
        static int icon_none;
        if (icon_dpi != g_app.dpi) {
            if (icon_font) DeleteObject(icon_font);
            icon_font = NULL;
            icon_none = 0;
            icon_dpi = g_app.dpi;
        }
        if (!icon_font && !icon_none) {
            static const wchar_t *faces[2] = {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"};
            for (int i = 0; i < 2 && !icon_font; i++) {
                HFONT f = CreateFontW(-dpi_scale(16), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                      CLEARTYPE_QUALITY, 0, faces[i]);
                wchar_t got[64] = L"";
                HGDIOBJ prev = SelectObject(dc, f);
                GetTextFaceW(dc, 64, got);
                SelectObject(dc, prev);
                if (!_wcsicmp(got, faces[i])) icon_font = f;   /* інакше Windows підставила інший шрифт */
                else DeleteObject(f);
            }
            if (!icon_font) icon_none = 1;
        }
        if (icon_font) {
            fill(dc, &r, base);
            HBRUSH bb2 = CreateSolidBrush(pressed ? g_theme.btn_down : g_theme.btn);
            FillRect(dc, &r, bb2);
            DeleteObject(bb2);
            SelectObject(dc, icon_font);
            SetTextColor(dc, disabled ? g_theme.text_dim : g_theme.text);
            DrawTextW(dc, L"\xE713", 1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (focus) {
                RECT fr = r;
                InflateRect(&fr, -dpi_scale(3), -dpi_scale(3));
                frame(dc, &fr, g_theme.accent);
            }
            SelectObject(dc, of);
            return;
        }
        double R = dpi_scale(9), Ri = dpi_scale(6.5), Rh = dpi_scale(3);
        POINT pts[48];
        int np = 0;
        for (int i = 0; i < 8; i++) {   /* 8 зубців, кожен — 4 точки контуру */
            double a0 = (i * 45.0 - 11) * 3.14159265 / 180, a1 = (i * 45.0 + 11) * 3.14159265 / 180;
            double b0 = (i * 45.0 - 22.5) * 3.14159265 / 180, b1 = (i * 45.0 + 22.5) * 3.14159265 / 180;
            pts[np].x = cx + (int)lround(Ri * cos(b0)); pts[np++].y = cy + (int)lround(Ri * sin(b0));
            pts[np].x = cx + (int)lround(R * cos(a0)); pts[np++].y = cy + (int)lround(R * sin(a0));
            pts[np].x = cx + (int)lround(R * cos(a1)); pts[np++].y = cy + (int)lround(R * sin(a1));
            pts[np].x = cx + (int)lround(Ri * cos(b1)); pts[np++].y = cy + (int)lround(Ri * sin(b1));
        }
        COLORREF gc = disabled ? g_theme.text_dim : g_theme.text;
        HBRUSH gb = CreateSolidBrush(gc);
        HPEN gp = CreatePen(PS_SOLID, 1, gc);
        HGDIOBJ ob = SelectObject(dc, gb), op = SelectObject(dc, gp);
        Polygon(dc, pts, np);
        HBRUSH hb = CreateSolidBrush(bg);
        SelectObject(dc, hb);
        Ellipse(dc, cx - (int)Rh, cy - (int)Rh, cx + (int)Rh + 1, cy + (int)Rh + 1);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(gb);
        DeleteObject(gp);
        DeleteObject(hb);
        if (focus) {
            RECT fr = r;
            InflateRect(&fr, -dpi_scale(3), -dpi_scale(3));
            frame(dc, &fr, g_theme.accent);
        }
    } else if (kind == CTRL_FONTBTN || kind == CTRL_FONTBTN_ON) {
        /* кнопка вбудованого шрифту: значок-бейдж і назва */
        int on = kind == CTRL_FONTBTN_ON;
        int icon = (int)((GetWindowLongPtrW(di->hwndItem, GWLP_USERDATA) >> CTRL_ICON_SHIFT) & 0x0F);
        fill(dc, &r, base);
        COLORREF bg = on ? mix(g_theme.btn, g_theme.accent, g_theme.dark ? 70 : 40) : g_theme.btn;
        if (pressed) bg = g_theme.btn_down;
        HBRUSH b = CreateSolidBrush(bg);
        HPEN p = CreatePen(PS_SOLID, on ? dpi_scale(2) : 1, on ? g_theme.accent : g_theme.border);
        HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
        int rad = dpi_scale(8);
        RoundRect(dc, r.left + 1, r.top + 1, r.right, r.bottom, rad, rad);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(b);
        DeleteObject(p);
        /* бейдж: власні прості значки (кольорова плашка з літерами) */
        static const COLORREF k_bg[4] = {RGB(0, 0, 0), RGB(255, 184, 28), RGB(30, 136, 229), RGB(46, 160, 67)};
        static const COLORREF k_fg[4] = {RGB(255, 255, 255), RGB(28, 28, 28), RGB(255, 255, 255), RGB(255, 255, 255)};
        static const wchar_t *k_txt[4] = {L"A", L"BF", L"iN", L"AP"};
        if (icon > 3) icon = 0;
        int bs = dpi_scale(26);
        int cx = (r.left + r.right) / 2, top = r.top + dpi_scale(6);
        RECT badge = {cx - bs / 2, top, cx + bs / 2, top + bs};
        COLORREF bc = icon == 0 ? g_theme.accent : k_bg[icon];
        HBRUSH bb = CreateSolidBrush(disabled ? g_theme.border : bc);
        HPEN bp = CreatePen(PS_SOLID, 1, disabled ? g_theme.border : bc);
        ob = SelectObject(dc, bb);
        op = SelectObject(dc, bp);
        if (icon == 0) Ellipse(dc, badge.left, badge.top, badge.right, badge.bottom);
        else RoundRect(dc, badge.left, badge.top, badge.right, badge.bottom, dpi_scale(7), dpi_scale(7));
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(bb);
        DeleteObject(bp);
        SelectObject(dc, g_app.font_bold);
        SetTextColor(dc, icon == 0 ? g_theme.accent_text : k_fg[icon]);
        DrawTextW(dc, k_txt[icon], -1, &badge, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, on ? g_app.font_bold : g_app.font);
        SetTextColor(dc, disabled ? g_theme.text_dim : g_theme.text);
        RECT tr = {r.left + 2, badge.bottom + dpi_scale(2), r.right - 2, r.bottom - dpi_scale(3)};
        DrawTextW(dc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (focus) {
            RECT fr = r;
            InflateRect(&fr, -dpi_scale(3), -dpi_scale(3));
            frame(dc, &fr, g_theme.accent);
        }
    } else {
        /* «Старт» — зелена, «Стоп» — червона, інші головні — акцентний колір */
        COLORREF acc = kind == CTRL_START ? RGB(34, 160, 72) : (kind == CTRL_STOP ? RGB(205, 50, 50) : g_theme.accent);
        int primary = (kind == CTRL_PRIMARY || kind == CTRL_START || kind == CTRL_STOP) && !disabled;
        COLORREF bg = primary ? acc : g_theme.btn;
        if (pressed) bg = primary ? mix(acc, RGB(0, 0, 0), 70) : g_theme.btn_down;
        fill(dc, &r, base);
        HBRUSH b = CreateSolidBrush(bg);
        HPEN p = CreatePen(PS_SOLID, 1, primary ? acc : g_theme.border);
        HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
        int rad = dpi_scale(6);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(b);
        DeleteObject(p);
        SetTextColor(dc, disabled ? g_theme.text_dim
                                  : (primary ? (kind == CTRL_PRIMARY ? g_theme.accent_text : RGB(255, 255, 255))
                                             : g_theme.text));
        if (primary) SelectObject(dc, g_app.font_bold);
        DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (focus) {
            RECT fr = r;
            InflateRect(&fr, -dpi_scale(3), -dpi_scale(3));
            frame(dc, &fr, g_theme.accent);
        }
    }
    SelectObject(dc, of);
}

/* індикатор прогресу (SS_OWNERDRAW); значення 0..1000 у GWLP_USERDATA старших бітах */
void theme_draw_progress(const DRAWITEMSTRUCT *di, int value_1000)
{
    RECT r = di->rcItem;
    fill(di->hDC, &r, g_theme.edit_bg);
    frame(di->hDC, &r, g_theme.border);
    if (value_1000 > 0) {
        RECT v = r;
        InflateRect(&v, -1, -1);
        v.right = v.left + (v.right - v.left) * value_1000 / 1000;
        fill(di->hDC, &v, g_theme.accent);
    }
}

/* заголовки колонок таблиці (HDF_OWNERDRAW) */
void theme_draw_header(const DRAWITEMSTRUCT *di)
{
    RECT r = di->rcItem;
    fill(di->hDC, &r, g_theme.panel);
    RECT line = {r.right - 1, r.top + dpi_scale(4), r.right, r.bottom - dpi_scale(4)};
    fill(di->hDC, &line, g_theme.border);
    RECT bot = {r.left, r.bottom - 1, r.right, r.bottom};
    fill(di->hDC, &bot, g_theme.border);
    wchar_t text[128];
    HDITEMW hi;
    memset(&hi, 0, sizeof(hi));
    hi.mask = HDI_TEXT;
    hi.pszText = text;
    hi.cchTextMax = 128;
    SendMessageW(di->hwndItem, HDM_GETITEMW, di->itemID, (LPARAM)&hi);
    HGDIOBJ of = SelectObject(di->hDC, g_app.font);
    SetBkMode(di->hDC, TRANSPARENT);
    SetTextColor(di->hDC, g_theme.text_dim);
    r.left += dpi_scale(6);
    if (di->itemID == 0) {
        /* прапорець «усі»: порожній, «—» (частина позначена) або галочка */
        int sz = dpi_scale(13), ll = queue_label_left();
        int x = di->rcItem.left + (ll - sz) / 2, y = (di->rcItem.top + di->rcItem.bottom - sz) / 2;
        draw_check_box(di->hDC, x, y, queue_check_state());
        header_draw_eye(di->hDC, &di->rcItem);
        r.left = di->rcItem.left + ll + dpi_scale(26) + dpi_scale(2);   /* як текст у рядках */
    }
    DrawTextW(di->hDC, text, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(di->hDC, of);
}

/* повзунок часу: доріжка, виділений відрізок, бігунок */
LRESULT theme_trackbar_customdraw(NMCUSTOMDRAW *cd)
{
    if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (cd->dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;
    HDC dc = cd->hdc;
    if (cd->dwItemSpec == TBCD_CHANNEL) {
        RECT r = cd->rc;
        int cy = (r.top + r.bottom) / 2, hh = dpi_scale(2);
        RECT ch = {r.left, cy - hh, r.right, cy + hh};
        fill(dc, &ch, g_theme.border);
        /* відрізок «Початок – Кінець» */
        LRESULT s0 = SendMessageW(cd->hdr.hwndFrom, TBM_GETSELSTART, 0, 0);
        LRESULT s1 = SendMessageW(cd->hdr.hwndFrom, TBM_GETSELEND, 0, 0);
        LRESULT mx = SendMessageW(cd->hdr.hwndFrom, TBM_GETRANGEMAX, 0, 0);
        if (s1 > s0 && mx > 0 && !(s0 == 0 && s1 == mx)) {
            RECT sel = ch;
            sel.left = r.left + (LONG)((r.right - r.left) * s0 / mx);
            sel.right = r.left + (LONG)((r.right - r.left) * s1 / mx);
            InflateRect(&sel, 0, dpi_scale(2));
            fill(dc, &sel, g_theme.accent);
        }
        return CDRF_SKIPDEFAULT;
    }
    if (cd->dwItemSpec == TBCD_THUMB) {
        RECT r = cd->rc;
        HBRUSH b = CreateSolidBrush(g_theme.accent);
        HPEN p = CreatePen(PS_SOLID, 1, g_theme.dark ? g_theme.bg : RGB(255, 255, 255));
        HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
        int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, rad = dpi_scale(7);
        Ellipse(dc, cx - rad, cy - rad, cx + rad + 1, cy + rad + 1);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(b);
        DeleteObject(p);
        return CDRF_SKIPDEFAULT;
    }
    if (cd->dwItemSpec == TBCD_TICS) return CDRF_SKIPDEFAULT;
    return CDRF_DODEFAULT;
}
