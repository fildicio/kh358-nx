/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* SPRITES2D (gpu2d_sprites): the DS dots a sprites-only change can touch, as pure C.
 *
 * Between two composes of one engine, when every description word outside the 128 sprites' own words
 * (the head, layers, windows, mosaic, palettes, elements, left-out bits) is byte-identical -- and the
 * caller has checked that no page, picture or 3D moved -- a dot's composed colour can differ only if
 * a changed sprite covered it in the old or the new description (kd_sprites reads a dot's covering
 * sprites' words and the memory, and nothing else of the sprites). So the rects are, per sprite whose
 * six words changed, its box in the old words (if shown) and in the new (if shown): the columns
 * X .. X + box width, the rows box.y .. + box height wrapping at 256, clipped to the 256 x 192
 * screen and rounded out to 8-dot groups (the dispatch's groups).
 * Pure C, no GPU: tools/tests/sprite_rects_test.c checks it against a per-dot coverage walk. */
#ifndef KHDAYS_SPRITE_RECTS_H
#define KHDAYS_SPRITE_RECTS_H

#include <stdint.h>
#include <string.h>

#include "../../gfx/frame.h"

typedef struct KhdaysSpriteRect {
    int x0, y0, x1, y1; /* DS dots, x1/y1 one past, multiples of 8 */
} KhdaysSpriteRect;

enum {
    SPRITE_RECTS_OK,      /* out[0 .. *n) hold the rects (at least one) */
    SPRITE_RECTS_OTHER,   /* a word outside the sprites' own differs: not this lever's change */
    SPRITE_RECTS_MOSAIC,  /* the mosaic is on: a changed dot reaches its block's others (whole compose) */
    SPRITE_RECTS_NONE     /* no shown sprite's words changed: nothing to bound (whole compose) */
};

/* a sprite's box in `d` (0 when not shown) as up to two screen rects (the wrap's second piece) */
static inline int khdays_sprite_rect_of(const uint32_t *d, uint32_t i, KhdaysSpriteRect *r)
{
    const uint32_t base = KD_SPRITES + i * KD_SPRITE_WORDS, box = d[base + KDS_BOX];
    const int x = (int)d[base + KDS_X], y = (int)(box & 0xffu);
    const int bw = (int)((box >> 8) & 0xffu), bh = (int)((box >> 16) & 0xffu);
    int n = 0;
    if (!(d[base + KDS_SIZE] & KDS_SHOWN) || bw == 0 || bh == 0) {
        return 0;
    }
    for (int piece = 0; piece < 2; ++piece) {
        int y0 = piece == 0 ? y : 0, y1 = piece == 0 ? y + bh : y + bh - 256;
        int x0 = x, x1 = x + bw;
        if (piece == 1 && y + bh <= 256) {
            break; /* no wrap */
        }
        if (y1 > 192) y1 = 192;
        if (x0 < 0) x0 = 0;
        if (x1 > 256) x1 = 256;
        if (x1 <= x0 || y1 <= y0) {
            continue; /* off the screen */
        }
        r[n].x0 = x0 & ~7;
        r[n].y0 = y0 & ~7;
        r[n].x1 = (x1 + 7) & ~7;
        r[n].y1 = (y1 + 7) & ~7;
        ++n;
    }
    return n;
}

/* `was`/`now`: the two built descriptions, `words` long (the whole length compared, palettes and element
 * records included). At most `max` rects (max >= 1): past it the rects collapse to their bounding box. */
static inline int khdays_sprite_rects(const uint32_t *was, const uint32_t *now, uint32_t words,
                                      KhdaysSpriteRect *out, uint32_t max, uint32_t *n)
{
    uint32_t count = 0;
    int over = 0;
    KhdaysSpriteRect box = {256, 192, 0, 0};
    *n = 0;
    if (words < KD_WIDE || memcmp(was, now, KD_SPRITES * 4u) != 0 ||
        memcmp(was + KD_WIDE, now + KD_WIDE, (words - KD_WIDE) * 4u) != 0) {
        return SPRITE_RECTS_OTHER;
    }
    if ((now[KD_MOSAIC] & 0x1f1fu) != 0u || (was[KD_MOSAIC] & 0x1f1fu) != 0u) {
        return SPRITE_RECTS_MOSAIC;
    }
    for (uint32_t i = 0; i < 128u; ++i) {
        const uint32_t base = KD_SPRITES + i * KD_SPRITE_WORDS;
        KhdaysSpriteRect r[4];
        int k = 0;
        if (memcmp(was + base, now + base, KD_SPRITE_WORDS * 4u) == 0) {
            continue;
        }
#ifndef SPRITE_RECTS_SABOTAGE /* the bug the test guards: the old box left out (the sprite's old dots keep it) */
        k += khdays_sprite_rect_of(was, i, r + k);
#endif
        k += khdays_sprite_rect_of(now, i, r + k);
        for (int j = 0; j < k; ++j) {
            if (r[j].x0 < box.x0) box.x0 = r[j].x0;
            if (r[j].y0 < box.y0) box.y0 = r[j].y0;
            if (r[j].x1 > box.x1) box.x1 = r[j].x1;
            if (r[j].y1 > box.y1) box.y1 = r[j].y1;
            if (count < max) {
                out[count] = r[j];
            } else {
                over = 1;
            }
            ++count;
        }
    }
    if (count == 0u) {
        return SPRITE_RECTS_NONE;
    }
    if (over) {
        out[0] = box;
        count = 1u;
    }
    *n = count;
    return SPRITE_RECTS_OK;
}

/* the trigger: engine_same's fail mask exactly the sprite-words class (reuse_verdict.h's WHY_DESC_SPRITES),
 * not the tutorial or a movie scene (their panels and frames are no HUD pieces: BGPART's lesson) */
static inline int khdays_sprites_candidate(uint32_t fail_mask, uint32_t sprites_bit, int tutorial, int movie)
{
    return fail_mask == sprites_bit && !tutorial && !movie;
}

#endif
