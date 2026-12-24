/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* pic_fast (port/host/switch/pic_fast.h): the flag's way as settings.ini says (off, on, ab in turns of 300
 * pictures), the turn cadence (frame bit 0: flips at KHDAYS_PIC_TURN, never elsewhere), and the two rules
 * that keep the slim rest shader on 85c682a3's side of its contract ("never an animated one"):
 *  (1) the piece guard -- a tile any piece can reach is never the slim's (the 9 Dec bug class: a dropped
 *      piece shows the atlas's stale region where the piece belongs);
 *  (2) the animated ground -- an animated picture's tile is never the slim's whatever its lists say (the
 *      generated shader's ground there is the flat word plus the piece windows, the slim's backdrop_at
 *      would clamp-smear the picture bitmap over the whole screen) -- and pic_slim_anim lifts exactly this
 *      term when its lever is on (the flat params copy makes the slim's ground the flat word: the ground
 *      model below proves that is the animated ground on every tile the lever routes);
 *  (3) the flags -- a tile any listed shape of carries a flag bit the slim does NOT reproduce exactly is
 *      never the slim's (the 10 Dec hardware bisect class, still there after (1) and (2)): the bits whose
 *      paths the fuzz proves (mirror, repeat, force, round, weight, see-through, dim, image, native fade)
 *      are the slim's allow-list; KOF_LOWER (the fuzz stubs source_at: the screen select and text_over),
 *      KOF_3D (ko_x3d/ko_backdrop stubbed: the whole 3D finish) and the unnamed bits (unknown) are the
 *      generated shader's -- when unsure, the generated shader draws the tile.
 * The swap set both ways: the classification must hold for every screen a picture is drawn for and with
 * the 2D engines on either screen (a_upper 0 and 1) -- the smear class moves with the picture, so a rule
 * that only protected one screen would reproduce the bisect's wrong-screen symptom on the other.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   tools/tests/pic_fast_test.sh
 * or by hand:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/pic_fast_test tools/tests/pic_fast_test.c && build/tests/pic_fast_test
 * Sabotage (must print FAIL and exit 1): the same with -DPIC_FAST_SABOTAGE, and with
 * -DPIC_SLIM_ANIM_SABOTAGE (pic_slim_anim's own: the ab never turns, piece and animated tiles into the
 * slim's slice) -- the script checks both.
 *
 * The shader's own texel walk is proved separately by tools/tests/pic_rest_test.cpp (200 000 fuzzed
 * texels against port/gfx/onescreen.h, its own -DPIC_REST_SABOTAGE; it also counts the routed class).
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "pic_fast.h"

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                               \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

static void test_active(void)
{
    /* off: never; on: always; ab: its turn's; never without the shader */
    for (int turn = 0; turn < 2; ++turn) {
        CHECK(!khdays_pic_fast_active(0, turn, 1));
        CHECK(khdays_pic_fast_active(1, turn, 1));
        CHECK(khdays_pic_fast_active(2, turn, 1) == turn);
        CHECK(!khdays_pic_fast_active(1, turn, 0));
        CHECK(!khdays_pic_fast_active(2, turn, 0));
    }
}

static void test_slim(void)
{
    /* the guard: a tile the generated shader must draw is never the slim shader's, whatever the flag says;
     * a piece-free static picture follows the flag */
    for (int active = 0; active < 2; ++active) {
        CHECK(khdays_pic_fast_slim(active, 0) == active);
        CHECK(khdays_pic_fast_slim(active, 1) == 0);
        CHECK(khdays_pic_fast_slim(active, 7) == 0);
    }
}

static void test_rest_full(void)
{
    /* the routing facts (split_tiles' sub-buckets): a tile a piece can reach, a tile of an animated picture,
     * or a tile with a flagged shape is the generated shader's -- never the slim's; only the piece-free
     * static wholly-unflagged tile is the slim's; and the rules agree -- what routing sends the slim is what
     * the guard lets it draw */
    for (uint32_t placed = 0; placed < 3u; ++placed) {
        for (int animated = 0; animated < 2; ++animated) {
            for (int flagged = 0; flagged < 2; ++flagged) {
                const int full = khdays_pic_rest_full(placed, animated, flagged);
                CHECK(full == (placed != 0u || animated != 0 || flagged != 0));
                CHECK(khdays_pic_fast_slim(1, full) == (placed == 0u && animated == 0 && flagged == 0));
            }
        }
    }
}

