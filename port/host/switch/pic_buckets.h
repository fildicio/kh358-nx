/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* pic_fold and pic_buckets (settings.ini): the picture's tile buckets as onescreen_deko3d.c sorts and reports
 * them, plain C so tools/tests/pic_buckets_test.c checks them on the host.
 *
 * pic_fold (default off): an animated picture's tiles fold into hd_pic_split's buckets too. Without it an
 * animated picture (the situation's atlas + its pieces, ui/composition.h) skips the split entirely -- "only
 * the generated shader walks them" -- and onescreen.comp draws the whole screen at the full shader's price
 * (the 1209 logs' ~15 ms pictures against ~3.4 clean). Folded, a tile any piece can reach joins the rest
 * tiles' dispatch, which is the generated shader's own per-tile lists -- the very code path, piece walk
 * included, that draws the tile unsplit -- and the piece-free tiles join the lean/walk dispatches by their
 * shapes' class. The lean/walk copies of the params carry no backdrop to sample (onescreen_deko3d.c's
 * AT_PARAMS_FLAT): an animated picture's ground is the flat Params.backdrop word, which is exactly what
 * their backdrop_at returns when backdrop_w is 0. The same picture: every tile is drawn by a shader that
 * walks exactly that tile's own lists (buckets and unsplit read the same hd_cull cpu bins).
 * ab: in turn every 300 pictures, each timed in the pic: line (with hd_pic_split = on; never ab both).
 *
 * pic_buckets (default off): the pic: line's per-bucket numbers: the tiles each dispatch drew (lean, walk,
 * rest), and the pictures the split left out with why (off / no lean / no lists / animated -- the 1209 logs'
 * ~15 ms windows that the % counters cannot see). Diagnostic and free: the counters are the CPU's, no new
 * GPU stamps and no barriers. */
#ifndef KHDAYS_PIC_BUCKETS_H
#define KHDAYS_PIC_BUCKETS_H

#include <stdint.h>

/* Why hd_pic_split drew no buckets on a picture (the first of these that fails), for the pic: line's counts. */
enum {
    KHDAYS_PIC_WHY_SPLIT = 0, /* it split: its tiles in the buckets */
    KHDAYS_PIC_WHY_OFF,       /* hd_pic_split off, or its ab turn's off */
    KHDAYS_PIC_WHY_NO_LEAN,   /* onescreen_lean.comp would not load */
    KHDAYS_PIC_WHY_NO_LISTS,  /* the CPU's tile lists (hd_cull cpu) were not made */
    KHDAYS_PIC_WHY_ANIMATED,  /* an animated picture with pic_fold off: only the generated shader walks pieces */
    KHDAYS_PIC_WHY_COUNT
};

/* The bucket a tile belongs to (KHDAYS_PIC_WHY_SPLIT's tiles, split_tiles' three lists). */
enum {
    KHDAYS_PIC_BUCKET_LEAN = 0, /* onescreen_lean.comp: no piece can reach it, no shape or one lean shape */
    KHDAYS_PIC_BUCKET_WALK,     /* onescreen_walk.comp: no piece can reach it, every shape walked-class */
    KHDAYS_PIC_BUCKET_REST      /* onescreen.comp's per-tile lists: pieces, or a shape class only it draws */
};

/* pic_buckets' way for this picture: 0 off, 1 on, 2 ab (`turn` this turn's: 1 on). */
static inline int khdays_pic_buckets_active(int setting, int turn)
{
#ifdef PIC_BUCKETS_SABOTAGE
    (void)turn;
    return setting != 0;
#else
    return setting == 1 || (setting == 2 && turn != 0);
#endif
}

/* pic_fold's way for this picture: 0 off, 1 on, 2 ab (`turn` this turn's: 1 on). */
static inline int khdays_pic_fold_active(int setting, int turn)
{
#ifdef PIC_BUCKETS_SABOTAGE
    (void)turn;
    return setting != 0;
#else
    return setting == 1 || (setting == 2 && turn != 0);
#endif
}

/* The picture's split's fate from the pieces of khdays_onescreen_nx_draw's condition, first failure wins. */
static inline int khdays_pic_split_why(int lean_ready, int lists, int split_on, int animated)
{
#ifdef PIC_BUCKETS_SABOTAGE
    (void)lean_ready;
    (void)lists;
    (void)split_on;
    (void)animated;
    return KHDAYS_PIC_WHY_ANIMATED;
#else
    if (!split_on) {
        return KHDAYS_PIC_WHY_OFF;
    }
    if (!lean_ready) {
        return KHDAYS_PIC_WHY_NO_LEAN;
    }
    if (!lists) {
        return KHDAYS_PIC_WHY_NO_LISTS;
    }
    return animated ? KHDAYS_PIC_WHY_ANIMATED : KHDAYS_PIC_WHY_SPLIT;
#endif
}

/* The pieces that can reach tile `t`: hd_cull cpu's bins hold each tile's shape list first (bins[t] to
 * bins[t + 1]), then its piece list (bins[tiles + 1 + t] to bins[tiles + 2 + t]); the generated shader reads
 * the same slices (`_1163 = lists + list_tiles_x * 24`). bins is bin_tiles' array, `tiles` = tiles_x * 24. */
static inline uint32_t khdays_pic_placed(const uint32_t *bins, uint32_t tiles, uint32_t t)
{
#ifdef PIC_BUCKETS_SABOTAGE
    (void)tiles;
    return bins[t + 1u] - bins[t]; /* the shape list's slice, not the pieces' */
#else
    return bins[tiles + 2u + t] - bins[tiles + 1u + t];
#endif
}

/* The bucket for a tile from its lists' shapes (`plain`/`walks`: split_tiles' class tests) and the pieces
 * that can reach it (`placed`, khdays_pic_placed): only onescreen.comp walks pieces, so a tile any piece can
 * reach is the rest bucket whatever its shapes are. */
static inline int khdays_pic_bucket(uint32_t placed, int plain, int walks)
{
#ifdef PIC_BUCKETS_SABOTAGE
    (void)placed; /* the animated gap back: a tile's pieces ignored */
#else
    if (placed != 0u) {
        return KHDAYS_PIC_BUCKET_REST;
    }
#endif
    return plain ? KHDAYS_PIC_BUCKET_LEAN : (walks ? KHDAYS_PIC_BUCKET_WALK : KHDAYS_PIC_BUCKET_REST);
}

/* pic_fold's tag for the pic: line: the state the pictures RAN at (`took`: the pictures the fold actually
 * took), not the ab knob's turn -- fbb24989's lesson: the log must say what ran. An on turn that saw no
 * animated picture says so ("nothing to fold"), as compose2d_hwtex.c's note distinguishes it from an off
 * turn. */
static inline const char *khdays_pic_fold_says(int setting, int turn, uint32_t took)
{
    if (setting == 1) {
        return "on";
    }
    if (setting != 2) {
        return "off";
    }
#ifdef PIC_BUCKETS_SABOTAGE
    (void)took;
    return turn != 0 ? "ab: on" : "ab: off"; /* the ask, not the draw */
#else
    if (turn == 0) {
        return "ab: off";
    }
    return took != 0u ? "ab: on" : "ab: on (nothing to fold)";
#endif
}

#endif /* KHDAYS_PIC_BUCKETS_H */
