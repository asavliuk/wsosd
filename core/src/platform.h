/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Тонкий шар над Win32 API: потоки, м'ютекси, файли, папки, час.
 * Усі шляхи в UTF-8; для Windows вони перетворюються в UTF-16. */
#ifndef WSOSD_PLATFORM_H
#define WSOSD_PLATFORM_H

#include <stdint.h>
#include <stdio.h>
#include <stddef.h>

#define WSOSD_PATH_SEP '\\'
#define WSOSD_PATH_SEP_STR "\\"

typedef struct wsosd_thread wsosd_thread;
typedef struct wsosd_mutex wsosd_mutex;
typedef struct wsosd_cond wsosd_cond;

wsosd_thread *wsosd_thread_start(void (*fn)(void *), void *arg);
void          wsosd_thread_join(wsosd_thread *t);

wsosd_mutex *wsosd_mutex_create(void);
void         wsosd_mutex_destroy(wsosd_mutex *m);
void         wsosd_mutex_lock(wsosd_mutex *m);
void         wsosd_mutex_unlock(wsosd_mutex *m);

wsosd_cond *wsosd_cond_create(void);
void        wsosd_cond_destroy(wsosd_cond *c);
void        wsosd_cond_wait(wsosd_cond *c, wsosd_mutex *m);
void        wsosd_cond_broadcast(wsosd_cond *c);

FILE  *wsosd_fopen(const char *path, const char *mode);
/* Читає весь файл; звільняти через free(). */
uint8_t *wsosd_read_file(const char *path, size_t *size);
int    wsosd_is_dir(const char *path);
int    wsosd_file_exists(const char *path);
int    wsosd_mkdir_p(const char *path);
int    wsosd_remove(const char *path);
int64_t wsosd_file_size(const char *path);   /* -1, якщо файлу немає */
int64_t wsosd_file_mtime(const char *path);  /* час зміни, Unix-секунди UTC; 0, якщо невідомо */
/* Читає n байт із позиції offset; повертає кількість прочитаних. */
size_t  wsosd_read_at(const char *path, int64_t offset, void *buf, size_t n);

/* Викликає cb для імені кожного елемента (не повного шляху) у dir. Зупиняється,
 * якщо cb повертає ненульове значення. Повертає 0 при успіху. */
int wsosd_list_dir(const char *dir, int (*cb)(void *user, const char *name, int is_dir),
                   void *user);

double wsosd_time_now(void);   /* монотонні секунди */

/* Під час рендеру: не даємо ПК заснути і (Windows 11) вимикаємо енергозбереження
 * EcoQoS, яке гальмує згорнуті та фонові вікна. Виклики вкладаються;
 * 0 знімає один рівень. */
void   wsosd_perf_mode(int on);
int    wsosd_cpu_count(void);
void   wsosd_set_env(const char *name, const char *value);

/* робота з рядками */
void   wsosd_strlcpy(char *dst, const char *src, size_t n);
const char *wsosd_path_basename(const char *path);
/* Записує `path` без розширення в out. */
void   wsosd_path_strip_ext(const char *path, char *out, size_t n);
const char *wsosd_path_ext(const char *path);  /* ".mp4" or "" */
void   wsosd_path_join(char *out, size_t n, const char *dir, const char *name);
void   wsosd_path_dirname(const char *path, char *out, size_t n);
int    wsosd_strcasecmp(const char *a, const char *b);

#endif
