/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Верхня панель вкладок (як у сучасних програмах): «Головна» і всі блоки налаштувань —
 * OSD, SRT, Лого, Заставки, Кодування, Вихід, Програма. Вибрана вкладка відкриває свою панель
 * ліворуч від перегляду; «Головна» (або повторний клік) ховає її. */
#include "app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const wsosd_str k_tab_names[N_VTABS] = {S_TAB_OSD, S_TAB_SRT, S_TAB_LOGO, S_TAB_INTRO,
                                               S_TAB_ENCODING, S_TAB_OUTPUT, S_TAB_HELP};

/* значки Segoe Fluent Icons / Segoe MDL2 Assets для кожної вкладки (індекс у k_vtabs) */
static const wchar_t k_tab_glyph[N_VTABS] = {0xE709 /* літак */, 0xE7F0 /* субтитри */, 0xE91B /* зображення */,
                                             0xE786 /* слайди */, 0xE714 /* відео */, 0xE8B7 /* папка */,
                                             0xE946 /* інформація */};

/* значок кнопки верхньої панелі (0 — немає) */
wchar_t topbar_glyph(int id)
{
    if (id == ID_TAB_HOME) return 0xE80F;   /* будинок */
    if (id >= ID_TAB0 && id < ID_TAB0 + N_VTABS) return k_tab_glyph[id - ID_TAB0];
    return 0;
}

void setwnd_texts(void)
{
    for (int i = 0; i < N_VTABS; i++) set_text_u8(g_app.tabs[i], T(k_tab_names[i]));
    HWND th = ctl(ID_SET_THEME), lg = ctl(ID_SET_LANG);
    if (th) {
        g_app.updating_ui++;
        SendMessageW(th, CB_RESETCONTENT, 0, 0);
        static const wsosd_str tn[3] = {S_THEME_SYSTEM, S_THEME_LIGHT, S_THEME_DARK};
        for (int i = 0; i < 3; i++) {
            wchar_t *w = u8_to_w(T(tn[i]));
            SendMessageW(th, CB_ADDSTRING, 0, (LPARAM)w);
            free(w);
        }
        SendMessageW(th, CB_SETCURSEL, (WPARAM)g_app.theme_mode, 0);
        if (lg) SendMessageW(lg, CB_SETCURSEL, (WPARAM)g_app.lang, 0);
        g_app.updating_ui--;
    }
}

void setwnd_create(void)
{
    HWND home = CreateWindowExW(0, WC_BUTTONW, L"", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 1, 1, g_app.hwnd,
                                (HMENU)(INT_PTR)ID_TAB_HOME, g_app.inst, NULL);
    SetWindowLongPtrW(home, GWLP_USERDATA, CTRL_HOME_ON);
    SendMessageW(home, WM_SETFONT, (WPARAM)g_app.font, TRUE);
    for (int i = 0; i < N_VTABS; i++) {
        g_app.tabs[i] = CreateWindowExW(0, WC_BUTTONW, L"", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 1, 1,
                                        g_app.hwnd, (HMENU)(INT_PTR)(ID_TAB0 + i), g_app.inst, NULL);
        SetWindowLongPtrW(g_app.tabs[i], GWLP_USERDATA, CTRL_TOPTAB);
        SendMessageW(g_app.tabs[i], WM_SETFONT, (WPARAM)g_app.font, TRUE);
    }
    /* мова й тема — на вкладці «Програма» */
    HWND lg = ctl(ID_SET_LANG);
    if (lg) {
        SendMessageW(lg, CB_ADDSTRING, 0, (LPARAM)L"English");
        SendMessageW(lg, CB_ADDSTRING, 0, (LPARAM)L"Українська");
    }
    setwnd_texts();
}

/* розставити кнопки вкладок у смузі зверху; повертає її висоту */
int topbar_layout(int width)
{
    int h = dpi_scale(TOPBAR_H), pad = dpi_scale(6);
    HDC dc = GetDC(g_app.hwnd);
    HGDIOBJ of = SelectObject(dc, g_app.font_bold);
    int x = pad;
    SetWindowPos(GetDlgItem(g_app.hwnd, ID_TAB_HOME), NULL, x, pad / 2, dpi_scale(44), h - pad, SWP_NOZORDER | SWP_NOACTIVATE);
    x += dpi_scale(44) + pad;
    for (int i = 0; i < N_VTABS; i++) {
        wchar_t t[64];
        GetWindowTextW(g_app.tabs[i], t, 64);
        SIZE sz = {0, 0};
        GetTextExtentPoint32W(dc, t, lstrlenW(t), &sz);
        int w = sz.cx + dpi_scale(46);   /* значок + відступи */
        SetWindowPos(g_app.tabs[i], NULL, x, pad / 2, w, h - pad, SWP_NOZORDER | SWP_NOACTIVATE);
        x += w + dpi_scale(2);
    }
    SelectObject(dc, of);
    ReleaseDC(g_app.hwnd, dc);
    (void)width;
    return h;
}

/* відкрити вкладку налаштувань (за замовчуванням — «Кодування») */
void setwnd_show(void)
{
    settings_show_tab(g_app.cur_tab >= 0 ? g_app.cur_tab : TAB_OSD);
}
