/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Файл .osd від Walksnail:
 *   заголовок 40 байт, перші 4 байти — ASCII-мітка польотного контролера
 *   N кадрів по 2124 байти: u32 LE час у мс + 53*20 номерів символів u16 LE */
#include "wsosd/wsosd.h"
#include "platform.h"

#include <stdlib.h>
#include <string.h>

#define OSD_HEADER_BYTES 40
#define OSD_FRAME_BYTES (4 + WSOSD_CELLS * 2)

static uint32_t rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static wsosd_fc fc_from_tag(const char *t)
{
    if (!memcmp(t, "BTFL", 4)) return WSOSD_FC_BETAFLIGHT;
    if (!memcmp(t, "INAV", 4)) return WSOSD_FC_INAV;
    if (!memcmp(t, "ARDU", 4)) return WSOSD_FC_ARDUPILOT;
    if (!memcmp(t, "KISS", 4)) return WSOSD_FC_KISS;
    if (!memcmp(t, "ULTR", 4)) return WSOSD_FC_KISS_ULTRA;
    if (!memcmp(t, "EMUF", 4)) return WSOSD_FC_EMUFLIGHT;
    if (!memcmp(t, "RTFL", 4)) return WSOSD_FC_ROTORFLIGHT;
    if (!memcmp(t, "QUIC", 4)) return WSOSD_FC_QUICKSILVER;
    if (!memcmp(t, "PX4", 3)) return WSOSD_FC_PX4;
    return WSOSD_FC_UNKNOWN;
}

const char *wsosd_fc_name(wsosd_fc fc)
{
    switch (fc) {
    case WSOSD_FC_BETAFLIGHT: return "Betaflight";
    case WSOSD_FC_INAV:       return "INAV";
    case WSOSD_FC_ARDUPILOT:  return "ArduPilot";
    case WSOSD_FC_KISS:       return "KISS";
    case WSOSD_FC_KISS_ULTRA: return "KISS Ultra";
    case WSOSD_FC_EMUFLIGHT:  return "EmuFlight";
    case WSOSD_FC_ROTORFLIGHT: return "Rotorflight";
    case WSOSD_FC_QUICKSILVER: return "Quicksilver";
    case WSOSD_FC_PX4:        return "PX4";
    default:                  return "Unknown";
    }
}

int wsosd_osd_load(const char *path, wsosd_osd_file *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof(*out));
    size_t size = 0;
    uint8_t *data = wsosd_read_file(path, &size);
    if (!data) {
        snprintf(err, errlen, "не вдалося прочитати файл OSD '%s'", path);
        return -1;
    }
    if (size < OSD_HEADER_BYTES + OSD_FRAME_BYTES) {
        free(data);
        snprintf(err, errlen, "файл OSD '%s' замалий (%zu байт)", path, size);
        return -1;
    }

    memcpy(out->fc_tag, data, 4);
    out->fc_tag[4] = 0;
    for (int i = 0; i < 4; i++)
        if ((unsigned char)out->fc_tag[i] < 32 || (unsigned char)out->fc_tag[i] > 126) out->fc_tag[i] = '?';
    out->fc = fc_from_tag((const char *)data);

    /* обрізаний останній кадр (запис обірвався) ігноруємо */
    size_t n = (size - OSD_HEADER_BYTES) / OSD_FRAME_BYTES;
    out->frames = (wsosd_osd_frame *)malloc(n * sizeof(wsosd_osd_frame));
    if (!out->frames) {
        free(data);
        snprintf(err, errlen, "бракує пам'яті");
        return -1;
    }

    size_t kept = 0;
    uint32_t last_t = 0;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *p = data + OSD_HEADER_BYTES + i * OSD_FRAME_BYTES;
        uint32_t t = rd_u32(p);
        /* мітки часу мають зростати; кадри-сміття відкидаємо */
        if (kept && t < last_t) continue;
        wsosd_osd_frame *f = &out->frames[kept++];
        f->time_ms = t;
        last_t = t;
        const uint8_t *g = p + 4;
        for (int c = 0; c < WSOSD_CELLS; c++) {
            uint16_t v = (uint16_t)(g[2 * c] | (g[2 * c + 1] << 8));
            f->cells[c] = (v == 0x20) ? 0 : v;   /* пробіл == порожньо */
        }
    }
    free(data);
    out->frame_count = (uint32_t)kept;

    if (kept >= 2) {
        uint32_t span = out->frames[kept - 1].time_ms - out->frames[0].time_ms;
        uint32_t interval = span / (uint32_t)(kept - 1);
        out->duration_ms = out->frames[kept - 1].time_ms + interval;
    } else {
        out->duration_ms = out->frames[0].time_ms + 100;
    }
    out->symbols = wsosd_osd_detect_symbols(out);
    return 0;
}

void wsosd_osd_free(wsosd_osd_file *f)
{
    if (!f) return;
    free(f->frames);
    memset(f, 0, sizeof(*f));
}
