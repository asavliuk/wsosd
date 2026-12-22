/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Мінімальний розпаковувач ZIP для оновлень: методи «без стиснення» і Deflate.
 * Deflate розпаковує zlib-декодер, який уже є в stb_image (font.c). */
#include "wsosd/wsosd.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* з stb_image.h (реалізація — у font.c) */
char *stbi_zlib_decode_noheader_malloc(const char *buffer, int len, int *outlen);

static unsigned rd16(const uint8_t *p) { return p[0] | (p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

/* ім'я з архіву безпечне: без абсолютних шляхів і «..» */
static int safe_name(const char *n)
{
    if (!*n || n[0] == '/' || n[0] == '\\' || strchr(n, ':')) return 0;
    for (const char *p = n; *p;) {
        const char *e = p;
        while (*e && *e != '/' && *e != '\\') e++;
        if (e - p == 2 && p[0] == '.' && p[1] == '.') return 0;
        p = *e ? e + 1 : e;
    }
    return 1;
}

int wsosd_unzip(const char *zip, const char *dest, int strip, char *err, size_t errlen)
{
    int64_t zs = wsosd_file_size(zip);
    if (zs < 22 || zs > (int64_t)1 << 31) {
        snprintf(err, errlen, "архів пошкоджений або завеликий");
        return -1;
    }
    FILE *f = wsosd_fopen(zip, "rb");
    if (!f) {
        snprintf(err, errlen, "не вдалося відкрити архів");
        return -1;
    }
    uint8_t *z = (uint8_t *)malloc((size_t)zs);
    size_t got = z ? fread(z, 1, (size_t)zs, f) : 0;
    fclose(f);
    if (!z || got != (size_t)zs) {
        free(z);
        snprintf(err, errlen, "не вдалося прочитати архів");
        return -1;
    }
    /* кінець центрального каталогу — шукаємо з кінця */
    int64_t eocd = -1;
    for (int64_t i = zs - 22; i >= 0 && i >= zs - 22 - 65535; i--)
        if (rd32(z + i) == 0x06054b50) { eocd = i; break; }
    if (eocd < 0) {
        free(z);
        snprintf(err, errlen, "це не ZIP-архів");
        return -1;
    }
    unsigned count = rd16(z + eocd + 10);
    uint32_t cd = rd32(z + eocd + 16);
    int rc = 0, files = 0;
    for (unsigned k = 0; k < count && rc == 0; k++) {
        if ((int64_t)cd + 46 > zs || rd32(z + cd) != 0x02014b50) { rc = -1; snprintf(err, errlen, "пошкоджений каталог архіву"); break; }
        unsigned method = rd16(z + cd + 10), nlen = rd16(z + cd + 28), xlen = rd16(z + cd + 30), clen = rd16(z + cd + 32);
        uint32_t csize = rd32(z + cd + 20), usize = rd32(z + cd + 24), loff = rd32(z + cd + 42);
        char name[1024];
        if (nlen >= sizeof(name) || (int64_t)cd + 46 + nlen > zs) { rc = -1; snprintf(err, errlen, "задовге ім'я в архіві"); break; }
        memcpy(name, z + cd + 46, nlen);
        name[nlen] = 0;
        cd += 46 + nlen + xlen + clen;
        for (char *p = name; *p; p++) if (*p == '\\') *p = '/';
        /* відкидаємо перші strip компонентів шляху (напр. «WalksnailOSD-0.4.8/») */
        const char *rel = name;
        for (int s = 0; s < strip && *rel; s++) {
            const char *sl = strchr(rel, '/');
            rel = sl ? sl + 1 : rel + strlen(rel);
        }
        if (!*rel) continue;
        if (!safe_name(rel)) { rc = -1; snprintf(err, errlen, "небезпечне ім'я в архіві: %s", name); break; }
        char out[2048];
        wsosd_path_join(out, sizeof(out), dest, rel);
        for (char *p = out; *p; p++) if (*p == '/') *p = '\\';
        size_t ol = strlen(out);
        if (rel[strlen(rel) - 1] == '/') {   /* папка */
            if (ol && out[ol - 1] == '\\') out[ol - 1] = 0;
            wsosd_mkdir_p(out);
            continue;
        }
        char dir[2048];
        wsosd_path_dirname(out, dir, sizeof(dir));
        wsosd_mkdir_p(dir);
        if ((int64_t)loff + 30 > zs || rd32(z + loff) != 0x04034b50) { rc = -1; snprintf(err, errlen, "пошкоджений запис: %s", name); break; }
        int64_t data = (int64_t)loff + 30 + rd16(z + loff + 26) + rd16(z + loff + 28);
        if (data + csize > zs) { rc = -1; snprintf(err, errlen, "обрізаний архів: %s", name); break; }
        const uint8_t *src = z + data;
        char *buf = NULL;
        int blen = 0;
        if (method == 0) {
            blen = (int)csize;
        } else if (method == 8) {
            buf = stbi_zlib_decode_noheader_malloc((const char *)src, (int)csize, &blen);
            if (!buf || (uint32_t)blen != usize) { free(buf); rc = -1; snprintf(err, errlen, "не вдалося розпакувати: %s", name); break; }
            src = (const uint8_t *)buf;
        } else {
            rc = -1;
            snprintf(err, errlen, "непідтримуваний метод стиснення (%u): %s", method, name);
            break;
        }
        FILE *o = wsosd_fopen(out, "wb");
        if (!o || fwrite(src, 1, (size_t)blen, o) != (size_t)blen) {
            rc = -1;
            snprintf(err, errlen, "не вдалося записати %s", out);
        }
        if (o) fclose(o);
        free(buf);
        files++;
    }
    free(z);
    if (rc == 0 && files == 0) {
        snprintf(err, errlen, "архів порожній");
        rc = -1;
    }
    return rc;
}

/* «v0.4.10» -> 0x00040A..; порівнюємо як числа */
long wsosd_version_code(const char *v)
{
    while (*v && (*v < '0' || *v > '9')) v++;
    int a = 0, b = 0, c = 0;
    sscanf(v, "%d.%d.%d", &a, &b, &c);
    return (long)a * 1000000L + b * 1000L + c;
}