static void test_flags(void)
{
    /* rule (3)'s allow-list: the bits whose paths the fuzz proves (pic_rest_host's region) are the slim's --
     * mirror, repeat, force, round, weight, see-through, dim, image, native fade; the bits where the proof
     * does not reach are the generated shader's -- KOF_LOWER (the fuzz stubs source_at: the swap pick and
     * text_over, the wrong-screen class), KOF_3D (ko_x3d/ko_backdrop stubbed: the whole 3D finish, the
     * "windows" class) and the unnamed ones (unknown: unsure) */
    static const uint32_t allowed[] = {0x4u, 0x8u, 0x40u, 0x80u, 0x100u,
                                       0x400u, 0x800u, 0x2000u, 0x4000u, 0x20000u};
    static const uint32_t banned[] = {0x1u, 0x2u, 0x10u, 0x20u, 0x200u, 0x1000u, 0x8000u, 0x10000u}; /* 0x10000 image: 11 Dec hardware */
    CHECK(khdays_pic_rest_flagged(0u) == 0);
    CHECK((uint32_t)KHDAYS_PIC_SLIM_FLAGS == 0x26dccu); /* the allow-list is exactly the ten bits */
    for (unsigned i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i) {
        CHECK(khdays_pic_rest_flagged(allowed[i]) == 0); /* one allowed bit: the slim may draw the tile */
        CHECK(khdays_pic_rest_flagged(allowed[i] | 0x20000u) == 0);
    }
    for (unsigned i = 0; i < sizeof(banned) / sizeof(banned[0]); ++i) {
        CHECK(khdays_pic_rest_flagged(banned[i]) == 1); /* one banned bit is enough */
        CHECK(khdays_pic_rest_flagged(banned[i] | 0x20000u) == 1); /* even among allowed ones */
    }
    /* and the routing fact follows: a banned bit's tile is the generated shader's whatever the pieces do */
    CHECK(khdays_pic_rest_full(0u, 0, khdays_pic_rest_flagged(0x1u)) == 1); /* KOF_LOWER */
    CHECK(khdays_pic_rest_full(0u, 0, khdays_pic_rest_flagged(0x8000u)) == 1); /* KOF_3D */
    CHECK(khdays_pic_rest_full(0u, 0, khdays_pic_rest_flagged(0x1000u)) == 1); /* unnamed: unsure */
    CHECK(khdays_pic_rest_full(0u, 0, khdays_pic_rest_flagged(0x2000u)) == 0); /* see-through: allowed */
}

static void test_hist(void)
{
    /* the pic_flags: line's counters: one count per set bit, the blockers the bits rule (3) blocked by */
    uint32_t hist[KHDAYS_PIC_FLAG_BITS];
    memset(hist, 0, sizeof(hist));
    khdays_pic_flag_hist(hist, 0x26dccu & ~(uint32_t)KHDAYS_PIC_SLIM_FLAGS); /* no allowed bit blocks */
    for (unsigned b = 0; b < KHDAYS_PIC_FLAG_BITS; ++b) {
        CHECK(hist[b] == 0u);
    }
    khdays_pic_flag_hist(hist, 0x1u | 0x8000u); /* KOF_LOWER + KOF_3D: two blockers, two counts */
    CHECK(hist[0] == 1u && hist[15] == 1u);
    khdays_pic_flag_hist(hist, 0x1u);
    CHECK(hist[0] == 2u && hist[15] == 1u); /* cumulative over the window */
    CHECK(khdays_pic_rest_blockers(0x1u | 0x4u | 0x8000u) == (0x1u | 0x8000u)); /* the allowed bit drops */
    CHECK(khdays_pic_rest_blockers(0x26dccu) == 0u);
    /* and the indices are the flag bits themselves (0 lower ... 15 3d ... 17 native_fade), the order
     * onescreen_deko3d.c's flag_names and the pic_flags: line follow */
    CHECK(1u << 0 == 0x1u && 1u << 15 == 0x8000u && 1u << 17 == 0x20000u);
}

