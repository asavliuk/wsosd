/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Стрічка підрізки, як у «Фото» на iPhone: мініатюри кадрів, жовта рамка з ручками
 * початку й кінця, біла риска поточного кадру. Тягнути ручки — змінити відрізок,
 * клік або перетягування деінде — перейти до цього моменту. */
#include "app.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define YELLOW RGB(255, 196, 0)

static struct {
    HWND hwnd;
    double dur, t, a, b;      /* b = 0 — до кінця */
    int has_range;            /* відрізок задано (ручки не на краях) */
    HBITMAP thumbs;           /* стрічка мініатюр (DIB), може бути NULL */
    int tw, th, n;
    int drag;                 /* 0 — ні, 1 — ліва ручка, 2 — права, 3 — бігунок */
} T_;

static int handle_w(void) { return dpi_scale(14); }

/* прямокутник області кадрів (між місцями під ручки) */
static RECT strip_rect(void)
{
    RECT rc;
    GetClientRect(T_.hwnd, &rc);
    int hw = handle_w();
    rc.left += hw;
    rc.right -= hw;
    rc.top += dpi_scale(4);
    rc.bottom -= dpi_scale(4);
    return rc;
}

static int t_to_x(double t)
{
    RECT r = strip_rect();
    if (T_.dur <= 0) return r.left;
    return r.left + (int)lrint((r.right - r.left) * t / T_.dur);
}

static double x_to_t(int x)
{
    RECT r = strip_rect();
    if (r.right <= r.left || T_.dur <= 0) return 0;
    double t = (double)(x - r.left) / (r.right - r.left) * T_.dur;
    return t < 0 ? 0 : (t > T_.dur ? T_.dur : t);
}

static double end_t(void) { return T_.b > 0 ? T_.b : T_.dur; }

void trim_set(double dur, double t, double a, double b)
{
    T_.dur = dur;
    T_.t = t;
    T_.a = a;
    T_.b = b;
    T_.has_range = a > 0 || b > 0;
    if (T_.hwnd) InvalidateRect(T_.hwnd, NULL, FALSE);
}

int trim_dragging(void) { return T_.drag != 0; }

void trim_set_time(double t)
{
    T_.t = t;
    if (T_.hwnd) InvalidateRect(T_.hwnd, NULL, FALSE);
}

/* rgba: n мініатюр tw×th підряд; NULL — прибрати */
void trim_set_thumbs(const uint8_t *rgba, int tw, int th, int n)
{
    if (T_.thumbs) DeleteObject(T_.thumbs);
    T_.thumbs = NULL;
    T_.n = 0;
    if (rgba && tw > 0 && th > 0 && n > 0) {
        BITMAPINFO bi;
        memset(&bi, 0, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = tw * n;
        bi.bmiHeader.biHeight = -th;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        void *bits = NULL;
        HDC dc = GetDC(NULL);
        T_.thumbs = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        ReleaseDC(NULL, dc);
        if (T_.thumbs && bits) {
            /* кадри стоять поруч по горизонталі; RGBA -> BGRA */
            uint8_t *d = (uint8_t *)bits;
            for (int y = 0; y < th; y++)
                for (int i = 0; i < n; i++)
                    for (int x = 0; x < tw; x++) {
                        const uint8_t *s = rgba + (((size_t)i * th + y) * tw + x) * 4;
                        uint8_t *o = d + ((size_t)y * tw * n + (size_t)i * tw + x) * 4;
                        o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; o[3] = 255;
                    }
            T_.tw = tw;
            T_.th = th;
            T_.n = n;
        }
    }
    if (T_.hwnd) InvalidateRect(T_.hwnd, NULL, FALSE);
}

static void fill_rect(HDC dc, int l, int t, int r, int b, COLORREF c)
{
    RECT x = {l, t, r, b};
    HBRUSH br = CreateSolidBrush(c);
    FillRect(dc, &x, br);
    DeleteObject(br);
}

/* напівпрозоре затемнення частини стрічки поза відрізком */
static void dim_rect(HDC dc, int l, int t, int r, int b)
{
    if (r <= l || b <= t) return;
    HDC m = CreateCompatibleDC(dc);
    HBITMAP bm = CreateCompatibleBitmap(dc, 1, 1);
    HGDIOBJ old = SelectObject(m, bm);
    SetPixel(m, 0, 0, RGB(0, 0, 0));
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 150, 0};
    AlphaBlend(dc, l, t, r - l, b - t, m, 0, 0, 1, 1, bf);
    SelectObject(m, old);
    DeleteObject(bm);
    DeleteDC(m);
}

