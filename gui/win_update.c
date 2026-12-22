/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Оновлення програми через GitHub Releases.
 *
 * 1) Перевірка: GET api.github.com/repos/<REPO>/releases/latest -> tag_name, архів «…-win64.zip».
 * 2) Завантаження архіву в %TEMP% і розпаковка поруч із програмою в «app.new»
 *    (README.txt — одразу в корінь пакета).
 * 3) Заміна: запускач «UA_OSD.exe» під час старту бачить app.new і міняє папки
 *    (app -> app.old, app.new -> app). Працююча програма себе не перезаписує. */
#include "app.h"
#include "platform.h"

#include <shellapi.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define UPDATE_REPO "asavliuk/wsosd"
#define UPDATE_PAGE "https://github.com/" UPDATE_REPO "/releases"

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif

static struct {
    int manual;          /* користувач натиснув «Перевірити» — показуємо й «немає оновлень», і помилки */
    int busy;
    char tag[64], url[1024], page[512], notes[1400], err[300];
    int64_t got, total;  /* завантаження */
} U;

static const char *ua(void) { return "UA_OSD/" WSOSD_VERSION_STRING " (Windows)"; }

/* ------------------------------------------------------------------ */
/* HTTP через WinHTTP: у пам'ять або у файл, з прогресом               */
/* ------------------------------------------------------------------ */

