/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* pic_piece_lean (settings.ini): which tiles of an animated picture the piece pass (onescreen_piece.comp) draws, as
 * onescreen_deko3d.c's split_tiles decides them -- plain C, so tools/tests/pic_piece_test.cpp checks them on the host.
 *
 * An animated picture's ground is the flat word and the pieces a tile's list names (onescreen.hlsl's animated_at). The
 * tiles a piece can reach all went to the generated shader (pic_buckets.h: only it walked pieces), the 40000-line
 * body that drew the busy menus' pictures at ~23 ms on 1032 tiles with no shape at all. A tile with no shape, or one
 * plain shape (the lean class: no flag but KOF_LOWER, no keys, not shrunk -- split_tiles' `plain`), needs from the
 * generated shader exactly what onescreen_lean.comp does: the ground, the 3D over it, the rule. The piece pass is
 * the lean pass with animated_at as its ground. Any other tile stays the generated shader's.
 * When unsure: the generated shader. */
#ifndef KHDAYS_PIC_PIECE_H
#define KHDAYS_PIC_PIECE_H

#include <stdint.h>

/* why a tile a piece reaches is not the piece pass's (the first that applies); OK: it is */
enum {
    KHDAYS_PPF_OK = 0,
    KHDAYS_PPF_OFF,      /* the lever is off in this window */
    KHDAYS_PPF_NO_SHADER, /* onescreen_piece.comp would not load */
    KHDAYS_PPF_NOT_ANIM, /* not an animated picture (its ground is the backdrop bitmap or the flat word) */
    KHDAYS_PPF_NO_PIECE, /* no piece reaches the tile: the lean/walk/rest bucket as before */
    KHDAYS_PPF_SHAPES,   /* a shape the lean class does not hold (keys, flags, shrunk, more than one) */
    KHDAYS_PPF_COUNT
};

/* pic_piece_lean's way for this picture: 0 off, 1 on, 2 ab (`turn` this turn's: 1 on) */
static inline int khdays_pic_piece_active(int setting, int turn)
{
    return setting == 1 || (setting == 2 && turn != 0);
}

/* The verdict for one tile of a split picture. `placed`: the pieces that can reach it (khdays_pic_placed), `plain`:
 * split_tiles' class test (no shape, or one lean shape). */
static inline int khdays_pic_piece_tile(int active, int ready, int animated, uint32_t placed, int plain)
{
    if (!active) {
        return KHDAYS_PPF_OFF;
    }
    if (!ready) {
        return KHDAYS_PPF_NO_SHADER;
    }
    if (!animated) {
        return KHDAYS_PPF_NOT_ANIM;
    }
    if (placed == 0u) {
        return KHDAYS_PPF_NO_PIECE;
    }
#ifndef PIC_PIECE_SABOTAGE_PLAIN
    if (!plain) {
        return KHDAYS_PPF_SHAPES;
    }
#else
    (void)plain; /* sabotage: a tile with any shape goes to the piece pass, which draws none of them */
#endif
    return KHDAYS_PPF_OK;
}

/* the tile's piece list words as the shader reads them: start/end of tile `t`'s slice in bins (bins[tiles + 1 + t]
 * to bins[tiles + 2 + t], absolute from the lists' first word), the pieces' indices in their own order */
static inline void khdays_pic_piece_slice(const uint32_t *bins, uint32_t tiles, uint32_t t, uint32_t *first,
                                          uint32_t *count)
{
    *first = bins[tiles + 1u + t];
    *count = bins[tiles + 2u + t] - bins[tiles + 1u + t];
}

#endif /* KHDAYS_PIC_PIECE_H */
