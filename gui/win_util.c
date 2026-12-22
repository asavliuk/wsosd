/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Допоміжні функції інтерфейсу: рядки, DPI, шрифти, діалоги, шляхи. */
#define COBJMACROS
#include "app.h"

#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* рядки                                                               */
/* ------------------------------------------------------------------ */

wchar_t *u8_to_w(const char *s)
{
    if (!s) s = "";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)(n > 0 ? n : 1));
    if (!w) return NULL;
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    else w[0] = 0;
    return w;
}

char *w_to_u8(const wchar_t *w)
{
    if (!w) w = L"";
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = (char *)malloc((size_t)(n > 0 ? n : 1));
    if (!s) return NULL;
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    else s[0] = 0;
    return s;
}

void set_text_u8(HWND h, const char *s)
{
    wchar_t *w = u8_to_w(s);
    if (!w) return;
    /* не перемальовуємо, якщо текст той самий (менше мерехтіння) */
    int len = GetWindowTextLengthW(h);
    wchar_t *old = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)(len + 1));
    if (old) {
        GetWindowTextW(h, old, len + 1);
        if (wcscmp(old, w) != 0) SetWindowTextW(h, w);
        free(old);
    } else {
        SetWindowTextW(h, w);
    }
    free(w);
}

void get_text_u8(HWND h, char *buf, size_t n)
{
    int len = GetWindowTextLengthW(h);
    wchar_t *w = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)(len + 1));
    buf[0] = 0;
    if (!w) return;
    GetWindowTextW(h, w, len + 1);
    char *s = w_to_u8(w);
    free(w);
    if (!s) return;
    size_t l = strlen(s);
    if (l >= n) {
        l = n - 1;
        while (l > 0 && ((unsigned char)s[l] & 0xC0) == 0x80) l--;
    }
    memcpy(buf, s, l);
    buf[l] = 0;
    free(s);
}

double parse_double(const char *s, double def)
{
    char tmp[64];
    size_t i = 0;
    for (; s[i] && i < sizeof(tmp) - 1; i++) tmp[i] = s[i] == ',' ? '.' : s[i];   /* і кома, і крапка */
    tmp[i] = 0;
    char *end = NULL;
    double v = strtod(tmp, &end);
    return end == tmp ? def : v;
}

/* ------------------------------------------------------------------ */
/* DPI і шрифти                                                        */
/* ------------------------------------------------------------------ */

UINT window_dpi(HWND h)
{
    typedef UINT(WINAPI * fn_t)(HWND);
    static fn_t fn = NULL;
    static int tried = 0;
    if (!tried) {
        tried = 1;
        fn = (fn_t)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    }
    if (fn && h) {
        UINT d = fn(h);
        if (d) return d;
    }
    HDC dc = GetDC(NULL);
    UINT d = (UINT)GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);
    return d ? d : 96;
}

int dpi_scale(int v)
{
    return MulDiv(v, (int)g_app.dpi, 96);
}

void make_fonts(void)
{
    if (g_app.font) DeleteObject(g_app.font);
    if (g_app.font_bold) DeleteObject(g_app.font_bold);
    NONCLIENTMETRICSW ncm;
    memset(&ncm, 0, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    LOGFONTW lf = ncm.lfMessageFont;   /* системний шрифт інтерфейсу (Segoe UI) */
    lf.lfHeight = -MulDiv(9, (int)g_app.dpi, 72);
    lf.lfQuality = CLEARTYPE_QUALITY;
    g_app.font = CreateFontIndirectW(&lf);
    lf.lfWeight = FW_SEMIBOLD;
    g_app.font_bold = CreateFontIndirectW(&lf);
}

/* ------------------------------------------------------------------ */
/* діалоги вибору (IFileOpenDialog)                                   */
/* ------------------------------------------------------------------ */

static char *item_path(IShellItem *it)
{
    PWSTR w = NULL;
    char *s = NULL;
    if (SUCCEEDED(IShellItem_GetDisplayName(it, SIGDN_FILESYSPATH, &w)) && w) {
        s = w_to_u8(w);
        CoTaskMemFree(w);
    }
    return s;
}

static IFileOpenDialog *new_dialog(void)
{
    IFileOpenDialog *d = NULL;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog,
                                (void **)&d)))
        return NULL;
    return d;
}

