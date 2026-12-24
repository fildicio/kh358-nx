/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_slice's plan: see gpu2d_slice.h. Every rule below follows the dispatch's own (the bounded
 * forms' rects in compose2d_deko3d.c), so a band's compose writes exactly the rows its name says. */
#include "gpu2d_slice.h"

void khdays_gpu2d_slice_band(int band, int bands, int w, int h, int *y0, int *y1)
{
    int groups, g0, g1;
    (void)w;
    if (bands < 1) {
        bands = 1;
    }
    if (band < 0) {
        band = 0;
    }
    if (band >= bands) {
        band = bands - 1;
    }
    /* rows in whole 8-dot groups: the group count split as evenly as the 8s allow, so the bands'
     * rows cover every row exactly once (a gap or an overlap would ghost a seam) */
    groups = (h + 7) / 8;
    g0 = groups * band / bands;
    g1 = groups * (band + 1) / bands;
    *y0 = g0 * 8;
    *y1 = g1 * 8 > h ? h : g1 * 8;
}

uint32_t khdays_gpu2d_slice_origin(int x0, int y0)
{
    /* compose2d_deko3d.c's bounded forms' encoding: 12 bits of x0/8, then 12 of y0/8 */
    return (uint32_t)(x0 / 8) | (uint32_t)(y0 / 8) << 12;
}

void khdays_gpu2d_slice_groups(int x0, int y0, int x1, int y1, uint32_t *gw, uint32_t *gh)
{
    *gw = x1 > x0 ? (uint32_t)(x1 - x0) / 8u : 0u;
    *gh = y1 > y0 ? (uint32_t)(y1 - y0) / 8u : 0u;
}

int khdays_gpu2d_slice_step(int *flight, int bands, int *band, int compose, int whole, int same,
                            int eligible)
{
#ifdef SLICE_SABOTAGE
    /* The bug the machine exists against (slice2d_test.sh must catch this build): the slice keeps
     * going when the inputs drifted -- the second band composes from newer inputs than the first,
     * a picture seamed between two frames (the plan's ghost). `same` ignored below. */
    same = 1;
#endif
    if (bands < 1) {
        bands = 1;
    }
    if (*flight > 0) {
        /* the image completes this frame, whatever the frame planned for it */
        if (compose && whole && same && eligible) {
            *band = *flight;
            *flight = *flight + 1 < bands ? *flight + 1 : 0;
            return KHDAYS_GPU2D_SLICE_BAND;
        }
        *band = 0;
        *flight = 0;
        return KHDAYS_GPU2D_SLICE_ABANDON;
    }
    if (compose && whole && eligible) {
        *band = 0;
        *flight = bands > 1 ? 1 : 0;
        return KHDAYS_GPU2D_SLICE_BAND0;
    }
    *band = 0;
    return KHDAYS_GPU2D_SLICE_NONE;
}
