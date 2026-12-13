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
 * (3) a tile whose listed shape carries a flag bit the slim does NOT fully reproduce is never the slim
 * shader's -- KOF_LOWER's lower-screen source (the swap class), KOF_3D's windows (the 3D's hide/has3d
 * finish), and any bit not even named (0x2, 0x10, 0x20, 0x200, 0x1000): the 10 Dec bisect persisted after
 * (1) and (2) with every flag bit banned, so the bug is in a flagged tile's draw, and "when unsure, route
 * to the generated shader". The bits the slim MAY draw (KHDAYS_PIC_SLIM_FLAGS) are the ones its walk
 * reproduces exactly and the fuzz proves (tools/tests/pic_rest_test.cpp, 200 000 texels over every effect):
 * mirror, repeat, force, round, weight, see-through, dim, image and its native fade -- all inside the
 * fuzz's region. The banned ones are where the proof does not reach: the fuzz stubs source_at (so the
 * KOF_LOWER pick and text_over are untested, and they sit at the wrong-screen symptom), ko_x3d and
 * ko_backdrop (so the whole 3D finish -- has3d/hide3d/finished3d/over3d, the "windows" class -- is
 * untested), and the unnamed bits are unknown by definition.
 *
 * ab: on and off in turn with lever_turn's bit 0 (compose2d_deko3d.c's ++lever_turn gate, every 300
 * composes -- the ab lesson: the pic_fast == 2 entry is in that gate's list, so the turn always
 * advances). The window's own line prints right after the flip and names the window that JUST ran
 * (khdays_pic_fast_ab_says's inversion). KHDAYS_PIC_TURN's counter is still pic_fold's / pic_buckets's
 * turn (they flip at idle's 300 pictures). */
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

/* The flag bits (port/gfx/onescreen.h's KOF_*; the shapes' KO_FLAGS word) count, for the histogram log's
 * per-bit counters (the names live with the log in onescreen_deko3d.c). */
#define KHDAYS_PIC_FLAG_BITS 18

/* Rule (3)'s allow-list: the flag bits the slim reproduces exactly (fuzz-proven walk, pic_rest_host's
 * region). KOF_LOWER (0x1) and KOF_3D (0x8000) and the unnamed ones are NOT here: the generated shader
 * draws any tile whose flags carry one of them. */
/* KOF_IMAGE (0x10000) is not here: on hardware (11 Dec) the slim drew the KH2 HP gauge's and portrait's
 * images as nothing (pic_fast off brought them back), so a tile holding an image is the generated shader's. */
#define KHDAYS_PIC_SLIM_FLAGS                                                                     \
    (0x4u | 0x8u | 0x40u | 0x80u | 0x100u | 0x400u | 0x800u | 0x2000u | 0x4000u |                \
     0x20000u) /* mirror x/y, repeat x/y, force, round, weight, see_through, dim, native_fade */

/* Rule (3)'s fact: this shape's flags carry a bit outside the slim's allow-list (KOF_LOWER, KOF_3D or an
 * unnamed one), so the generated shader draws the tile. A tile is flagged if ANY listed shape of it is. */
static inline int khdays_pic_rest_flagged(uint32_t flags)
{
#ifdef PIC_FAST_SABOTAGE
    (void)flags;
    return 0; /* the wrong-screen class back: flagged tiles in the slim's slice */
#else
    return (flags & ~(uint32_t)KHDAYS_PIC_SLIM_FLAGS) != 0u;
#endif
}

/* The bits that rule (3) blocks this shape's tile by (`khdays_pic_rest_flagged`'s bits themselves): what
 * the histogram log counts per bit for the tiles the generated shader drew. */
static inline uint32_t khdays_pic_rest_blockers(uint32_t flags)
{
    return flags & ~(uint32_t)KHDAYS_PIC_SLIM_FLAGS;
}

/* The histogram: one count per set bit of `flags` (khdays_pic_flag_names' order). */
static inline void khdays_pic_flag_hist(uint32_t hist[KHDAYS_PIC_FLAG_BITS], uint32_t flags)
{
    for (uint32_t b = 0u; b < KHDAYS_PIC_FLAG_BITS; ++b) {
        if ((flags & (1u << b)) != 0u) {
            ++hist[b];
        }
    }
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

/* pic_slim_anim (settings.ini): rule (2) as a lever -- 0 off (default, byte-identical: an animated picture's
 * tiles are the generated shader's), 1 on, 2 ab (`turn` this turn's: 1 on). On, an animated picture's tiles
 * are classified by rules (1) and (3) alone: khdays_pic_rest_full_anim below. Their slim dispatch binds the
 * flat params copy (onescreen_deko3d.c's AT_PARAMS_FLAT), so the slim's backdrop_at returns the flat
 * Params.backdrop word -- on a piece-free tile that IS the animated picture's ground (animated_at's piece
 * loop is the only thing drawn over the flat word and the tile's piece list is empty). The analysis and the
 * bug classes: docs/ai-tasks/pic-slim-anim.md. */
static inline int khdays_pic_slim_anim_active(int setting, int turn)
{
#ifdef PIC_SLIM_ANIM_SABOTAGE
    (void)turn;
    return setting != 0; /* the ab never turns: one mode forever (the ab lesson's lie) */
#else
    return setting == 1 || (setting == 2 && turn != 0);
#endif
}

/* Rule (2) behind pic_slim_anim: khdays_pic_rest_full with its animated term lifted when the lever lets the
 * slim draw the picture's tiles (`slim_anim`) -- rules (1) (a piece can reach) and (3) (a flagged shape) still
 * block, whatever the lever says. slim_anim 0 IS khdays_pic_rest_full: the default off is byte-identical. */
static inline int khdays_pic_rest_full_anim(uint32_t placed, int animated, int flagged, int slim_anim)
{
#ifdef PIC_SLIM_ANIM_SABOTAGE
    (void)placed;
    (void)animated;
    (void)slim_anim;
    return flagged != 0; /* the bug classes back: piece tiles and animated ones in the slim's slice even off */
#else
    return khdays_pic_rest_full(placed, animated && !slim_anim, flagged);
#endif
}

/* The ab line's label for the window that JUST ran. `turn_on`: the lever's answer AFTER the flip
 * (khdays_switch_pic_fast_on() at the ++lever_turn boundary), so a label naming the window that just
 * ran is the INVERSION of it -- the file_cache/gpu3d_trim idiom, here as the tested truth. */
static inline const char *khdays_pic_fast_ab_says(int turn_on)
{
#ifdef PIC_FAST_SABOTAGE
    return turn_on ? "on" : "off"; /* the label names the window that STARTS now -- the ab lesson's lie */
#else
    return turn_on ? "off" : "on";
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
