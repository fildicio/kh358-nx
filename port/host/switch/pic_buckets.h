/* pic_fold and pic_buckets (settings.ini): the picture's tile buckets as onescreen_deko3d.c sorts and reports
 * them, plain C so tools/tests/pic_buckets_test.c checks them on the host.
 *
 * pic_fold: hd_pic_walk's walked tiles join the rest tiles' dispatch (onescreen_rest.comp draws them -- the same
 * picture, proven texel-for-texel over every effect by pic_rest_test), one bind and one dispatch less a picture.
 * Only where pic_fast draws the rest: the generated onescreen.comp would draw the walked tiles at the full
 * shader's price. The walk bucket was the escape from that full shader; the hardware logs of 9 Dec (pic_probe
 * parts per bucket) put the walk tiles at 8.0 us a tile and the slim rest tiles at 7.6 (3x, 460 MHz) -- the same
 * -- so the fold is expected to be free, and pic_fold = ab measures that pair on hardware. Set pic_fast = on
 * constant for that pair; never ab both (their turns coincide, the pairs then confound).
 *
 * pic_buckets: the pic: line's per-bucket numbers: the tiles each dispatch drew (lean, walk, rest), the pictures
 * the split left out with why (the reason hd_pic_split's percentages cannot see them), and -- with pic_probe on,
 * its stamps -- each dispatch's own us a tile. Diagnostic and free: the counters are the CPU's, no new GPU
 * stamps and no barriers (the rates read pic_probe's stamps when those are on). */
#ifndef KHDAYS_PIC_BUCKETS_H
#define KHDAYS_PIC_BUCKETS_H

#include <stdint.h>

#include "lever.h"    /* the ab levers' one turn helper: the off|on|ab truth table */
#include "pic_fast.h" /* KHDAYS_PIC_TURN and the turn cadence, shared with pic_fast's ab */

/* Why hd_pic_split drew no buckets on a picture (the first of these that fails), for the pic: line's counts. */
enum {
    KHDAYS_PIC_WHY_SPLIT = 0, /* it split: its tiles in the buckets */
    KHDAYS_PIC_WHY_OFF,       /* hd_pic_split off, or its ab turn's off */
    KHDAYS_PIC_WHY_NO_LEAN,   /* onescreen_lean.comp would not load */
    KHDAYS_PIC_WHY_NO_LISTS,  /* the CPU's tile lists (hd_cull cpu) were not made */
    KHDAYS_PIC_WHY_ANIMATED,  /* an animated backdrop's pieces: only the generated shader walks them */
    KHDAYS_PIC_WHY_COUNT
};

/* pic_buckets' way for this picture: 0 off, 1 on, 2 ab (`turn` this turn's: 1 on). */
static inline int khdays_pic_buckets_active(int setting, int turn)
{
#ifdef PIC_BUCKETS_SABOTAGE
    (void)turn;
    return setting != 0;
#else
    return khdays_lever_active(setting, turn);
#endif
}

/* pic_fold's way for this picture: the fold needs pic_fast's slim rest shader this picture (`fast_active`),
 * 0 off, 1 on, 2 ab (`turn` this turn's: 1 on). */
static inline int khdays_pic_fold_active(int setting, int turn, int fast_active)
{
#ifdef PIC_BUCKETS_SABOTAGE
    (void)fast_active;
    return setting == 1 || (setting == 2 && turn != 0);
#else
    return fast_active != 0 && khdays_lever_active(setting, turn);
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

/* pic_probe's parts (ticks) against the dispatches' own tile counts: each dispatch's us a tile (614.4 ticks a
 * us). An empty bucket: 0.0 and not counted; returns how many buckets were timed. The mapping is the stamps'
 * order: part 0 the lean dispatch, 1 the walk, 2 the rest (a folded picture's walked tiles are in its rest). */
static inline int khdays_pic_bucket_rates(const uint64_t parts[4], const uint64_t tiles[3], double rates[3])
{
    int timed = 0;
    for (int k = 0; k < 3; ++k) {
        rates[k] = 0.0;
        if (tiles[k] != 0) {
#ifdef PIC_BUCKETS_SABOTAGE
            rates[k] = (double)parts[k + 1] / 614.4 / (double)tiles[k];
#else
            rates[k] = (double)parts[k] / 614.4 / (double)tiles[k];
#endif
            ++timed;
        }
    }
    return timed;
}

#endif /* KHDAYS_PIC_BUCKETS_H */
