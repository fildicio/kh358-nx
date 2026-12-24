/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* cpu_trim's HUD cut on the host (port/ui/hud_window.h): the window-limited probe compare may
 * only answer "the same" when every byte a HUD piece could read is the same -- the window's
 * entries at the layer's scroll and the tiles those entries point at. The model here is the
 * contract, not hud.c: a piece's reads are the 33 x 25 entries at (hofs>>3)+i, (vofs>>3)+j
 * (hud.c place()/shown()/cell()'s khdays_bg_map_entry calls) and each read entry's tile bytes
 * (khdays_bg_cell_shows' size bytes, cell()'s 64). The scenarios are the ghost lesson's: a box
 * that vanishes (its tiles' pixels redrawn in place, map untouched), a box that moves (its
 * entries slide), and a box that changes outside the window -- the last must NOT defeat the
 * probe (that is the cut's whole win: today's whole-map compare loses every off-window write).
 * -DHUD_WINDOW_SABOTAGE (the window compared at the screen's corner instead of the layer's
 * scroll, the tiles left out) must FAIL it.
 *     cc -O2 -std=c11 -o build/tests/cpu_trim_hud tools/tests/cpu_trim_hud_test.c && \
 *        ./build/tests/cpu_trim_hud                                      # PASS
 *     cc -O2 -std=c11 -DHUD_WINDOW_SABOTAGE -o build/tests/cpu_trim_hud_sab \
 *        tools/tests/cpu_trim_hud_test.c && ./build/tests/cpu_trim_hud_sab   # FAIL (exit 1)
 * or tools/tests/cpu_trim_hud_test.sh, which does both and says which it expects. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../port/ui/hud_window.h"

static int failures;

#define CHECK(c, what)                                                                                                 \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            if (failures < 20) {                                                                                       \
                fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, what);                                         \
            }                                                                                                          \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

/* one map's bytes as the runtime hands them over: wt*ht entries, the 32x32-block layout */
#define MAX_BYTES (128u * 128u * 2u)
typedef struct {
    uint32_t wt, ht;
    int colors256;
    uint32_t hofs, vofs;
    uint8_t map[MAX_BYTES];
    uint8_t chars[KHDAYS_HUD_CHARS_SPAN];
} State;

static unsigned long long rng = 0x243f6a8885a308d3ull;

static unsigned rnd(unsigned mod)
{
    rng = rng * 6364136223846793005ull + 1442695040888963407ull;
    return (unsigned)((rng >> 33) % mod);
}

/* the entry at (cx, cy) the layout's own way -- GBATEK's screen entries in 32x32-cell blocks,
 * blocks_across = wt / 32 of them per block row -- written as a block index where bg.c and
 * hud_window.h write it as the three offsets. Equal for every cell and every DS text BG shape
 * (wt and ht are 32 or 64: 256x256 to 512x512 dots), which one check below proves cell by cell */
static uint32_t ref_entry(const uint8_t *map, uint32_t wt, uint32_t ht, int cx, int cy)
{
    cx = ((cx % (int)wt) + (int)wt) % (int)wt;
    cy = ((cy % (int)ht) + (int)ht) % (int)ht;
    const uint32_t a = ((uint32_t)(cy >> 5) * (wt / 32u) + (uint32_t)(cx >> 5)) * 0x800u +
                       (uint32_t)((cy & 31) * 32 + (cx & 31)) * 2u;
    return (uint32_t)(map[a] | (uint32_t)map[a + 1] << 8);
}

/* every byte a piece could read, both states compared bit for bit: the window's entries and each
 * read entry's tile (hud.c keeps 64 bytes of a tile whatever its size; cell_shows reads `size`) */
static int reads_same(const State *was, const State *now)
{
    const uint32_t size = was->colors256 ? 64u : 32u;
    if (was->wt != now->wt || was->ht != now->ht || was->colors256 != now->colors256 ||
        was->hofs != now->hofs || was->vofs != now->vofs) {
        return 0; /* hud_probe's layer compare must hold before the window is asked */
    }
    for (int j = 0; j < KHDAYS_HUD_WINDOW_CELLS_Y; ++j) {
        for (int i = 0; i < KHDAYS_HUD_WINDOW_CELLS_X; ++i) {
            const int cx = (int)(was->hofs >> 3) + i, cy = (int)(was->vofs >> 3) + j;
            const uint32_t e = ref_entry(was->map, was->wt, was->ht, cx, cy);
            if (e != ref_entry(now->map, now->wt, now->ht, cx, cy)) {
                return 0;
            }
            const uint32_t at = (e & 0x3ffu) * size;
            if (memcmp(was->chars + at, now->chars + at, 64u) != 0) {
                return 0;
            }
        }
    }
    return 1;
}