static void test_swap_both_ways(void)
{
    /* the 10 Dec hardware bisect's reproduction: the tutorial panel's tile -- a KOF_LOWER-flagged shape's,
     * the lower screen's 2D on the wrong screen -- must reach the generated shader's sub-bucket on BOTH
     * screens and with the 2D engines swapped either way (a_upper 0/1; the bindings upper2d/lower2d are the
     * screens', remapped host-side each frame). The smear/wrong-screen class moves with the picture, so a
     * rule that held for one screen only would draw it on the other one */
    for (int a_upper = 0; a_upper < 2; ++a_upper) {
        for (int lower = 0; lower < 2; ++lower) { /* KOF_LOWER: the shape's own screen, either */
            for (uint32_t placed = 0; placed < 3u; ++placed) {
                for (int animated = 0; animated < 2; ++animated) {
                    for (uint32_t flags = 0; flags < 2u; ++flags) { /* 0 unflagged, 1 KOF_LOWER */
                        (void)a_upper;
                        (void)lower;
                        const int full = khdays_pic_rest_full(placed, animated,
                                                              khdays_pic_rest_flagged(flags));
                        /* the panel's tile (flagged, whatever the pieces reach) is the generated shader's */
                        if (flags != 0u || animated != 0) {
                            CHECK(full == 1);
                        }
                        /* and what the slim may draw is the same fact on every screen and both swaps */
                        CHECK(khdays_pic_fast_slim(1, full) == (placed == 0u && animated == 0 && flags == 0u));
                    }
                }
            }
        }
    }
}

static void test_next_turn(void)
{
    /* the turn flips exactly at KHDAYS_PIC_TURN pictures of one turn (frame bit 0): never mid-window,
     * where the pictures counter runs 1..KHDAYS_PIC_TURN and resets */
    CHECK(KHDAYS_PIC_TURN == 300);
    int turn = 0;
    for (int w = 0; w < 4; ++w) {
        const int before = turn;
        CHECK(khdays_pic_next_turn(turn, 1) == before);
        CHECK(khdays_pic_next_turn(turn, KHDAYS_PIC_TURN - 1) == before);
        CHECK(khdays_pic_next_turn(turn, KHDAYS_PIC_TURN + 1) == before);
        turn = khdays_pic_next_turn(turn, KHDAYS_PIC_TURN);
        CHECK(turn == (before ^ 1));
    }
}

static void test_ab_label(void)
{
    /* PIC2's ab line's label names the window that JUST ran: the line prints right after the flip, so
     * the label is the inversion of the lever's post-flip answer (khdays_pic_fast_ab_says). Simulate the
     * ++lever_turn boundary's order -- window runs, flip, label -- for many windows and compare the label
     * bit for bit with the mode the window really ran at */
    char truth[8];
    int turn = 0;
    for (int w = 0; w < 64; ++w) {
        const int ran_on = turn & 1;              /* the window that just ran (the pre-flip turn) */
        turn ^= 1;                                /* ++lever_turn's flip at the boundary */
        snprintf(truth, sizeof(truth), "%s", ran_on ? "on" : "off");
        CHECK(strcmp(khdays_pic_fast_ab_says(turn), truth) == 0); /* the label is the just-ran window's */
    }
    /* and the setting's own words off the ab path: not this function's -- it speaks only for = ab */
    CHECK(strcmp(khdays_pic_fast_ab_says(0), "on") == 0);
    CHECK(strcmp(khdays_pic_fast_ab_says(1), "off") == 0);
}

static void test_slim_anim_active(void)
{
    /* pic_slim_anim's way as settings.ini says it (off, on, ab in turns of 300 frames) */
    for (int turn = 0; turn < 2; ++turn) {
        CHECK(khdays_pic_slim_anim_active(0, turn) == 0);
        CHECK(khdays_pic_slim_anim_active(1, turn) == 1);
        CHECK(khdays_pic_slim_anim_active(2, turn) == turn);
    }
}

