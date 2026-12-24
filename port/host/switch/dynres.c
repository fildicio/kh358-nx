/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* dyn_res's controller and its size and mapping sums (dynres.h). */
#include "dynres.h"

#include <math.h>

#if defined(KHDAYS_DYNRES_SABOTAGE)
/* tools/tests/dynres_test.c's deliberate sabotage: a 2.25x level and no floor (the test must FAIL) */
const int KHDAYS_DYNRES_TWELFTHS[KHDAYS_DYNRES_LEVELS] = {12, 11, 9, 8, 7};
#else
const int KHDAYS_DYNRES_TWELFTHS[KHDAYS_DYNRES_LEVELS] = {12, 11, 10, 9, 8};
#endif

/* dyn_res_min's floor in quarter DS pixels, kept to the setting's 2.0..2.5 (8..10) */
static int floor_quarters(int min_quarters)
{
#if defined(DYN_RES_MIN_SABOTAGE)
    /* tools/tests/dyn_res_min_test.c's deliberate sabotage: dyn_res_min ignored, the floor the old 2.5x */
    (void)min_quarters;
    return KHDAYS_DYNRES_MIN_QUARTERS;
#else
    return min_quarters < 8 ? 8 : min_quarters > 10 ? 10 : min_quarters;
#endif
}

int khdays_dynres_min_level(int scale, int min_quarters)
{
    int level = 0;
    if (scale < 1) {
        scale = 1;
    }
    min_quarters = floor_quarters(min_quarters);
    /* level L's scale is scale * twelfths / 12 DS pixels, at least min_quarters / 4 */
    for (int l = 0; l < KHDAYS_DYNRES_LEVELS; ++l) {
        if (scale * KHDAYS_DYNRES_TWELFTHS[l] >= 3 * min_quarters) {
            level = l;
        }
    }
    return level;
}

void khdays_dynres_init(KhdaysDynRes *d, double target_ms, int scale, int min_quarters)
{
    d->target_ms = target_ms;
    d->level = 0;
    d->min_level = khdays_dynres_min_level(scale, min_quarters);
    d->over = d->under = 0;
    d->since = 0;
    d->raise_need = KHDAYS_DYNRES_RAISE;
    d->since_raise = -1;
    d->changes = 0;
}

static double pixels_at(int level) /* the draws' share of the full scale's pixels */
{
    const double r = (double)KHDAYS_DYNRES_TWELFTHS[level] / 12.0;
    return r * r;
}

static void change(KhdaysDynRes *d, int level)
{
    d->level = level;
    d->over = d->under = 0;
    d->since = 0;
    ++d->changes;
}

int khdays_dynres_step(KhdaysDynRes *d, double span_ms, double draws_ms, int drawn_level)
{
    ++d->since;
    if (d->since_raise >= 0) {
        ++d->since_raise;
    }
    if (d->since >= KHDAYS_DYNRES_CALM && d->raise_need > KHDAYS_DYNRES_RAISE) {
        d->raise_need = KHDAYS_DYNRES_RAISE;
    }
    /* only a frame drawn at the level now says what it costs (one drawn before a change is still in flight) */
    if (drawn_level != d->level || d->since <= KHDAYS_DYNRES_SETTLE) {
        return d->level;
    }
    if (draws_ms < 0.0) {
        draws_ms = 0.0;
    }
    {
        const int down = d->level + 1, up = d->level - 1;
        /* the draws are the part that scales with the pixels (fill-rate bound) */
        const double saved =
            down <= d->min_level ? draws_ms * (1.0 - pixels_at(down) / pixels_at(d->level)) : 0.0;
        const double predicted_up = up >= 0 ? span_ms + draws_ms * (pixels_at(up) / pixels_at(d->level) - 1.0) : 1e9;
        d->over = span_ms > d->target_ms && saved >= KHDAYS_DYNRES_GAIN ? d->over + 1 : 0;
        d->under = predicted_up < d->target_ms - KHDAYS_DYNRES_MARGIN ? d->under + 1 : 0;
        if (d->since < KHDAYS_DYNRES_HOLD) {
            return d->level;
        }
        if (d->over >= KHDAYS_DYNRES_DROP && down <= d->min_level) {
            if (d->since_raise >= 0 && d->since_raise <= KHDAYS_DYNRES_REVERT) {
                /* the last step up undone: wait longer before the next (no flicker between two levels) */
                d->raise_need = d->raise_need * 2 > KHDAYS_DYNRES_RAISE_MAX ? KHDAYS_DYNRES_RAISE_MAX
                                                                            : d->raise_need * 2;
            }
            d->since_raise = -1;
            change(d, down);
        } else if (d->under >= d->raise_need && up >= 0) {
            change(d, up);
            d->since_raise = 0;
        }
    }
    return d->level;
}