static int asked(const State *was, const State *now)
{
    return khdays_hud_window_same(was->map, now->map, was->wt, was->ht, was->hofs, was->vofs, was->chars, now->chars,
                                  KHDAYS_HUD_CHARS_SPAN);
}

static void fill(State *s, uint32_t wt, uint32_t ht, int colors256, uint32_t hofs, uint32_t vofs)
{
    s->wt = wt;
    s->ht = ht;
    s->colors256 = colors256;
    s->hofs = hofs;
    s->vofs = vofs;
    for (uint32_t i = 0; i < wt * ht * 2u; ++i) {
        s->map[i] = (uint8_t)rnd(256);
    }
    for (uint32_t i = 0; i < KHDAYS_HUD_CHARS_SPAN; ++i) {
        s->chars[i] = (uint8_t)rnd(256);
    }
}

/* the entry written the layout's own way (the same block rule ref_entry reads) */
static void set_entry(State *s, int cx, int cy, uint32_t entry)
{
    cx = ((cx % (int)s->wt) + (int)s->wt) % (int)s->wt;
    cy = ((cy % (int)s->ht) + (int)s->ht) % (int)s->ht;
    const uint32_t a = ((uint32_t)(cy >> 5) * (s->wt / 32u) + (uint32_t)(cx >> 5)) * 0x800u +
                       (uint32_t)((cy & 31) * 32 + (cx & 31)) * 2u;
    s->map[a] = (uint8_t)(entry & 0xffu);
    s->map[a + 1] = (uint8_t)(entry >> 8);
}