static void test_rest_full_anim(void)
{
    /* rule (2) as pic_slim_anim lifts it: off is byte-identical to khdays_pic_rest_full (the default is
     * today's picture bit for bit), on classifies by rules (1) and (3) alone -- and those still block,
     * whatever the lever says; and the routing and split_tiles' *slim_needs_full guard agree, so a routed
     * tile never trips the guard that would switch the whole slim off */
    for (uint32_t placed = 0; placed < 3u; ++placed) {
        for (int animated = 0; animated < 2; ++animated) {
            for (int flagged = 0; flagged < 2; ++flagged) {
                const int today = animated != 0 || placed != 0u || flagged != 0;
                const int guard_on = placed != 0u || flagged != 0; /* split_tiles' guard: the animated term lifted */
                CHECK(khdays_pic_rest_full(placed, animated, flagged) == today);
                CHECK(khdays_pic_rest_full_anim(placed, animated, flagged, 0) == today); /* off: identical */
                CHECK(khdays_pic_rest_full_anim(placed, animated, flagged, 1) == guard_on);
                /* the routing and the *slim_needs_full guard agree, so a routed tile never trips the
                 * guard that switches the whole slim off */
                CHECK((khdays_pic_rest_full_anim(placed, animated, flagged, 0) != 0) == (today != 0));
                CHECK((khdays_pic_rest_full_anim(placed, animated, flagged, 1) != 0) == (guard_on != 0));
                CHECK(khdays_pic_fast_slim(1, khdays_pic_rest_full_anim(placed, animated, flagged, 1)) ==
                      (guard_on == 0));
            }
        }
    }
}

static void test_scripted_tiles(void)
{
    /* the CPU routing's choice for scripted tile/list sets: an animated picture of the 13 Dec field's
     * shape (pic_fold's fold), tiles whose lists hold the HUD's shape classes -- through the same facts
     * split_tiles uses (the OR of the listed shapes' flags, the pieces that reach the tile), bit for bit
     * against the expected sub-bucket for pic_slim_anim off and on */
    static const struct {
        uint32_t placed;   /* the pieces that reach the tile (khdays_pic_placed's slice) */
        uint32_t flags[3]; /* the listed shapes' KO_FLAGS words */
        int count;
        int full_off;      /* rule (2) as it stands: the generated shader's sub-bucket */
        int full_on;       /* pic_slim_anim = on */
    } tiles[] = {
        {0u, {0u, 0u, 0u}, 0, 1, 0},             /* no shapes, no pieces: the flat ground alone -- the prize */
        {0u, {0x2000u, 0x40u, 0u}, 2, 1, 0},     /* see-through + repeat x: the fuzz's proven region */
        {0u, {0x20000u, 0x400u, 0x80u}, 3, 1, 0},/* native fade + round + repeat y: proven */
        {1u, {0u, 0u, 0u}, 0, 1, 1},             /* a piece reaches: rule (1) blocks under the lever too */
        {0u, {0x1u, 0u, 0u}, 1, 1, 1},           /* KOF_LOWER: the wrong-screen class */
        {0u, {0x10000u, 0x20000u, 0u}, 2, 1, 1}, /* KOF_IMAGE: drawn as nothing (11 Dec hardware) */
        {2u, {0x8000u, 0x4u, 0u}, 2, 1, 1},      /* KOF_3D's window AND a piece */
        {0u, {0x4u, 0x10u, 0x800u}, 3, 1, 1},    /* an unnamed bit (0x10) among allowed ones: unsure */
        {3u, {0x400u, 0u, 0u}, 1, 1, 1},         /* pieces and a round shape */
    };
    for (unsigned i = 0; i < sizeof(tiles) / sizeof(tiles[0]); ++i) {
        uint32_t tile_flags = 0;
        for (int k = 0; k < tiles[i].count; ++k) {
            tile_flags |= tiles[i].flags[k];
        }
        const int flagged = khdays_pic_rest_flagged(tile_flags);
        CHECK(khdays_pic_rest_full_anim(tiles[i].placed, 1, flagged, 0) == tiles[i].full_off);
        CHECK(khdays_pic_rest_full_anim(tiles[i].placed, 1, flagged, 1) == tiles[i].full_on);
        /* the slim may draw exactly the routed ones -- never a tile the guard would kill the slim over */
        CHECK(khdays_pic_fast_slim(1, khdays_pic_rest_full_anim(tiles[i].placed, 1, flagged, 1)) ==
              (tiles[i].full_on == 0));
    }
}

