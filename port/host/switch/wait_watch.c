/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* wait_watch.h */
#include "wait_watch.h"
#include <stdio.h>
#include <string.h>

#define STEPS 32
static struct {
    struct {
        const char *name;
        double wall, ran;
    } step[STEPS];
    int count, open;
    double wall, ran; /* at the last mark */
    double said_at;
    unsigned said;
} w;

void khdays_ww_begin(double wall_ms, double ran_ms)
{
    w.count = 0;
    w.open = 1;
    w.wall = wall_ms;
    w.ran = ran_ms;
}

void khdays_ww_mark(const char *step, double wall_ms, double ran_ms)
{
    int i = 0;
    if (!w.open) {
        return; /* a step outside a picture */
    }
    while (i < w.count && strcmp(w.step[i].name, step) != 0) {
        ++i;
    }
    if (i == w.count) {
        if (w.count == STEPS) {
            i = STEPS - 1; /* no room: its time goes to the last one's, never lost */
        } else {
            ++w.count;
            w.step[i].name = step;
            w.step[i].wall = w.step[i].ran = 0.0;
        }
    }
    w.step[i].wall += wall_ms - w.wall;
    w.step[i].ran += ran_ms - w.ran;
    w.wall = wall_ms;
    w.ran = ran_ms;
}

int khdays_ww_end(double wall_ms, double ran_ms, char *text, int size)
{
    int at = 0, slow = 0;
    if (!w.open) {
        return 0;
    }
    khdays_ww_mark("rest", wall_ms, ran_ms);
    w.open = 0;
    for (int i = 0; i < w.count; ++i) {
        slow |= w.step[i].wall >= WW_STEP_MS;
    }
    if (!slow || w.said >= WW_LINES || (w.said != 0u && wall_ms - w.said_at < WW_GAP_S * 1000.0)) {
        return 0;
    }
    ++w.said;
    w.said_at = wall_ms;
    text[0] = '\0';
    for (int k = 0; k < 4; ++k) {
        int most = -1;
        for (int i = 0; i < w.count; ++i) {
            if (w.step[i].wall >= 2.0 && (most < 0 || w.step[i].wall > w.step[most].wall)) {
                most = i;
            }
        }
        if (most < 0 || at >= size - 1) {
            break;
        }
        at += snprintf(text + at, (size_t)(size - at), "%s%s %.1f ms (ran %.1f)", at != 0 ? ", " : "", w.step[most].name,
                       w.step[most].wall, w.step[most].ran);
        w.step[most].wall = -1.0; /* said */
    }
    return 1;
}