int khdays_dynres_size(int full, int units, int scale, int level, int min_quarters)
{
    int drawn, floor_px;
    if (level <= 0 || full < 1 || units < 1 || scale < 1) {
        return full;
    }
    if (level >= KHDAYS_DYNRES_LEVELS) {
        level = KHDAYS_DYNRES_LEVELS - 1;
    }
    drawn = (full * KHDAYS_DYNRES_TWELFTHS[level] + 11) / 12;
#if !defined(KHDAYS_DYNRES_SABOTAGE)
    floor_px = (units * floor_quarters(min_quarters) + 3) / 4; /* dyn_res_min units, rounded up */
    if (drawn < floor_px) {
        drawn = floor_px;
    }
#else
    (void)floor_px;
    (void)min_quarters;
#endif
    return drawn >= full ? full : drawn;
}

void khdays_dynres_map(int x, int full, int drawn, int *nearest, int *lo, int *hi, float *t)
{
    const float rx = (float)drawn / (float)full;
    const float u = ((float)x + 0.5f) * rx, f = u - 0.5f, i0 = floorf(f);
    int n = (int)floorf(u), a = (int)i0, b = a + 1;
    n = n > drawn - 1 ? drawn - 1 : n;
    a = a < 0 ? 0 : a > drawn - 1 ? drawn - 1 : a;
    b = b < 0 ? 0 : b > drawn - 1 ? drawn - 1 : b;
    *nearest = n;
    *lo = a;
    *hi = b;
    *t = f - i0;
}

int khdays_dynres_scale_x100(int scale, int level, int min_quarters)
{
    if (level <= 0) {
        return scale * 100;
    }
    if (level >= KHDAYS_DYNRES_LEVELS) {
        level = KHDAYS_DYNRES_LEVELS - 1;
    }
    {
        const int s = scale * 100 * KHDAYS_DYNRES_TWELFTHS[level] / 12;
#if !defined(KHDAYS_DYNRES_SABOTAGE)
        const int floor_x100 = floor_quarters(min_quarters) * 25;
        if (s < floor_x100) {
            return scale * 100 > floor_x100 ? floor_x100 : scale * 100;
        }
#else
        (void)min_quarters;
#endif
        return s;
    }
}

void khdays_dynres_sharp(const float f[3], const float g[3], const float j[3], const float k[3], const float e[3],
                         float out[3])
{
    /* native3d_pack_dyn_sharp.comp.glsl's sharpen(), kept alike: a 5-tap contrast-adaptive unsharp toward the
     * corners' centroid, less of it where the block's contrast is high (no halos on hard edges), and clamped
     * inside the corners' own range (bounded output) */
    for (int c = 0; c < 3; ++c) {
        const float s = (f[c] + g[c] + j[c] + k[c]) * 0.25f;
        float mn = f[c] < g[c] ? f[c] : g[c], mx = f[c] > g[c] ? f[c] : g[c];
        const float lo = j[c] < k[c] ? j[c] : k[c], hi = j[c] > k[c] ? j[c] : k[c];
        float gain, v;
        mn = mn < lo ? mn : lo;
        mx = mx > hi ? mx : hi;
        gain = 0.75f / (1.0f + 2.0f * (mx - mn));
        v = e[c] + (e[c] - s) * gain;
#if !defined(DYN_RES_SHARP_SABOTAGE)
        out[c] = v < mn ? mn : v > mx ? mx : v; /* the bounded clamp */
#else
        out[c] = v; /* tools/tests/dyn_res_sharp_test.c's deliberate sabotage: no clamp (the test must FAIL) */
#endif
    }
}