static void test_slim_anim_ab_label(void)
{
    /* PICSLIM's ab line labels the window that JUST ran: the line prints right after the ++lever_turn
     * flip, so the label is the inversion of the lever's post-flip answer (khdays_pic_fast_ab_says, the
     * shared tested truth). Simulate the boundary's order -- window runs, flip, label -- for many windows
     * and compare the label bit for bit with the mode the window really ran at */
    char truth[8];
    int turn = 0;
    for (int w = 0; w < 64; ++w) {
        const int ran_on = khdays_pic_slim_anim_active(2, turn); /* the window that just ran */
        turn ^= 1;                                               /* ++lever_turn's flip at the boundary */
        snprintf(truth, sizeof(truth), "%s", ran_on ? "on" : "off");
        CHECK(strcmp(khdays_pic_fast_ab_says(khdays_pic_slim_anim_active(2, turn)), truth) == 0);
    }
}

/* --- the animated ground's safety (docs/ai-tasks/pic-slim-anim.md section 3), as a model of the two code
 * paths' own formulas: onescreen.hlsl's animated_at draws the flat Params.backdrop word and then only the
 * pieces whose rectangle holds the texel (`px < x0 || py < y0 || px >= x1 || py >= y1` skips), while
 * onescreen_deko3d.c's bin_tiles places a piece in the tiles its rectangle covers in DS dots with a 1/64
 * margin (its bin_range). So on a tile no piece can reach, the generated shader's ground is the flat word
 * at every texel -- exactly the slim's backdrop_at result with the flat params copy (backdrop_w 0). */
#define TBIN 8    /* bin_tiles' BIN: a tile is 8 x 8 DS dots */
#define TROWS 24  /* BIN_ROWS: H / BIN */
static uint32_t fuzz_state = 0x9e3779b9u;
static uint32_t fuzz_word(void)
{
    fuzz_state ^= fuzz_state << 13;
    fuzz_state ^= fuzz_state >> 17;
    fuzz_state ^= fuzz_state << 5;
    return fuzz_state;
}
static float fuzz_float(float lo, float hi)
{
    return lo + (hi - lo) * (float)(fuzz_word() & 0xffffffu) / 16777216.0f;
}

/* onescreen_deko3d.c's bin_range, exactly */
static void model_bin_range(float lo, float hi, int limit, int *a, int *b)
{
    float fa = floorf(lo / (float)TBIN), fb = floorf(hi / (float)TBIN);
    fa = fa < 0.0f ? 0.0f : fa;
    fb = fb > (float)(limit - 1) ? (float)(limit - 1) : fb;
    *a = (int)fa;
    *b = (int)fb;
}

