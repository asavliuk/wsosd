/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
#include "platform.h"

#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <direct.h>

/* ------------------------------------------------------------------ */
/* потоки                                                              */
/* ------------------------------------------------------------------ */

struct wsosd_thread {
    void (*fn)(void *);
    void *arg;
    HANDLE h;
};

static DWORD WINAPI thread_tramp(LPVOID p)
{
    wsosd_thread *t = (wsosd_thread *)p;
    t->fn(t->arg);
    return 0;
}

wsosd_thread *wsosd_thread_start(void (*fn)(void *), void *arg)
{
    wsosd_thread *t = (wsosd_thread *)calloc(1, sizeof(*t));
    if (!t) return NULL;
    t->fn = fn;
    t->arg = arg;
    t->h = CreateThread(NULL, 0, thread_tramp, t, 0, NULL);
    if (!t->h) { free(t); return NULL; }
    return t;
}

void wsosd_thread_join(wsosd_thread *t)
{
    if (!t) return;
    WaitForSingleObject(t->h, INFINITE);
    CloseHandle(t->h);
    free(t);
}

struct wsosd_mutex {
    SRWLOCK lock;
};

wsosd_mutex *wsosd_mutex_create(void)
{
    wsosd_mutex *m = (wsosd_mutex *)calloc(1, sizeof(*m));
    if (!m) return NULL;
    InitializeSRWLock(&m->lock);
    return m;
}

void wsosd_mutex_destroy(wsosd_mutex *m)
{
    if (!m) return;
    free(m);
}

void wsosd_mutex_lock(wsosd_mutex *m)
{
    AcquireSRWLockExclusive(&m->lock);
}

void wsosd_mutex_unlock(wsosd_mutex *m)
{
    ReleaseSRWLockExclusive(&m->lock);
}

struct wsosd_cond {
    CONDITION_VARIABLE cv;
};

wsosd_cond *wsosd_cond_create(void)
{
    wsosd_cond *c = (wsosd_cond *)calloc(1, sizeof(*c));
    if (!c) return NULL;
    InitializeConditionVariable(&c->cv);
    return c;
}

void wsosd_cond_destroy(wsosd_cond *c)
{
    if (!c) return;
    free(c);
}

void wsosd_cond_wait(wsosd_cond *c, wsosd_mutex *m)
{
    SleepConditionVariableSRW(&c->cv, &m->lock, INFINITE, 0);
}

void wsosd_cond_broadcast(wsosd_cond *c)
{
    WakeAllConditionVariable(&c->cv);
}

/* ------------------------------------------------------------------ */
/* файли                                                               */
/* ------------------------------------------------------------------ */

static wchar_t *utf8_to_wide(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)n);
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

static char *wide_to_utf8(const wchar_t *w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return NULL;
    char *s = (char *)malloc((size_t)n);
    if (!s) return NULL;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}

FILE *wsosd_fopen(const char *path, const char *mode)
{
    wchar_t *wp = utf8_to_wide(path), *wm = utf8_to_wide(mode);
    FILE *f = (wp && wm) ? _wfopen(wp, wm) : NULL;
    free(wp);
    free(wm);
    return f;
}

uint8_t *wsosd_read_file(const char *path, size_t *size)
{
    FILE *f = wsosd_fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long len = ftell(f);
    if (len < 0) { fclose(f); return NULL; }
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)len + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)len, f);
    fclose(f);
    if (rd != (size_t)len) { free(buf); return NULL; }
    buf[len] = 0;
    if (size) *size = (size_t)len;
    return buf;
}

int wsosd_is_dir(const char *path)
{
    wchar_t *wp = utf8_to_wide(path);
    DWORD a = wp ? GetFileAttributesW(wp) : INVALID_FILE_ATTRIBUTES;
    free(wp);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

int wsosd_file_exists(const char *path)
{
    wchar_t *wp = utf8_to_wide(path);
    DWORD a = wp ? GetFileAttributesW(wp) : INVALID_FILE_ATTRIBUTES;
    free(wp);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static int mkdir_one(const char *p)
{
    wchar_t *wp = utf8_to_wide(p);
    int ok = wp && (CreateDirectoryW(wp, NULL) || GetLastError() == ERROR_ALREADY_EXISTS);
    free(wp);
    return ok ? 0 : -1;
}

int wsosd_mkdir_p(const char *path)
{
    char tmp[1024];
    wsosd_strlcpy(tmp, path, sizeof(tmp));
    size_t n = strlen(tmp);
    if (n == 0) return 0;
    for (size_t i = 1; i < n; i++) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char c = tmp[i];
            tmp[i] = 0;
            if (!(i == 2 && tmp[1] == ':')) /* пропускаємо "C:" */
                mkdir_one(tmp);
            tmp[i] = c;
        }
    }
    return mkdir_one(tmp);
}

int wsosd_remove(const char *path)
{
    wchar_t *wp = utf8_to_wide(path);
    int r = wp ? _wremove(wp) : -1;
    free(wp);
    return r;
}

