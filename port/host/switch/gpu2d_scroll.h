/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_scroll (settings.ini): when an engine's only change against its last compose is the BG scroll
 * registers, the last composed image is moved by that delta (a copy engine shift) and only the newly
 * exposed edge strips are composed -- not the whole screen. Pure C, no GPU: tools/tests/gpu2d_scroll_test.c
 * checks it on the host.
 *
 * What the census' "BG pages" are (this lever's investigation): a BG VRAM page's bytes (the tile map or
 * the characters); the scroll registers are never in them -- describe.c copies them into the description
 * (KDL_HOFS/KDL_VOFS, the affine KDL_REFX/KDL_REFY, KD_HOFS3D). So a scroll-only frame shows up as a
 * description change ("desc head"/"desc layers"), and the finer census below names it apart from a
 * map/char change.
 *
 * The shift's rule: the new output at (x, y) is the old image's at (x + dx, y + dy). That holds when only
 * the scroll words changed and every visible part samples its source shifted by the same (dx, dy): each
 * visible text layer's HOFS/VOFS move alike (modulo its wrap width), the 3D layer's KD_HOFS3D moves by dx
 * over 512 (never vertically) with its image unchanged, and nothing place-bound shows (sprites, windows,
 * mosaic, elements). What cannot shift that way -- an affine or bitmap layer (its reference point moves
 * the sample differently), parallax (layers by different deltas), sprites or windows in place -- falls
 * back to the whole compose, as does a shift past the screen.
 *
 * ab: on and off in turn every 300 frames (the compose's lever_turn, frame bit 0's flip).
 */
#ifndef KHDAYS_GPU2D_SCROLL_H
#define KHDAYS_GPU2D_SCROLL_H

#include <stdint.h>

#include "../../gfx/frame.h"