int pick_files(HWND owner, char ***out, int *count)
{
    *out = NULL;
    *count = 0;
    IFileOpenDialog *d = new_dialog();
    if (!d) return 0;
    wchar_t *fv = u8_to_w(T(S_FILTER_VIDEO));
    COMDLG_FILTERSPEC spec[] = {{fv, L"*.mp4;*.mov;*.mkv;*.avi;*.ts;*.osd"}, {L"*.*", L"*.*"}};
    IFileOpenDialog_SetFileTypes(d, 2, spec);
    DWORD opt = 0;
    IFileOpenDialog_GetOptions(d, &opt);
    IFileOpenDialog_SetOptions(d, opt | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
    wchar_t *title = u8_to_w(T(S_ADD_FILES));
    IFileOpenDialog_SetTitle(d, title);
    int ok = 0;
    if (SUCCEEDED(IFileOpenDialog_Show(d, owner))) {
        IShellItemArray *arr = NULL;
        if (SUCCEEDED(IFileOpenDialog_GetResults(d, &arr)) && arr) {
            DWORD n = 0;
            IShellItemArray_GetCount(arr, &n);
            char **paths = (char **)calloc(n ? n : 1, sizeof(char *));
            int k = 0;
            for (DWORD i = 0; paths && i < n; i++) {
                IShellItem *it = NULL;
                if (SUCCEEDED(IShellItemArray_GetItemAt(arr, i, &it)) && it) {
                    char *p = item_path(it);
                    if (p) paths[k++] = p;
                    IShellItem_Release(it);
                }
            }
            IShellItemArray_Release(arr);
            *out = paths;
            *count = k;
            ok = k > 0;
        }
    }
    free(title);
    free(fv);
    IFileOpenDialog_Release(d);
    return ok;
}

int pick_folder(HWND owner, const char *title, char *out, size_t n)
{
    IFileOpenDialog *d = new_dialog();
    if (!d) return 0;
    DWORD opt = 0;
    IFileOpenDialog_GetOptions(d, &opt);
    IFileOpenDialog_SetOptions(d, opt | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    wchar_t *wt = u8_to_w(title);
    IFileOpenDialog_SetTitle(d, wt);
    if (out[0]) {   /* почати з поточної папки */
        wchar_t *wp = u8_to_w(out);
        IShellItem *start = NULL;
        if (wp && SUCCEEDED(SHCreateItemFromParsingName(wp, NULL, &IID_IShellItem, (void **)&start)) && start) {
            IFileOpenDialog_SetFolder(d, start);
            IShellItem_Release(start);
        }
        free(wp);
    }
    int ok = 0;
    if (SUCCEEDED(IFileOpenDialog_Show(d, owner))) {
        IShellItem *it = NULL;
        if (SUCCEEDED(IFileOpenDialog_GetResult(d, &it)) && it) {
            char *p = item_path(it);
            if (p) {
                snprintf(out, n, "%s", p);
                free(p);
                ok = 1;
            }
            IShellItem_Release(it);
        }
    }
    free(wt);
    IFileOpenDialog_Release(d);
    return ok;
}

/* один файл: filter_name — підпис фільтра, patterns — "*.png;*.jpg" */
int pick_file(HWND owner, const char *title, const char *filter_name, const wchar_t *patterns, char *out, size_t n)
{
    IFileOpenDialog *d = new_dialog();
    if (!d) return 0;
    wchar_t *ff = u8_to_w(filter_name);
    COMDLG_FILTERSPEC spec[] = {{ff, patterns}};
    IFileOpenDialog_SetFileTypes(d, 1, spec);
    wchar_t *wt = u8_to_w(title);
    IFileOpenDialog_SetTitle(d, wt);
    int ok = 0;
    if (SUCCEEDED(IFileOpenDialog_Show(d, owner))) {
        IShellItem *it = NULL;
        if (SUCCEEDED(IFileOpenDialog_GetResult(d, &it)) && it) {
            char *p = item_path(it);
            if (p) {
                snprintf(out, n, "%s", p);
                free(p);
                ok = 1;
            }
            IShellItem_Release(it);
        }
    }
    free(wt);
    free(ff);
    IFileOpenDialog_Release(d);
    return ok;
}

int pick_png(HWND owner, char *out, size_t n)
{
    return pick_file(owner, T(S_FONT), T(S_FILTER_FONT), L"*.png", out, n);
}

void free_paths(char **p, int n)
{
    for (int i = 0; i < n; i++) free(p[i]);
    free(p);
}

/* ------------------------------------------------------------------ */
/* шляхи й Провідник                                                   */
/* ------------------------------------------------------------------ */

void appdata_path(const char *name, char *out, size_t n)
{
    wchar_t dir[MAX_PATH];
    out[0] = 0;
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_APPDATA | CSIDL_FLAG_CREATE, NULL, 0, dir))) return;
    wcscat(dir, L"\\wsosd");
    CreateDirectoryW(dir, NULL);
    char *u = w_to_u8(dir);
    if (!u) return;
    snprintf(out, n, "%s\\%s", u, name);
    free(u);
}

void show_in_explorer(const char *path)
{
    char args[1200];
    snprintf(args, sizeof(args), "/select,\"%s\"", path);
    wchar_t *wa = u8_to_w(args);
    ShellExecuteW(NULL, L"open", L"explorer.exe", wa, NULL, SW_SHOWNORMAL);
    free(wa);
}

/* ------------------------------------------------------------------ */
/* знімок вікна (для автоматичних перевірок інтерфейсу)                */
/* ------------------------------------------------------------------ */

int save_window_bmp(HWND h, const char *path)
{
    RECT rc;
    GetClientRect(h, &rc);
    int w = rc.right, ht = rc.bottom;
    if (w <= 0 || ht <= 0) return -1;
    /* беремо те, що реально на екрані, — разом з усіма дочірніми елементами */
    POINT org = {0, 0};
    ClientToScreen(h, &org);
    HDC wdc = GetDC(NULL);
    HDC mdc = CreateCompatibleDC(wdc);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = ht;   /* знизу догори, як у BMP */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP bmp = CreateDIBSection(wdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    HGDIOBJ old = SelectObject(mdc, bmp);
    BitBlt(mdc, 0, 0, w, ht, wdc, org.x, org.y, SRCCOPY);
    GdiFlush();
    int stride = ((w * 3 + 3) & ~3);
    BITMAPFILEHEADER fh;
    memset(&fh, 0, sizeof(fh));
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(bi.bmiHeader);
    fh.bfSize = fh.bfOffBits + (DWORD)(stride * ht);
    wchar_t *wp = u8_to_w(path);
    FILE *f = wp ? _wfopen(wp, L"wb") : NULL;
    free(wp);
    int rc2 = -1;
    if (f) {
        fwrite(&fh, sizeof(fh), 1, f);
        fwrite(&bi.bmiHeader, sizeof(bi.bmiHeader), 1, f);
        fwrite(bits, 1, (size_t)stride * ht, f);
        fclose(f);
        rc2 = 0;
    }
    SelectObject(mdc, old);
    DeleteObject(bmp);
    DeleteDC(mdc);
    ReleaseDC(NULL, wdc);
    return rc2;
}