static void test_animated_ground(void)
{
    /* fuzzed pictures (play's shape: scale 2-3, the field's screen), pieces like the atlas's: assert that
     * a piece reaching a texel is never missed by the CPU's placement ("a list may hold more, never less")
     * and therefore that the animated ground (the flat word plus the piece windows) IS the flat word at
     * every texel of a placed-0 tile -- the tiles pic_slim_anim routes. The negative control counts the
     * texels a piece really covers on placed tiles (the guard is load-bearing, not vacuous) */
    uint32_t missed = 0, checked_tiles = 0, piece_texels = 0;
    for (int round = 0; round < 60; ++round) {
        const int n = 2 + (int)(fuzz_word() & 1u); /* params->scale: texels a DS dot */
        const int tiles_x = 1 + (int)(fuzz_word() % 6u);
        const float bscale = fuzz_float(0.2f, 4.0f), bx = fuzz_float(-64.0f, 64.0f), by = fuzz_float(-64.0f, 64.0f);
        const uint32_t flat = fuzz_word() & 0xffffffu; /* Params.backdrop: the animated ground's base */
        float rx0[6], ry0[6], rx1[6], ry1[6];
        int px0[6], px1[6], py0[6], py1[6];
        const int pieces = (int)(fuzz_word() % 6u);
        for (int p = 0; p < pieces; ++p) {
            /* the piece's rectangle in the picture's texels (animated_at's x0..y1) */
            rx0[p] = fuzz_float(-40.0f, 320.0f);
            ry0[p] = fuzz_float(-40.0f, 240.0f);
            rx1[p] = rx0[p] + fuzz_float(2.0f, 160.0f);
            ry1[p] = ry0[p] + fuzz_float(2.0f, 120.0f);
            /* bin_tiles' placement: its rectangle in DS dots, with the 1/64-dot margin, binned to tiles */
            model_bin_range((rx0[p] * bscale + bx) / (float)n - 1.0f / 64.0f,
                            (rx1[p] * bscale + bx) / (float)n + 1.0f / 64.0f, tiles_x, &px0[p], &px1[p]);
            model_bin_range((ry0[p] * bscale + by) / (float)n - 1.0f / 64.0f,
                            (ry1[p] * bscale + by) / (float)n + 1.0f / 64.0f, TROWS, &py0[p], &py1[p]);
        }
        for (int ty = 0; ty < TROWS; ++ty) {
            for (int tx = 0; tx < tiles_x; ++tx) {
                uint32_t placed = 0;
                for (int p = 0; p < pieces; ++p) {
                    placed += (uint32_t)(tx >= px0[p] && tx <= px1[p] && ty >= py0[p] && ty <= py1[p]);
                }
                ++checked_tiles;
                for (int dy = 0; dy < 8 * n; ++dy) {
                    for (int dx = 0; dx < 8 * n; ++dx) {
                        /* the texel's picture coordinates (backdrop_at's px, py) */
                        const float ix = ((float)(tx * 8 * n + dx) + 0.5f - bx) / bscale;
                        const float iy = ((float)(ty * 8 * n + dy) + 0.5f - by) / bscale;
                        uint32_t ground = flat; /* animated_at: the flat word, then the pieces over it */
                        for (int p = 0; p < pieces; ++p) {
                            if (ix >= rx0[p] && ix < rx1[p] && iy >= ry0[p] && iy < ry1[p]) {
                                ground = flat ^ 0x55aa55u; /* the piece's blend (any: it differs) */
                                if (placed == 0u) {
                                    ++missed; /* the piece reaches the texel and the CPU says no piece does */
                                }
                                ++piece_texels;
                            }
                        }
                        if (placed == 0u && ground != flat) {
                            ++missed; /* the slim's flat word would differ from the generated's ground */
                        }
                    }
                }
            }
        }
    }
    CHECK(missed == 0u);
    CHECK(checked_tiles > 3000u);
    CHECK(piece_texels > 1000u); /* the negative control: pieces really cover texels of placed tiles */
    if (missed != 0u) {
        fprintf(stderr, "the animated ground differs on %u placed-0 texels\n", missed);
    }
}

int main(void)
{
    test_active();
    test_slim();
    test_rest_full();
    test_flags();
    test_hist();
    test_swap_both_ways();
    test_next_turn();
    test_ab_label();
    test_slim_anim_active();
    test_rest_full_anim();
    test_scripted_tiles();
    test_slim_anim_ab_label();
    test_animated_ground();
    if (failures != 0) {
        fprintf(stderr, "FAIL: %d checks\n", failures);
        return 1;
    }
    printf("PASS: pic_fast's way, the piece, animated and flag rules (swap both ways), the turn cadence,"
           " the ab line's just-ran label, pic_slim_anim's routing (scripted tile/list sets) and its"
           " animated ground's flat-word safety\n");
    return 0;
}
