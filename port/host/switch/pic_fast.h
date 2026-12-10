/* pic_fast (settings.ini): the picture's choices onescreen_deko3d.c makes on the CPU, plain C so
 * tools/tests/pic_fast_test.c checks them on the host.
 *
 * pic_fast: hd_pic_split's rest tiles (see-through map and panels, KH2 HUD images, 3D, round, repeat, and
 * pic_fold's folded piece-free tiles) are drawn by the hand-written onescreen_rest.comp instead of the
 * generated onescreen.comp -- the same texels without its ~10 KB of shared memory a group, its barriers and
 * its spills (85c682a3's port; the shader's own test is tools/tests/pic_rest_test.cpp).
 *
 * The three rules this header adds over 85c682a3 (its contract: the slim never draws an animated picture --
 * "never an animated one: the CPU keeps those frames off this shader", its backdrop_at). pic_fold folds
 * animated pictures' tiles into the buckets, so the rules keep the slim on 85c682a3's side of that line:
 * (1) a tile any piece can reach is never the slim shader's -- it has no piece walk (onescreen.comp's
 * per-tile piece lists), so a drawn-without-its-pieces tile shows the atlas's stale region where the piece
 * belongs (the 9 Dec screenshots' class);
 * (2) an animated picture's tile is never the slim shader's whatever its lists say -- the generated shader's
 * ground there is the flat Params.backdrop word plus the piece windows (onescreen.comp's is_animated branch),
 * while the slim's backdrop_at would show the picture bitmap clamped and smeared over the whole screen: the
 * panel where it is not (the tutorial panel on the wrong screen of the 10 Dec hardware bisect), its text
 * overlapping, the mission details' contrast gone;
 * (3) a tile whose listed shape carries ANY flag bit is never the slim shader's -- KOF_LOWER's lower-screen
 * source (the 2D the shape takes from upper2d or lower2d, per screen and the engines' swap), and every
 * effect bit outside the plain set (mirror, repeat, force, round, weight, see-through, dim, 3D, image and
 * its native fade, and the unlisted ones -- the fade window's among them): the 10 Dec bisect persisted
 * after (1) and (2), its wrong-screen/not-showing panel is in what the slim draws for these, and "when
 * unsure, route to the generated shader". The slim takes only wholly unflagged shapes.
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

/* Rule (3)'s fact: this shape's flags say the slim must not draw the tile. The plain set the slim fully
 * reproduces is empty -- KOF_LOWER is rule (3)'s own ban, every other KOF_* bit and any bit not even named
 * (0x2, 0x10, 0x20, 0x1000, ...) is "unsure", so the generated shader draws the tile. A tile is flagged if
 * ANY listed shape of it is. */
static inline int khdays_pic_rest_flagged(uint32_t flags)
{
#ifdef PIC_FAST_SABOTAGE
    (void)flags;
    return 0; /* the wrong-screen class back: flagged tiles in the slim's slice */
#else
    return flags != 0u; /* KHDAYS_PIC_SLIM_FLAGS 0x0: no flag bit the slim may draw */
#endif
}

/* The rest tile's sub-bucket: 1 = the generated shader's (its piece walk, its animated ground, or a flagged
 * shape), 0 = the slim's (piece-free, a static picture or a colour, wholly unflagged shapes). Rules (1)-(3)
 * above as routing facts for split_tiles: `placed` pieces reach the tile, the picture animates (`animated`),
 * or a listed shape is flagged (`flagged`). */
static inline int khdays_pic_rest_full(uint32_t placed, int animated, int flagged)
{
#ifdef PIC_FAST_SABOTAGE
    (void)placed;
    (void)animated;
    (void)flagged;
    return 0; /* all three bug classes back: piece, animated and flagged tiles in the slim's slice */
#else
    return animated || placed != 0u || flagged != 0;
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
