/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Запускач у корені пакета: сама програма та всі її бібліотеки лежать у
 * службовій папці app\, а зверху — лише цей файл і README. */
#ifndef UNICODE
#define UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* аргументи після імені програми (з урахуванням лапок) */
static const wchar_t *skip_argv0(const wchar_t *c)
{
    if (*c == L'"') {
        c++;
        while (*c && *c != L'"') c++;
        if (*c) c++;
    } else {
        while (*c && *c != L' ' && *c != L'\t') c++;
    }
    while (*c == L' ' || *c == L'\t') c++;
    return c;
}

static void rm_tree(const wchar_t *dir)
{
    static wchar_t pat[32768];
    wsprintfW(pat, L"%s\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!lstrcmpW(fd.cFileName, L".") || !lstrcmpW(fd.cFileName, L"..")) continue;
            wchar_t *p = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, 32768 * sizeof(wchar_t));
            if (!p) break;
            wsprintfW(p, L"%s\\%s", dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) rm_tree(p);
            else {
                SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(p);
            }
            HeapFree(GetProcessHeap(), 0, p);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

/* Оновлення: програма розпакувала нову версію в app.new — міняємо папки.
 * Якщо передано --apply-update <pid>, спершу чекаємо, доки стара програма закриється. */
static void apply_update(const wchar_t *dir, const wchar_t **args)
{
    static wchar_t app[32768], nw[32768], old[32768], probe[32768];
    const wchar_t *a = *args;
    if (!lstrcmpiW(a, L"--apply-update") || !wcsncmp(a, L"--apply-update ", 15)) {
        a += 14;
        while (*a == L' ') a++;
        DWORD pid = 0;
        while (*a >= L'0' && *a <= L'9') pid = pid * 10 + (DWORD)(*a++ - L'0');
        while (*a == L' ') a++;
        *args = a;   /* програмі цей ключ не передаємо */
        HANDLE ph = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : NULL;
        if (ph) {
            WaitForSingleObject(ph, 15000);
            CloseHandle(ph);
        }
    }
    wsprintfW(nw, L"%s\\app.new", dir);
    wsprintfW(probe, L"%s\\wsosd-gui.exe", nw);
    if (GetFileAttributesW(probe) == INVALID_FILE_ATTRIBUTES) return;
    wsprintfW(app, L"%s\\app", dir);
    wsprintfW(old, L"%s\\app.old", dir);
    rm_tree(old);
    /* файли програми можуть ще звільнятися — кілька спроб */
    BOOL moved = FALSE;
    for (int i = 0; i < 20 && !(moved = MoveFileW(app, old)); i++) Sleep(250);
    if (!moved && GetFileAttributesW(app) != INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(NULL, L"Не вдалося встановити оновлення: папка app зайнята.\nЗакрийте програму і запустіть знову.",
                    L"UA_OSD", MB_OK | MB_ICONWARNING);
        return;
    }
    if (!MoveFileW(nw, app)) {
        MoveFileW(old, app);   /* повертаємо як було */
        MessageBoxW(NULL, L"Не вдалося встановити оновлення.", L"UA_OSD", MB_OK | MB_ICONWARNING);
        return;
    }
    rm_tree(old);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
    (void)inst;
    (void)prev;
    (void)cmd;
    static wchar_t dir[32768], exe[32768], line[65536];
    DWORD n = GetModuleFileNameW(NULL, dir, 32768);
    if (!n || n >= 32768) return 1;
    for (wchar_t *p = dir + n; p > dir; p--)
        if (p[-1] == L'\\' || p[-1] == L'/') { p[-1] = 0; break; }
    const wchar_t *args = skip_argv0(GetCommandLineW());
    apply_update(dir, &args);
    wsprintfW(exe, L"%s\\app\\wsosd-gui.exe", dir);
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(NULL,
                    L"Не знайдено app\\wsosd-gui.exe.\n\nРозпакуйте архів повністю: папка app має лежати поруч із цим файлом.",
                    L"UA_OSD", MB_OK | MB_ICONERROR);
        return 1;
    }
    if (lstrlenW(exe) + lstrlenW(args) + 4 >= 65536) return 1;
    wsprintfW(line, L"\"%s\" ", exe);
    lstrcatW(line, args);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = (WORD)show;
    if (!CreateProcessW(exe, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        MessageBoxW(NULL, L"Не вдалося запустити app\\wsosd-gui.exe.", L"UA_OSD", MB_OK | MB_ICONERROR);
        return 1;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}