#ifdef __cplusplus
extern "C" {
#endif

/* What changed against an engine's last compose (the finer census; one per compose not reused) */
enum {
    GPU2D_SCROLL_NONE,    /* the description did not change */
    GPU2D_SCROLL_ONLY,    /* only the scroll words (KD_HOFS3D, the layers' KDL_HOFS..KDL_REFY) */
    GPU2D_SCROLL_MAPCHAR, /* no scroll change: 2D memory (a tile map or the characters) changed */
    GPU2D_SCROLL_BOTH,    /* the scroll words and the memory */
    GPU2D_SCROLL_OTHER,   /* any other description change */
    GPU2D_SCROLL_CLASSES
};

/* 1 when description word `i` is a scroll register (the layer words KDL_HOFS..KDL_REFY, KD_HOFS3D) */
static inline int khdays_gpu2d_scroll_word(uint32_t i)
{
    if (i == (uint32_t)KD_HOFS3D) {
        return 1;
    }
    for (uint32_t b = 0; b < 4u; ++b) {
        const uint32_t base = (uint32_t)KD_LAYERS + b * (uint32_t)KD_LAYER_WORDS;
        if (i >= base + (uint32_t)KDL_HOFS && i <= base + (uint32_t)KDL_REFY) {
            return 1;
        }
    }
    return 0;
}

/* The finer census' class of one compose: `was`/`now` the two descriptions (`words` words each), 
 * `pages_changed` whether any 2D/HD memory page the compose reads changed. */
static inline int khdays_gpu2d_scroll_classify(const uint32_t *was, const uint32_t *now, uint32_t words,
                                               int pages_changed)
{
    int scroll = 0;
    for (uint32_t i = 0; i < words; ++i) {
        if (was[i] != now[i]) {
            if (!khdays_gpu2d_scroll_word(i)) {
                return GPU2D_SCROLL_OTHER;
            }
            scroll = 1;
        }
    }
    if (!scroll) {
        return pages_changed ? GPU2D_SCROLL_MAPCHAR : GPU2D_SCROLL_NONE;
    }
#ifdef GPU2D_SCROLL_SABOTAGE
    return GPU2D_SCROLL_ONLY; /* the map/char pages' changes ride along as "scroll-only" */
#else
    return pages_changed ? GPU2D_SCROLL_BOTH : GPU2D_SCROLL_ONLY;
#endif
}

/* gpu2d_scroll's way this frame: 0 off, 1 on, 2 ab (`turn` the compose's lever_turn: its bit 0). */
static inline int khdays_gpu2d_scroll_wants(int setting, unsigned turn)
{
#ifdef GPU2D_SCROLL_SABOTAGE
    (void)turn;
    return setting != 0; /* ab never turns off */
#else
    return setting == 1 || (setting == 2 && (turn & 1u) != 0);
#endif
}

/* The shift itself: the new output at (x, y) is the old image's at (x + dx, y + dy), in DS dots */
typedef struct KhdaysGpu2dScrollShift {
    int dx, dy;
} KhdaysGpu2dScrollShift;

/* The smallest shift `cand` with cand = delta[i] (mod mod[i]) for every visible part's own wrap, or
 * none: *found 0. The layers wrap at their own widths (256..1024), so the one shift all of them agree
 * on is the shift of the screen. */
static inline int khdays_gpu2d_scroll_axis(const int32_t *delta, const uint32_t *mod, int n, int range,
                                           int *found)
{
    for (int d = 0; d < range; ++d) {
        for (int s = -1; s <= 1; s += 2) {
            const int cand = s * d; /* 0 twice, then -1, 1, -2, 2, ...: the smallest magnitude first */
            int ok = 1;
            for (int i = 0; i < n && ok; ++i) {
                const int32_t off = delta[i] - cand;
                if (mod[i] == 0u || off % (int32_t)mod[i] != 0) {
                    ok = 0;
                }
            }
            if (ok) {
                *found = 1;
                return cand;
            }
        }
    }
    *found = 0;
    return 0;
}

/* 1 when the old composed image moved by (dx, dy) IS the new one; *shift filled in. `layer3d_same`: the
 * 3D layer's image is the one the old compose read (else the 3D's own pixels moved too). Only the scroll
 * words may differ -- the finer census' GPU2D_SCROLL_ONLY -- and nothing place-bound may show. */
static inline int khdays_gpu2d_scroll_shift(const uint32_t *was, const uint32_t *now, uint32_t words,
                                            int layer3d_same, KhdaysGpu2dScrollShift *shift)
{
    uint32_t flags;
    int need3d = 0;
    int32_t dx_delta[5], dy_delta[5];
    uint32_t dx_mod[5], dy_mod[5];
    int dx_n = 0, dy_n = 0, dx_found = 0, dy_found = 0;
    shift->dx = shift->dy = 0;
    if (words <= (uint32_t)KD_SPRITES) {
        return 0; /* the whole description needed (the windows' rows, the sprites, the elements) */
    }
    for (uint32_t i = 0; i < words; ++i) {
        if (was[i] != now[i] && !khdays_gpu2d_scroll_word(i)) {
            return 0;
        }
    }
    flags = now[KD_FLAGS];
    if ((flags & KDF_DISPLAY_MASK) != 1u /* the layers shown, and only them */
        || (flags & KDF_OBJ_ON) != 0u    /* sprites sit at their OAM places: they would ride the shift */
        || ((flags >> KDF_WIN_ON_SHIFT) & 7u) != 0u /* the windows cut at fixed places */
        || now[KD_MOSAIC] != 0u || now[KD_ELEMENTS] != 0u) {
#ifdef GPU2D_SCROLL_SABOTAGE
        /* the place-bound parts forgotten: the shift runs over sprites and windows */
#else
        return 0;
#endif
    }
    for (uint32_t b = 0; b < 4u; ++b) {
        const uint32_t base = (uint32_t)KD_LAYERS + b * (uint32_t)KD_LAYER_WORDS;
        const uint32_t k = now[base + KDL_KIND] & 0xffu;
        if ((flags & (1u << (KDF_BG_ON_SHIFT + b))) == 0u || k == KDK_NONE) {
            continue;
        }
        if (k == KDK_3D) {
            /* the 3D layer: its image at (x + KD_HOFS3D, y) -- horizontally only */
            need3d = 1;
            if (dx_n < 5) {
                dx_delta[dx_n] = (int32_t)(now[KD_HOFS3D] - was[KD_HOFS3D]);
                dx_mod[dx_n] = 512u;
                ++dx_n;
            }
            continue;
        }
        if (k != KDK_TEXT) {
            return 0; /* an affine or bitmap layer: its reference point moves the sample differently */
        }
        if (now[base + KDL_WIDTH] == 0u || now[base + KDL_HEIGHT] == 0u || dx_n == 5) {
            return 0;
        }
        dx_delta[dx_n] = (int32_t)(now[base + KDL_HOFS] - was[base + KDL_HOFS]);
        dx_mod[dx_n] = now[base + KDL_WIDTH];
        ++dx_n;
        dy_delta[dy_n] = (int32_t)(now[base + KDL_VOFS] - was[base + KDL_VOFS]);
        dy_mod[dy_n] = now[base + KDL_HEIGHT];
        ++dy_n;
    }
    if (need3d) {
        if (!layer3d_same) {
            return 0;
        }
    }
    shift->dx = khdays_gpu2d_scroll_axis(dx_delta, dx_mod, dx_n, 256, &dx_found);
    shift->dy = khdays_gpu2d_scroll_axis(dy_delta, dy_mod, dy_n, 192, &dy_found);
    if (!dx_found || !dy_found || (need3d && shift->dy != 0)) {
        return 0;
    }
    return 1;
}

/* The strips the compose runs: DS dots, x1/y1 one past, multiples of 8 (the dispatch's groups) */
typedef struct KhdaysGpu2dScrollRect {
    int x0, y0, x1, y1;
} KhdaysGpu2dScrollRect;

/* The dots a moved image cannot cover: its edges exposed by the shift, rounded out to the dispatch's
 * 8-dot groups. `out` takes two. Returns the count, or -1 when every dot is exposed (|dx| >= w or
 * |dy| >= h: the whole screen composes) -- 0 with a zero shift is nothing to compose at all. */
static inline int khdays_gpu2d_scroll_rects(const KhdaysGpu2dScrollShift *s, int w, int h,
                                            KhdaysGpu2dScrollRect out[2])
{
    const int dx = s->dx, dy = s->dy;
    const int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    const int x0c = dx < 0 ? -dx : 0, y0c = dy < 0 ? -dy : 0; /* the copy's destination, its size */
    const int wc = w - ax, hc = h - ay;
    int n = 0;
    if (ax >= w || ay >= h) {
        return -1;
    }
    if (dy != 0) {
        /* the exposed row band, the whole width */
        out[n].x0 = 0;
        out[n].x1 = w;
        out[n].y0 = dy < 0 ? 0 : y0c + hc;
        out[n].y1 = dy < 0 ? y0c : h;
        ++n;
    }
    if (dx != 0) {
        /* the exposed column strip over the copy's rows */
        out[n].x0 = dx < 0 ? 0 : x0c + wc;
        out[n].x1 = dx < 0 ? x0c : w;
        out[n].y0 = y0c;
        out[n].y1 = y0c + hc;
        ++n;
    }
    for (int i = 0; i < n; ++i) {
        out[i].x0 &= ~7;
        out[i].y0 &= ~7;
#ifdef GPU2D_SCROLL_SABOTAGE
        out[i].x1 &= ~7; /* the last column's group rounded away: an edge strip left stale */
        out[i].y1 &= ~7;
#else
        out[i].x1 = (out[i].x1 + 7) & ~7;
        out[i].y1 = (out[i].y1 + 7) & ~7;
#endif
        if (out[i].x1 > w) {
            out[i].x1 = w;
        }
        if (out[i].y1 > h) {
            out[i].y1 = h;
        }
    }
    return n;
}

#ifdef __cplusplus
}
#endif

#endif