static void paint(HDC dc)
{
    RECT rc;
    GetClientRect(T_.hwnd, &rc);
    fill_rect(dc, 0, 0, rc.right, rc.bottom, g_theme.panel);
    RECT s = strip_rect();
    int sh = s.bottom - s.top;

    /* кадри: мініатюри в пропорціях, повторені по ширині */
    fill_rect(dc, s.left, s.top, s.right, s.bottom, g_theme.dark ? RGB(20, 20, 20) : RGB(200, 200, 200));
    if (T_.thumbs && T_.n > 0 && T_.dur > 0) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ old = SelectObject(m, T_.thumbs);
        SetStretchBltMode(dc, HALFTONE);
        int cell = T_.tw * sh / T_.th;   /* ширина одного кадру на екрані */
        if (cell < 8) cell = 8;
        for (int x = s.left; x < s.right; x += cell) {
            double t = x_to_t(x + cell / 2);
            int i = (int)(t / T_.dur * T_.n);
            if (i >= T_.n) i = T_.n - 1;
            int w = x + cell > s.right ? s.right - x : cell;
            StretchBlt(dc, x, s.top, w, sh, m, i * T_.tw, 0, T_.tw * w / cell, T_.th, SRCCOPY);
        }
        SelectObject(m, old);
        DeleteDC(m);
    }

    if (T_.dur > 0) {
        int xa = t_to_x(T_.a), xb = t_to_x(end_t());
        dim_rect(dc, s.left, s.top, xa, s.bottom);
        dim_rect(dc, xb, s.top, s.right, s.bottom);
        /* жовта рамка з ручками */
        int hw = handle_w(), bw = dpi_scale(3);
        COLORREF fr = T_.has_range ? YELLOW : (g_theme.dark ? RGB(120, 120, 120) : RGB(150, 150, 150));
        fill_rect(dc, xa - hw, s.top - dpi_scale(3), xa, s.bottom + dpi_scale(3), fr);
        fill_rect(dc, xb, s.top - dpi_scale(3), xb + hw, s.bottom + dpi_scale(3), fr);
        fill_rect(dc, xa, s.top - dpi_scale(3), xb, s.top - dpi_scale(3) + bw, fr);
        fill_rect(dc, xa, s.bottom + dpi_scale(3) - bw, xb, s.bottom + dpi_scale(3), fr);
        /* шеврони на ручках */
        HPEN pen = CreatePen(PS_SOLID, dpi_scale(2), RGB(40, 40, 40));
        HGDIOBJ op = SelectObject(dc, pen);
        int cy = (s.top + s.bottom) / 2, k = dpi_scale(4);
        int cxa = xa - hw / 2, cxb = xb + hw / 2;
        MoveToEx(dc, cxa + k / 2, cy - k, NULL);
        LineTo(dc, cxa - k / 2, cy);
        LineTo(dc, cxa + k / 2, cy + k);
        MoveToEx(dc, cxb - k / 2, cy - k, NULL);
        LineTo(dc, cxb + k / 2, cy);
        LineTo(dc, cxb - k / 2, cy + k);
        SelectObject(dc, op);
        DeleteObject(pen);
        /* бігунок поточного кадру */
        int xt = t_to_x(T_.t);
        fill_rect(dc, xt - dpi_scale(2), s.top - dpi_scale(5), xt + dpi_scale(2), s.bottom + dpi_scale(5), RGB(255, 255, 255));
        RECT fr2 = {xt - dpi_scale(2), s.top - dpi_scale(5), xt + dpi_scale(2), s.bottom + dpi_scale(5)};
        FrameRect(dc, &fr2, g_theme.b_border);
    }
    if (GetFocus() == T_.hwnd) {
        RECT f = rc;
        FrameRect(dc, &f, g_theme.b_accent);
    }
}

static LRESULT CALLBACK trim_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        T_.hwnd = h;
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HDC m = CreateCompatibleDC(dc);
        HBITMAP bm = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        HGDIOBJ old = SelectObject(m, bm);
        paint(m);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, m, 0, 0, SRCCOPY);
        SelectObject(m, old);
        DeleteObject(bm);
        DeleteDC(m);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR: {
        POINT p;
        GetCursorPos(&p);
        ScreenToClient(h, &p);
        int hw = handle_w();
        int xa = t_to_x(T_.a), xb = t_to_x(end_t());
        int on_handle = T_.dur > 0 && ((p.x >= xa - hw - 2 && p.x <= xa + 2) || (p.x >= xb - 2 && p.x <= xb + hw + 2));
        SetCursor(LoadCursorW(NULL, (LPCWSTR)(on_handle ? IDC_SIZEWE : IDC_HAND)));
        return TRUE;
    }
    case WM_LBUTTONDOWN: {
        SetFocus(h);
        if (T_.dur <= 0 || g_app.sel < 0) return 0;
        int x = (short)LOWORD(lp), hw = handle_w();
        int xa = t_to_x(T_.a), xb = t_to_x(end_t());
        if (x >= xa - hw - 2 && x <= xa + 2) T_.drag = 1;
        else if (x >= xb - 2 && x <= xb + hw + 2) T_.drag = 2;
        else {
            T_.drag = 3;
            T_.t = x_to_t(x);
            preview_seek(T_.t);
        }
        SetCapture(h);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (T_.drag && (wp & MK_LBUTTON)) {
            int x = (short)LOWORD(lp);
            double t = x_to_t(x), minlen = T_.dur > 2 ? 0.5 : T_.dur / 4;
            if (T_.drag == 1) {
                if (t > end_t() - minlen) t = end_t() - minlen;
                T_.a = t < 0.05 ? 0 : t;
                T_.t = T_.a;
            } else if (T_.drag == 2) {
                if (t < T_.a + minlen) t = T_.a + minlen;
                T_.b = t > T_.dur - 0.05 ? 0 : t;
                T_.t = end_t();
            } else {
                T_.t = t;
            }
            T_.has_range = T_.a > 0 || T_.b > 0;
            InvalidateRect(h, NULL, FALSE);
            if (T_.drag == 3 || T_.drag == 1 || T_.drag == 2) preview_seek(T_.t);   /* кадр під ручкою */
            if (T_.drag != 3) on_trim_range(T_.a, T_.b, 0);
        }
        return 0;
    case WM_LBUTTONUP:
        if (T_.drag) {
            if (T_.drag != 3) on_trim_range(T_.a, T_.b, 1);
            T_.drag = 0;
            ReleaseCapture();
        }
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_KEYDOWN: {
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
    case WM_DESTROY:
        trim_set_thumbs(NULL, 0, 0, 0);
        T_.hwnd = NULL;
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void trim_register_class(HINSTANCE inst)
{
    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = trim_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_HAND);
    wc.lpszClassName = L"WsosdTrim";
    RegisterClassW(&wc);
}
