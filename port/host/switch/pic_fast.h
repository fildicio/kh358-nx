/* pic_fast (settings.ini): the picture's choices onescreen_deko3d.c makes on the CPU, plain C so
 * tools/tests/pic_fast_test.c checks them on the host.
 *
 * pic_fast: hd_pic_split's rest tiles (see-through map and panels, KH2 HUD images, 3D, round, repeat, and
 * pic_fold's folded piece-free tiles) are drawn by the hand-written onescreen_rest.comp instead of the
 * generated onescreen.comp -- the same texels without its ~10 KB of shared memory a group, its barriers and
 * its spills (85c682a3's port; the shader's own test is tools/tests/pic_rest_test.cpp).
 *
 * The two rules this header adds over 85c682a3 (its contract: the slim never draws an animated picture --
 * "never an animated one: the CPU keeps those frames off this shader", its backdrop_at). pic_fold folds
 * animated pictures' tiles into the buckets, so both rules keep the slim on 85c682a3's side of that line:
 * (1) a tile any piece can reach is never the slim shader's -- it has no piece walk (onescreen.comp's
 * per-tile piece lists), so a drawn-without-its-pieces tile shows the atlas's stale region where the piece
 * belongs (the 9 Dec screenshots' class);
 * (2) an animated picture's tile is never the slim shader's whatever its lists say -- the generated shader's
 * ground there is the flat Params.backdrop word plus the piece windows (onescreen.comp's is_animated branch),
 * while the slim's backdrop_at would show the picture bitmap clamped and smeared over the whole screen: the
 * panel where it is not (the tutorial panel on the wrong screen of the 10 Dec hardware bisect), its text
 * overlapping, the mission details' contrast gone.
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

/* May the slim rest shader draw these rest tiles? Never the ones the generated shader must draw (`needs_full`:
 * a piece or the animated ground reaches the slice). `active`: pic_fast's way this picture. */
static inline int khdays_pic_fast_slim(int active, int needs_full)
{
#ifdef PIC_FAST_SABOTAGE
    (void)needs_full;
    return active != 0; /* the 9 Dec bug class back: a piece tile drawn without its pieces */
#else
    return active != 0 && needs_full == 0;
#endif
}

/* The rest tile's sub-bucket: 1 = the generated shader's (its piece walk or its animated ground), 0 = the
 * slim's (piece-free, a static picture or a colour). Rules (1) and (2) above as routing facts for split_tiles:
 * `placed` pieces reach the tile, or the picture animates (`animated`). */
static inline int khdays_pic_rest_full(uint32_t placed, int animated)
{
#ifdef PIC_FAST_SABOTAGE
    (void)placed;
    (void)animated;
    return 0; /* both bug classes back: piece tiles and animated tiles in the slim's slice */
#else
    return animated || placed != 0u;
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
