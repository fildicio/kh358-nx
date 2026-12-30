/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* slow3d.h -- when the 3D at N is too slow for the GPU and is drawn at the DS's size (1x) until the scene is light
 * again (raster3d_deko3d.c; settings.ini hd_3d_keep = on never does).
 *
 * 30 Dec, the camp's menu: Roxas shown in the DS's dots, 10 s long. The texture wait of a fade (load_boost) had the GPU
 * down at 76.8 MHz, a sixth of its clock, while it drew Holo-Missions' 90 polygons: 109 ms, read as a scene too heavy
 * for N. One such frame was enough, and only frames with a 3D count back, so the menu kept it. So now:
 *  - a frame the boost touched says nothing about the scene: not counted, slow or quiet;
 *  - one long frame is a hitch, not a heavy scene: SLOW3D_FRAMES running are (or one past SLOW3D_ONCE_MS, before the
 *    2 s after which the GPU is taken for hung);
 *  - a menu's 3D (its character: the camp's, or a list this small) always stays at N, also when the field before it
 *    was too slow.
 * Pure C, host-tested (tools/tests/slow3d_test.c); the window's thread only. */
#ifndef KHDAYS_SLOW3D_H
#define KHDAYS_SLOW3D_H

#define SLOW3D_MS 60.0
#define SLOW3D_FRAMES 3
#define SLOW3D_ONCE_MS 500.0
#define SLOW3D_RECOVER_MS 40.0
#define SLOW3D_QUIET 60       /* frames; doubled at each drop (up to 8x), so a scene on the edge cannot flap */
#define SLOW3D_MENU_POLYS 256 /* the camp's Roxas 121, Holo-Missions 90; a room's list is larger */

enum { SLOW3D_NOTHING = 0, SLOW3D_DROP, SLOW3D_BACK, SLOW3D_LOW_CLOCK /* a slow frame the boost explains */ };

typedef struct KhdaysSlow3d {
    int latched;     /* the 3D drawn at 1x, but a menu's */
    int slow_frames; /* running, over SLOW3D_MS at N */
    int scale;       /* the N it was too slow at */
    int quiet;       /* running, light enough for N */
    int drops;       /* so far, 4 at most: quiet's needed count */
} KhdaysSlow3d;

static inline int khdays_slow3d_menu(int in_camp, int npolys)
{
    return in_camp || npolys <= SLOW3D_MENU_POLYS;
}

/* The scale a list is drawn at, `scale` (N) asked for. */
static inline int khdays_slow3d_scale(const KhdaysSlow3d *s, int scale, int menu)
{
#ifdef KHDAYS_SLOW3D_SABOTAGE /* the test's: as before, the menu after the field */
    menu = 0;
#endif
    return s->latched && !menu ? 1 : scale;
}

static inline int khdays_slow3d_quiet_needed(const KhdaysSlow3d *s)
{
    return SLOW3D_QUIET << (s->drops > 0 ? s->drops - 1 : 0);
}

/* 1x's time grown by the pixels (an overestimate: the polygon work does not grow); N's own as it is */
static inline double khdays_slow3d_predicted(const KhdaysSlow3d *s, double ms, int scale)
{
    return scale > 1 ? ms : ms * (double)(s->scale * s->scale);
}

/* A frame drawn at `scale` took the GPU `ms`. `low_clock`: load_boost had the GPU's clock down in that time;
 * `keep`: hd_3d_keep. */
static inline int khdays_slow3d_step(KhdaysSlow3d *s, double ms, int scale, int menu, int low_clock, int keep)
{
    double once_ms = SLOW3D_ONCE_MS;
#ifdef KHDAYS_SLOW3D_SABOTAGE /* the test's: the rule up to build 1230d */
    menu = low_clock = 0;
    once_ms = 100.0;
#endif
    if (low_clock) {
        return scale > 1 && !s->latched && !keep && ms > SLOW3D_MS ? SLOW3D_LOW_CLOCK : SLOW3D_NOTHING;
    }
    if (!s->latched) {
        if (scale <= 1 || keep || menu) {
            s->slow_frames = 0;
            return SLOW3D_NOTHING;
        }
        s->slow_frames = ms > SLOW3D_MS ? s->slow_frames + 1 : 0;
        if (ms <= once_ms && s->slow_frames < SLOW3D_FRAMES) {
            return SLOW3D_NOTHING;
        }
        s->latched = 1;
        s->slow_frames = 0;
        s->scale = scale;
        s->quiet = 0;
        s->drops += s->drops < 4;
        return SLOW3D_DROP;
    }
    s->quiet = khdays_slow3d_predicted(s, ms, scale) < SLOW3D_RECOVER_MS ? s->quiet + 1 : 0;
    if (s->quiet < khdays_slow3d_quiet_needed(s)) {
        return SLOW3D_NOTHING;
    }
    s->latched = 0;
    return SLOW3D_BACK;
}

#endif
