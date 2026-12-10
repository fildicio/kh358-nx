/* pic_fast (settings.ini): the picture's choices onescreen_deko3d.c makes on the CPU, plain C so
 * tools/tests/pic_fast_test.c checks them on the host.
 *
 * pic_fast: hd_pic_split's rest tiles (see-through map and panels, KH2 HUD images, 3D, round, repeat, and
 * pic_fold's folded piece-free tiles) are drawn by the hand-written onescreen_rest.comp instead of the
 * generated onescreen.comp -- the same texels without its ~10 KB of shared memory a group, its barriers and
 * its spills (85c682a3's port; the shader's own test is tools/tests/pic_rest_test.cpp).
 *
 * The one rule this header adds over 85c682a3: a tile any piece can reach is never the slim shader's. It
 * has no piece walk (onescreen.comp's per-tile piece lists), so a drawn-without-its-pieces tile shows the
 * atlas's stale region where the piece belongs -- a panel or menu where it was, not where it is (the 9 Dec
 * screenshots' class). pic_fold folds exactly those tiles into the rest bucket, so the slim takes only
 * pictures whose pieces cannot reach any tile; the rest stay the generated shader's, piece walk and all.
 *
 * ab: on and off in turn every KHDAYS_PIC_TURN pictures (idle's 300-picture counter: the _Static_assert in
 * onescreen_deko3d.c pins the two together -- frame bit 0's flip, the settings.ini line's promise). */
#ifndef KHDAYS_PIC_FAST_H
#define KHDAYS_PIC_FAST_H

#include <stdint.h>

#define KHDAYS_PIC_TURN 300 /* ab: pictures a turn */

/* pic_fast's way for this picture: 0 off, 1 on, 2 ab (`turn` this turn's: 1 on). `ready`: the shader loaded
 * (onescreen_rest.comp would not load: onescreen.comp draws the rest tiles as before). */
static inline int khdays_pic_fast_active(int setting, int turn, int ready)
{
#ifdef PIC_FAST_SABOTAGE
    (void)turn;
    return ready && setting != 0;
#else
    return ready && (setting == 1 || (setting == 2 && turn != 0));
#endif
}

/* May the slim rest shader draw these rest tiles? Never the ones a piece can reach (`pieced`: a piece
 * reaches a tile it would draw). `active`: pic_fast's way this picture. */
static inline int khdays_pic_fast_slim(int active, int pieced)
{
#ifdef PIC_FAST_SABOTAGE
    (void)pieced;
    return active != 0; /* the 9 Dec bug class back: a piece tile drawn without its pieces */
#else
    return active != 0 && pieced == 0;
#endif
}

/* The rest tile `placed` pieces can reach's sub-bucket: 1 = the generated shader's (its piece walk draws the
 * piece), 0 = the slim's (piece-free). This header's one rule, as a routing fact for split_tiles: a tile any
 * piece can reach is never the slim's. */
static inline int khdays_pic_rest_full(uint32_t placed)
{
#ifdef PIC_FAST_SABOTAGE
    (void)placed;
    return 0; /* the 9 Dec bug class back: a piece tile routed to the slim's slice */
#else
    return placed != 0u;
#endif
}

/* The turn after `pictures` pictures of this one: it flips every KHDAYS_PIC_TURN (frame bit 0's flip). */
static inline int khdays_pic_next_turn(int turn, uint32_t pictures)
{
#ifdef PIC_FAST_SABOTAGE
    return pictures != 0 ? turn ^ 1 : turn; /* every picture, not every turn */
#else
    return pictures == KHDAYS_PIC_TURN ? turn ^ 1 : turn;
#endif
}

#endif /* KHDAYS_PIC_FAST_H */