int64_t wsosd_file_size(const char *path)
{
    wchar_t *wp = utf8_to_wide(path);
    WIN32_FILE_ATTRIBUTE_DATA fa;
    int ok = wp && GetFileAttributesExW(wp, GetFileExInfoStandard, &fa);
    free(wp);
    if (!ok) return -1;
    return ((int64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
}

int64_t wsosd_file_mtime(const char *path)
{
    wchar_t *wp = utf8_to_wide(path);
    WIN32_FILE_ATTRIBUTE_DATA fa;
    int ok = wp && GetFileAttributesExW(wp, GetFileExInfoStandard, &fa);
    free(wp);
    if (!ok) return 0;
    ULARGE_INTEGER t;
    t.LowPart = fa.ftLastWriteTime.dwLowDateTime;
    t.HighPart = fa.ftLastWriteTime.dwHighDateTime;
    /* FILETIME: сотні наносекунд від 1601-01-01 */
    return (int64_t)(t.QuadPart / 10000000ULL) - 11644473600LL;
}

size_t wsosd_read_at(const char *path, int64_t offset, void *buf, size_t n)
{
    FILE *f = wsosd_fopen(path, "rb");
    if (!f) return 0;
    size_t r = 0;
    if (_fseeki64(f, offset, SEEK_SET) == 0) r = fread(buf, 1, n, f);
    fclose(f);
    return r;
}

int wsosd_list_dir(const char *dir, int (*cb)(void *, const char *, int), void *user)
{
    char pattern[1100];
    wsosd_path_join(pattern, sizeof(pattern), dir, "*");
    wchar_t *wp = utf8_to_wide(pattern);
    if (!wp) return -1;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(wp, &fd);
    free(wp);
    if (h == INVALID_HANDLE_VALUE) return -1;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        char *name = wide_to_utf8(fd.cFileName);
        if (!name) continue;
        int stop = cb(user, name, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
        free(name);
        if (stop) break;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return 0;
}

/* оголошено тут, щоб вистачало старих заголовків MinGW */
typedef struct {
    ULONG Version, ControlMask, StateMask;
} wsosd_power_throttling;
typedef BOOL(WINAPI *set_process_info_fn)(HANDLE, int, LPVOID, DWORD);

void wsosd_perf_mode(int on)
{
    static volatile LONG depth = 0;
    LONG d = on ? InterlockedIncrement(&depth) : InterlockedDecrement(&depth);
    if (on && d == 1) {
        SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
        set_process_info_fn fn = (set_process_info_fn)(void *)GetProcAddress(
            GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation");
        if (fn) {
            /* ProcessPowerThrottling = 4, PROCESS_POWER_THROTTLING_EXECUTION_SPEED = 1 */
            wsosd_power_throttling st = {1, 1, 0};
            fn(GetCurrentProcess(), 4, &st, sizeof(st));
        }
        /* рендер вантажить усі ядра — віддаємо перевагу Провіднику й іншим програмам, щоб Windows
           не «зависала»; коли комп'ютер вільний, швидкість та сама */
        SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    } else if (!on && d == 0) {
        SetThreadExecutionState(ES_CONTINUOUS);
        SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS);
    }
}

double wsosd_time_now(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER c;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)freq.QuadPart;
}

int wsosd_cpu_count(void)
{
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return (int)si.dwNumberOfProcessors;
}

/* ------------------------------------------------------------------ */
/* рядки / шляхи                                                       */
/* ------------------------------------------------------------------ */

void wsosd_strlcpy(char *dst, const char *src, size_t n)
{
    if (!n) return;
    if (!src) { dst[0] = 0; return; }
    size_t l = strlen(src);
    if (l >= n) {
        l = n - 1;
        /* не розрізати багатобайтовий символ UTF-8 (кирилиця — 2 байти) */
        while (l > 0 && ((unsigned char)src[l] & 0xC0) == 0x80) l--;
    }
    memcpy(dst, src, l);
    dst[l] = 0;
}

const char *wsosd_path_basename(const char *path)
{
    const char *b = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\') b = p + 1;
    return b;
}

const char *wsosd_path_ext(const char *path)
{
    const char *base = wsosd_path_basename(path);
    const char *dot = strrchr(base, '.');
    return dot ? dot : base + strlen(base);
}

void wsosd_path_strip_ext(const char *path, char *out, size_t n)
{
    wsosd_strlcpy(out, path, n);
    const char *ext = wsosd_path_ext(path);
    size_t keep = (size_t)(ext - path);
    if (keep < n) out[keep] = 0;
}

void wsosd_path_join(char *out, size_t n, const char *dir, const char *name)
{
    if (!dir || !*dir) { wsosd_strlcpy(out, name, n); return; }
    size_t l = strlen(dir);
    int need_sep = !(dir[l - 1] == '/' || dir[l - 1] == '\\');
    snprintf(out, n, "%s%s%s", dir, need_sep ? WSOSD_PATH_SEP_STR : "", name);
}

void wsosd_path_dirname(const char *path, char *out, size_t n)
{
    const char *base = wsosd_path_basename(path);
    size_t l = (size_t)(base - path);
    if (l == 0) { wsosd_strlcpy(out, ".", n); return; }
    if (l > 1) l--;  /* прибираємо роздільник у кінці */
    if (l >= n) l = n - 1;
    memcpy(out, path, l);
    out[l] = 0;
}

int wsosd_strcasecmp(const char *a, const char *b)
{
    while (*a && *b) {
        int d = tolower((unsigned char)*a) - tolower((unsigned char)*b);
        if (d) return d;
        a++; b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

void wsosd_set_env(const char *name, const char *value)
{
    _putenv_s(name, value);
}