int main(void)
{
    /* the block rule must be the contiguous layout, every cell and shape */
    {
        static const uint32_t shapes[][2] = {{32, 32}, {64, 32}, {32, 64}, {64, 64}};
        for (size_t s = 0; s < sizeof(shapes) / sizeof(shapes[0]); ++s) {
            State st;
            fill(&st, shapes[s][0], shapes[s][1], 0, 0, 0);
            for (int cy = -2; cy < (int)st.ht + 2; ++cy) {
                for (int cx = -2; cx < (int)st.wt + 2; ++cx) {
                    CHECK(khdays_hud_window_entry(st.map, st.wt, st.ht, cx, cy) ==
                              ref_entry(st.map, st.wt, st.ht, cx, cy),
                          "the block rule and the contiguous layout disagree");
                }
            }
        }
    }

    /* nothing moved: the probe holds (and a whole picture stands again) */
    {
        State was, now;
        fill(&was, 64, 64, 1, 24, 16);
        now = was;
        CHECK(asked(&was, &now) == 1, "identical states must answer \"the same\"");
        CHECK(reads_same(&was, &now) == 1, "identical states read identically");
    }

    /* the vanishing box: a box of tiles' pixels redrawn in place under the HUD, the map untouched
     * (the ghost lesson's box) -- the probe must NOT hold */
    {
        State was, now;
        fill(&was, 64, 64, 1, 24, 16);
        now = was;
        const uint32_t size = 64u;
        for (int j = 0; j < 4; ++j) {
            for (int i = 0; i < 4; ++i) {
                const uint32_t e = ref_entry(now.map, now.wt, now.ht, (int)(now.hofs >> 3) + 8 + i,
                                             (int)(now.vofs >> 3) + 8 + j);
                memset(now.chars + (e & 0x3ffu) * size, 0, 64); /* the box's dots gone */
            }
        }
        CHECK(reads_same(&was, &now) == 0, "the vanished box's tiles must read differently");
        CHECK(asked(&was, &now) == 0, "a box that vanished must defeat the probe");
    }

    /* the moving box: its entries slide one cell right (two entries per row change) */
    {
        State was, now;
        fill(&was, 64, 64, 0, 24, 16);
        now = was;
        for (int j = 0; j < 4; ++j) {
            const uint32_t e = ref_entry(was.map, was.wt, was.ht, (int)(was.hofs >> 3) + 12,
                                         (int)(was.vofs >> 3) + 6 + j);
            set_entry(&now, (int)(now.hofs >> 3) + 12, (int)(now.vofs >> 3) + 6 + j, e ^ 0x3ffu);
        }
        CHECK(reads_same(&was, &now) == 0, "the moved box's entries must read differently");
        CHECK(asked(&was, &now) == 0, "a box that moved must defeat the probe");
    }

    /* the box outside the window: entries change far past the scrolled window -- the cut's win.
     * Today's whole-map compare loses this write; the window compare must hold and the pieces'
     * reads must be bit for bit the same */
    {
        State was, now;
        fill(&was, 64, 64, 1, 24, 16);
        now = was;
        for (int j = 0; j < 8; ++j) {
            for (int i = 0; i < 8; ++i) {
                set_entry(&now, (int)(now.hofs >> 3) + 40 + i, (int)(now.vofs >> 3) + 30 + j,
                          rnd(0x400) | (rnd(16u) << 12));
            }
        }
        CHECK(reads_same(&was, &now) == 1, "the outside box's writes must not reach the pieces' reads");
        CHECK(asked(&was, &now) == 1, "a box outside the window must not defeat the probe (the cut's win)");
    }

    /* the scrolled corner's trap: a change that lies in the window at the layer's scroll but past
     * the screen's corner (the -DHUD_WINDOW_SABOTAGE compare's blind spot) */
    {
        State was, now;
        fill(&was, 64, 64, 1, 24, 16); /* the window at cells (3..35) x (2..26) */
        now = was;
        set_entry(&now, (int)(now.hofs >> 3) + 32, (int)(now.vofs >> 3) + 23, rnd(0x400)); /* its far corner (35, 25) */
        CHECK(reads_same(&was, &now) == 0, "the trap cell is inside the window and must read differently");
        CHECK(asked(&was, &now) == 0, "a change inside the scrolled window must defeat the probe");
    }

    /* the tiles' trap: a tile the window reads redrawn in place (nothing else moves) */
    {
        State was, now;
        fill(&was, 64, 64, 1, 24, 16);
        now = was;
        const uint32_t e = ref_entry(now.map, now.wt, now.ht, (int)(now.hofs >> 3) + 2, (int)(now.vofs >> 3) + 2);
        now.chars[(e & 0x3ffu) * 64u + 5] ^= 0xffu;
        CHECK(reads_same(&was, &now) == 0, "the redrawn tile must read differently");
        CHECK(asked(&was, &now) == 0, "a redrawn tile the window reads must defeat the probe");
    }

    /* the general rule over random states and one random change each: "the same" only ever when
     * the pieces' reads are bit for bit the same, and always when the change cannot reach them */
    for (int trial = 0; trial < 20000; ++trial) {
        static const uint32_t shapes[][2] = {{32, 32}, {64, 32}, {32, 64}, {64, 64}};
        State was, now;
        const uint32_t *shape = shapes[rnd(4)];
        fill(&was, shape[0], shape[1], (int)rnd(2), rnd(32u) * 8u, rnd(32u) * 8u);
        now = was;
        switch (rnd(6)) {
        case 0: /* nothing */
            break;
        case 1: { /* an entry in the window */
            set_entry(&now, (int)(now.hofs >> 3) + (int)rnd(KHDAYS_HUD_WINDOW_CELLS_X),
                      (int)(now.vofs >> 3) + (int)rnd(KHDAYS_HUD_WINDOW_CELLS_Y), rnd(0x10000u));
            break;
        }
        case 2: { /* an entry outside the window */
            set_entry(&now, (int)(now.hofs >> 3) + KHDAYS_HUD_WINDOW_CELLS_X + (int)rnd(20),
                      (int)(now.vofs >> 3) + (int)rnd(KHDAYS_HUD_WINDOW_CELLS_Y), rnd(0x10000u));
            break;
        }
        case 3: { /* a tile a window entry points at */
            const uint32_t e = ref_entry(now.map, now.wt, now.ht, (int)(now.hofs >> 3) + (int)rnd(KHDAYS_HUD_WINDOW_CELLS_X),
                                         (int)(now.vofs >> 3) + (int)rnd(KHDAYS_HUD_WINDOW_CELLS_Y));
            const uint32_t size = now.colors256 ? 64u : 32u;
            now.chars[(e & 0x3ffu) * size + rnd(64u)] ^= (uint8_t)(1u + rnd(255u));
            break;
        }
        case 4: { /* a tile nothing in the window reads (may conservatively defeat: allowed) */
            now.chars[rnd(KHDAYS_HUD_CHARS_SPAN)] ^= 0x5au;
            break;
        }
        default: { /* a map byte somewhere past the window */
            const uint32_t cells = now.wt * now.ht;
            const uint32_t a = (KHDAYS_HUD_WINDOW_CELLS_X + rnd(cells)) % cells * 2u;
            now.map[a] ^= (uint8_t)(1u + rnd(255u));
            break;
        }
        }
        const int reads = reads_same(&was, &now);
        const int holds = asked(&was, &now);
        CHECK(!holds || reads, "\"the same\" was answered while a piece's read changed (a stale HUD)");
    }

    if (failures != 0) {
        printf("cpu_trim_hud_test: FAIL (%d)\n", failures);
        return 1;
    }
    printf("cpu_trim_hud_test: PASS\n");
    return 0;
}
