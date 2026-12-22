/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Швидкість лише декодування, для `wsosd --bench`. */
#include "wsosd/wsosd.h"
#include "platform.h"
#include "media.h"

#include <stdio.h>
#include <string.h>

int wsosd_bench_decode(const char *video, int hw, double max_seconds, double *fps,
                       char *hw_used, size_t hw_len, char *err, size_t errlen)
{
    wsosd_input in;
    *fps = 0;
    if (wsosd_input_open(&in, video, hw, err, errlen) != 0) return -1;
    wsosd_strlcpy(hw_used, in.hw_name ? in.hw_name : "cpu", hw_len);

    int64_t frames = 0;
    double t0 = wsosd_time_now();
    int rc = 0;
    for (;;) {
        AVFrame *f;
        int r = wsosd_input_next(&in, &f, NULL, NULL, err, errlen);
        if (r == 1) break;
        if (r < 0) { rc = -1; break; }
        /* апаратний декодер може непомітно перейти на програмний для цього потоку */
        if (frames == 0 && in.hw_name && !in.hw_active)
            snprintf(hw_used, hw_len, "cpu (%s не підтримує це відео)", in.hw_name);
        frames++;
        double t = wsosd_input_frame_time(&in, f);
        av_frame_unref(f);
        if (max_seconds > 0 && t >= max_seconds) break;
    }
    double el = wsosd_time_now() - t0;
    if (rc == 0 && el > 0) *fps = frames / el;
    wsosd_input_close(&in);
    return rc;
}