static int http_get(const char *url8, FILE *out, char **mem, size_t *memlen, int progress)
{
    int rc = -1;
    wchar_t *url = u8_to_w(url8), *agent = u8_to_w(ua());
    URL_COMPONENTS uc;
    wchar_t host[256], path[2048];
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    HINTERNET s = NULL, c = NULL, r = NULL;
    if (!url || !WinHttpCrackUrl(url, 0, 0, &uc)) {
        snprintf(U.err, sizeof(U.err), "%s", T(S_UPD_ERR_NET));
        goto done;
    }
    s = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (s) {
        WinHttpSetTimeouts(s, 10000, 10000, 15000, 30000);
        c = WinHttpConnect(s, host, uc.nPort, 0);
    }
    if (c)
        r = WinHttpOpenRequest(c, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                               uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (!r || !WinHttpSendRequest(r, L"Accept: application/vnd.github+json\r\n", (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(r, NULL)) {
        snprintf(U.err, sizeof(U.err), "%s", T(S_UPD_ERR_NET));
        goto done;
    }
    DWORD code = 0, sz = sizeof(code);
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &code, &sz, NULL);
    if (code != 200) {
        snprintf(U.err, sizeof(U.err), code == 404 ? T(S_UPD_ERR_NONE) : "HTTP %lu", (unsigned long)code);
        goto done;
    }
    wchar_t lenw[32];
    DWORD ll = sizeof(lenw);
    U.got = 0;
    U.total = WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH, NULL, lenw, &ll, NULL) ? _wtoi64(lenw) : 0;
    size_t cap = 0, len = 0;
    char *buf = NULL;
    DWORD last_post = GetTickCount();
    for (;;) {
        DWORD avail = 0, rd = 0;
        if (!WinHttpQueryDataAvailable(r, &avail)) break;
        if (!avail) { rc = 0; break; }
        char tmp[65536];
        if (avail > sizeof(tmp)) avail = sizeof(tmp);
        if (!WinHttpReadData(r, tmp, avail, &rd) || !rd) break;
        if (out) {
            if (fwrite(tmp, 1, rd, out) != rd) break;
        } else {
            if (len + rd + 1 > cap) {
                cap = (len + rd + 1) * 2;
                char *nb = (char *)realloc(buf, cap);
                if (!nb) break;
                buf = nb;
            }
            memcpy(buf + len, tmp, rd);
            len += rd;
            buf[len] = 0;
        }
        U.got += rd;
        if (progress && GetTickCount() - last_post > 200) {
            last_post = GetTickCount();
            PostMessageW(g_app.hwnd, WM_APP_UPDATE, 1, 0);
        }
    }
    if (rc) snprintf(U.err, sizeof(U.err), "%s", T(S_UPD_ERR_NET));
    if (mem) {
        *mem = buf;
        if (memlen) *memlen = len;
    } else {
        free(buf);
    }
done:
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    free(url);
    free(agent);
    return rc;
}

/* ------------------------------------------------------------------ */
/* найпростіший розбір JSON: рядкове значення за ключем                */
/* ------------------------------------------------------------------ */

static const char *json_str(const char *p, const char *key, char *out, size_t n)
{
    char k[64];
    snprintf(k, sizeof(k), "\"%s\"", key);
    p = strstr(p, k);
    if (!p) return NULL;
    p += strlen(k);
    while (*p == ' ' || *p == ':' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '"') return NULL;
    p++;
    size_t o = 0;
    while (*p && *p != '"') {
        unsigned ch = (unsigned char)*p++;
        if (ch == '\\' && *p) {
            char e = *p++;
            if (e == 'n') ch = '\n';
            else if (e == 'r') ch = '\r';
            else if (e == 't') ch = ' ';
            else if (e == 'u') {
                unsigned u = 0;
                for (int i = 0; i < 4 && *p; i++, p++) {
                    char hx = *p;
                    u = u * 16 + (unsigned)(hx <= '9' ? hx - '0' : (hx | 32) - 'a' + 10);
                }
                char enc[4];
                int el = 0;
                if (u < 0x80) enc[el++] = (char)u;
                else if (u < 0x800) { enc[el++] = (char)(0xC0 | (u >> 6)); enc[el++] = (char)(0x80 | (u & 63)); }
                else { enc[el++] = (char)(0xE0 | (u >> 12)); enc[el++] = (char)(0x80 | ((u >> 6) & 63)); enc[el++] = (char)(0x80 | (u & 63)); }
                for (int i = 0; i < el && o + 1 < n; i++) out[o++] = enc[i];
                continue;
            } else ch = (unsigned char)e;
        }
        if (ch == '\r') continue;
        if (o + 1 < n) out[o++] = (char)ch;
    }
    /* не обрізати посеред літери UTF-8 */
    while (o > 0 && o + 1 >= n && ((unsigned char)out[o - 1] & 0xC0) == 0x80) o--;
    if (o > 0 && o + 1 >= n && ((unsigned char)out[o - 1] & 0xC0) == 0xC0) o--;
    out[o] = 0;
    return p;
}

static int parse_release(const char *js)
{
    U.tag[0] = U.url[0] = U.page[0] = U.notes[0] = 0;
    if (!json_str(js, "tag_name", U.tag, sizeof(U.tag))) return -1;
    json_str(js, "html_url", U.page, sizeof(U.page));
    json_str(js, "body", U.notes, sizeof(U.notes));
    const char *p = js;
    char u[1024];
    while ((p = json_str(p, "browser_download_url", u, sizeof(u))) != NULL) {
        size_t l = strlen(u);
        if (l > 10 && !_stricmp(u + l - 10, "-win64.zip")) {
            snprintf(U.url, sizeof(U.url), "%s", u);
            break;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* шляхи пакета                                                        */
/* ------------------------------------------------------------------ */

/* корінь пакета: папка над app\ (там «UA_OSD.exe») */
static void root_dir(char *out, size_t n)
{
    wchar_t w[MAX_PATH * 4];
    GetModuleFileNameW(NULL, w, MAX_PATH * 4);
    char *u = w_to_u8(w);
    char app[2048];
    wsosd_path_dirname(u ? u : "", app, sizeof(app));
    free(u);
    wsosd_path_dirname(app, out, n);
}

static void rm_tree(const wchar_t *dir)
{
    wchar_t pat[MAX_PATH * 4];
    _snwprintf(pat, MAX_PATH * 4, L"%s\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            wchar_t p[MAX_PATH * 4];
            _snwprintf(p, MAX_PATH * 4, L"%s\\%s", dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) rm_tree(p);
            else {
                SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(p);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

static void rm_tree8(const char *dir)
{
    wchar_t *w = u8_to_w(dir);
    if (w) rm_tree(w);
    free(w);
}

static int move8(const char *a, const char *b)
{
    wchar_t *wa = u8_to_w(a), *wb = u8_to_w(b);
    int ok = wa && wb && MoveFileExW(wa, wb, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
    free(wa);
    free(wb);
    return ok ? 0 : -1;
}

/* розпакувати архів оновлення в <корінь>\app.new; README — одразу в корінь */
static int install_zip(const char *zip)
{
    char root[2048], tmp[2100], app[2200], newdir[2100], readme[2200], rd_dst[2100], exe[2300];
    root_dir(root, sizeof(root));
    snprintf(tmp, sizeof(tmp), "%s\\app.update", root);
    snprintf(newdir, sizeof(newdir), "%s\\app.new", root);
    rm_tree8(tmp);
    if (wsosd_mkdir_p(tmp) != 0) {
        snprintf(U.err, sizeof(U.err), "%s", T(S_UPD_ERR_WRITE));
        return -1;
    }
    if (wsosd_unzip(zip, tmp, 1, U.err, sizeof(U.err)) != 0) {
        rm_tree8(tmp);
        return -1;
    }
    snprintf(app, sizeof(app), "%s\\app", tmp);
    snprintf(exe, sizeof(exe), "%s\\wsosd-gui.exe", app);
    if (wsosd_file_size(exe) <= 0) {
        snprintf(U.err, sizeof(U.err), "%s", T(S_UPD_ERR_PKG));
        rm_tree8(tmp);
        return -1;
    }
    rm_tree8(newdir);
    if (move8(app, newdir) != 0) {
        snprintf(U.err, sizeof(U.err), "%s", T(S_UPD_ERR_WRITE));
        rm_tree8(tmp);
        return -1;
    }
    snprintf(readme, sizeof(readme), "%s\\README.txt", tmp);
    snprintf(rd_dst, sizeof(rd_dst), "%s\\README.txt", root);
    if (wsosd_file_size(readme) > 0) move8(readme, rd_dst);
    /* запускач нової версії (у 0.4.16 він став «UA_OSD.exe» замість «Walksnail OSD.exe») —
       кладемо поруч; файл, що зараз працює, не чіпаємо */
    {
        char pat[2300];
        snprintf(pat, sizeof(pat), "%s\\*.exe", tmp);
        wchar_t *wp = u8_to_w(pat);
        WIN32_FIND_DATAW fd;
        HANDLE fh = wp ? FindFirstFileW(wp, &fd) : INVALID_HANDLE_VALUE;
        if (fh != INVALID_HANDLE_VALUE) {
            do {
                char *n8 = w_to_u8(fd.cFileName), src[2400], dst[2400];
                if (n8) {
                    snprintf(src, sizeof(src), "%s\\%s", tmp, n8);
                    snprintf(dst, sizeof(dst), "%s\\%s", root, n8);
                    move8(src, dst);
                }
                free(n8);
            } while (FindNextFileW(fh, &fd));
            FindClose(fh);
        }
        free(wp);
    }
    rm_tree8(tmp);
    return 0;
}

/* ------------------------------------------------------------------ */
/* потоки                                                              */
/* ------------------------------------------------------------------ */

static DWORD WINAPI check_thread(LPVOID arg)
{
    (void)arg;
    char *js = NULL;
    U.err[0] = 0;
    char api[256];
    snprintf(api, sizeof(api), "https://api.github.com/repos/%s/releases/latest", UPDATE_REPO);
    int ok = http_get(api, NULL, &js, NULL, 0) == 0 && js && parse_release(js) == 0;
    if (!ok && !U.err[0]) snprintf(U.err, sizeof(U.err), "%s", T(S_UPD_ERR_NET));
    free(js);
    PostMessageW(g_app.hwnd, WM_APP_UPDATE, 0, ok);
    return 0;
}

static DWORD WINAPI download_thread(LPVOID arg)
{
    (void)arg;
    wchar_t tw[MAX_PATH];
    GetTempPathW(MAX_PATH, tw);
    char *t8 = w_to_u8(tw), zip[1200];
    snprintf(zip, sizeof(zip), "%sUA_OSD-update.zip", t8 ? t8 : "");
    free(t8);
    U.err[0] = 0;
    FILE *f = wsosd_fopen(zip, "wb");
    int ok = 0;
    if (!f) snprintf(U.err, sizeof(U.err), "%s", T(S_UPD_ERR_WRITE));
    else {
        int r = http_get(U.url, f, NULL, NULL, 1);
        fclose(f);
        ok = r == 0 && install_zip(zip) == 0;
    }
    remove(zip);
    PostMessageW(g_app.hwnd, WM_APP_UPDATE, 2, ok);
    return 0;
}

/* ------------------------------------------------------------------ */
/* інтерфейс                                                           */
/* ------------------------------------------------------------------ */

static void status(const char *s)
{
    set_text_u8(ctl(ID_UPD_STATUS), s);
}

void update_check(int manual)
{
    if (U.busy) return;
    U.busy = 1;
    U.manual = manual;
    if (manual) status(T(S_UPD_CHECKING));
    g_app.upd_last = (long long)time(NULL);
    HANDLE th = CreateThread(NULL, 0, check_thread, NULL, 0, NULL);
    if (th) CloseHandle(th);
    else U.busy = 0;
}

/* запустити запускач, який дочекається виходу і замінить app на app.new */
static void restart_to_apply(void)
{
    char root[2048], exe[2200];
    root_dir(root, sizeof(root));
    snprintf(exe, sizeof(exe), "%s\\UA_OSD.exe", root);
    if (wsosd_file_size(exe) <= 0) snprintf(exe, sizeof(exe), "%s\\Walksnail OSD.exe", root);   /* стара назва */
    wchar_t *w = u8_to_w(exe);
    wchar_t line[2400];
    _snwprintf(line, 2400, L"\"%s\" --apply-update %lu", w ? w : L"", (unsigned long)GetCurrentProcessId());
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (w && CreateProcessW(w, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        PostMessageW(g_app.hwnd, WM_CLOSE, 0, 0);
    } else {
        MessageBoxW(g_app.hwnd, L"Не вдалося запустити «UA_OSD.exe». Оновлення застосується під час наступного запуску.",
                    L"UA_OSD", MB_OK | MB_ICONWARNING);
    }
    free(w);
}

static int ask(const char *text, UINT flags)
{
    wchar_t *w = u8_to_w(text), *t = u8_to_w(T(S_UPD_TITLE));
    int r = MessageBoxW(g_app.hwnd, w, t, flags);
    free(w);
    free(t);
    return r;
}

void update_on_message(WPARAM wp, LPARAM lp)
{
    char b[2400];
    if (wp == 1) {   /* прогрес завантаження */
        if (U.total > 0) snprintf(b, sizeof(b), "%s %d%% (%.1f / %.1f %s)", T(S_UPD_DOWNLOADING), (int)(U.got * 100 / U.total),
                                  U.got / 1e6, U.total / 1e6, T(S_MB));
        else snprintf(b, sizeof(b), "%s %.1f %s", T(S_UPD_DOWNLOADING), U.got / 1e6, T(S_MB));
        status(b);
        set_status(b);
        return;
    }
    if (wp == 2) {   /* завантажено й розпаковано */
        U.busy = 0;
        if (!lp) {
            snprintf(b, sizeof(b), "%s: %s", T(S_UPD_FAIL), U.err);
            status(b);
            set_status(b);
            snprintf(b, sizeof(b), "%s:\n%s\n\n%s\n%s", T(S_UPD_FAIL), U.err, T(S_UPD_MANUAL), UPDATE_PAGE);
            if (ask(b, MB_OKCANCEL | MB_ICONWARNING) == IDOK) ShellExecuteA(NULL, "open", UPDATE_PAGE, NULL, NULL, SW_SHOWNORMAL);
            return;
        }
        snprintf(b, sizeof(b), T(S_UPD_READY), U.tag);
        status(b);
        set_status(b);
        if (wsosd_batch_running(g_app.batch)) {
            ask(T(S_UPD_READY_LATER), MB_OK | MB_ICONINFORMATION);
            return;
        }
        snprintf(b, sizeof(b), T(S_UPD_RESTART), U.tag);
        if (ask(b, MB_YESNO | MB_ICONQUESTION) == IDYES) restart_to_apply();
        return;
    }
    /* результат перевірки */
    U.busy = 0;
    if (!lp) {
        snprintf(b, sizeof(b), "%s: %s", T(S_UPD_CHECK_FAIL), U.err);
        status(b);
        if (U.manual) {
            snprintf(b, sizeof(b), "%s:\n%s\n\n%s\n%s", T(S_UPD_CHECK_FAIL), U.err, T(S_UPD_MANUAL), UPDATE_PAGE);
            if (ask(b, MB_OKCANCEL | MB_ICONWARNING) == IDOK) ShellExecuteA(NULL, "open", UPDATE_PAGE, NULL, NULL, SW_SHOWNORMAL);
        }
        return;
    }
    if (wsosd_version_code(U.tag) <= wsosd_version_code(WSOSD_VERSION_STRING)) {
        snprintf(b, sizeof(b), T(S_UPD_LATEST), WSOSD_VERSION_STRING);
        status(b);
        if (U.manual) ask(b, MB_OK | MB_ICONINFORMATION);
        return;
    }
    snprintf(b, sizeof(b), T(S_UPD_AVAILABLE), U.tag);
    status(b);
    set_status(b);
    /* автоматична перевірка не набридає: від версії, від якої відмовились, мовчимо */
    if (!U.manual && !strcmp(g_app.upd_skip, U.tag)) return;
    char notes[700];
    snprintf(notes, sizeof(notes), "%.600s%s", U.notes, strlen(U.notes) > 600 ? "…" : "");
    snprintf(b, sizeof(b), T(S_UPD_ASK), U.tag, WSOSD_VERSION_STRING, notes[0] ? notes : "—");
    if (!U.url[0]) {   /* у випуску немає архіву для Windows — лише сторінка */
        if (ask(b, MB_YESNO | MB_ICONQUESTION) == IDYES)
            ShellExecuteA(NULL, "open", U.page[0] ? U.page : UPDATE_PAGE, NULL, NULL, SW_SHOWNORMAL);
        return;
    }
    if (ask(b, MB_YESNO | MB_ICONQUESTION) != IDYES) {
        snprintf(g_app.upd_skip, sizeof(g_app.upd_skip), "%s", U.tag);
        return;
    }
    U.busy = 1;
    HANDLE th = CreateThread(NULL, 0, download_thread, NULL, 0, NULL);
    if (th) CloseHandle(th);
    else U.busy = 0;
}

/* автоперевірка під час запуску — не частіше разу на добу */
void update_auto(void)
{
    if (!g_app.upd_auto) return;
    long long now = (long long)time(NULL);
    if (g_app.upd_last > 0 && now - g_app.upd_last < 20 * 3600) return;
    update_check(0);
}

/* для перевірок: встановити з локального архіву (--update-zip) */
int update_install_local(const char *zip)
{
    snprintf(U.tag, sizeof(U.tag), "local");
    int r = install_zip(zip);
    if (r) fprintf(stderr, "update: %s\n", U.err);
    return r;
}
