/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* cpu_trim's HUD cut (settings.ini's cpu_trim, CPU_TRIM): what hud_probe may skip comparing when
 * it holds a part's replay. A piece's emit reads only the window of map entries the layer's scroll
 * puts under it -- hud.c's place(), shown() and cell() call khdays_bg_map_entry for
 * (hofs >> 3) + i, (vofs >> 3) + j with i < 33, j < 25 -- and the tile bytes those entries point
 * at (khdays_bg_cell_shows and the shown cells' chars read them). The whole map's compare (the
 * probe's, today) is defeated by any write anywhere in the layer, however far outside the window;
 * this one only by what the pieces could read. Pure C over byte blocks, no game state:
 * tools/tests/cpu_trim_hud_test.c checks it on the host (the moving/vanishing box scenarios), and
 * -DHUD_WINDOW_SABOTAGE (the window compared at the screen's corner instead of the layer's scroll,
 * the tiles' bytes left out: two stale-HUD ghosts in one) must FAIL it.
 *
 * Soundness is the claim that matters: "same" here must mean the pieces' reads would see the very
 * same bytes, or a replay shows a stale HUD. What may additionally defeat it (a tile outside the
 * window that moved) only costs a re-emit, never a wrong picture.
 */
#ifndef KHDAYS_HUD_WINDOW_H
#define KHDAYS_HUD_WINDOW_H

#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The window of entries the pieces read (hud.c's GW and GH) */
#define KHDAYS_HUD_WINDOW_CELLS_X 33
#define KHDAYS_HUD_WINDOW_CELLS_Y 25

/* How far past the chars base a piece's read reaches: the furthest tile (1023) at 64 bytes each,
 * and hud.c's cell() keeps 64 bytes of a tile whatever its size -- so 1023 * 64 + 64 */
#define KHDAYS_HUD_CHARS_SPAN (1023u * 64u + 64u)

/* The entry at cell (cx, cy) of a wt x ht-cell map, over the bytes khdays_bg_memory answered at
 * the map's base -- khdays_bg_map_entry's address rule (port/ui/bg.c) unchanged: the map in
 * 32x32-cell blocks, across first, then down. */
static inline uint32_t khdays_hud_window_entry(const uint8_t *map, uint32_t wt, uint32_t ht, int cx, int cy)
{
    uint32_t a;
    cx = ((cx % (int)wt) + (int)wt) % (int)wt;
    cy = ((cy % (int)ht) + (int)ht) % (int)ht;
    a = (uint32_t)(cy >> 5) * (wt == 64u ? 2u : 1u) * 0x800u + (uint32_t)(cx >> 5) * 0x800u +
        (uint32_t)((cy & 31) * 32 + (cx & 31)) * 2u;
    return (uint32_t)(map[a] | (uint32_t)map[a + 1] << 8);
}

/* Whether every byte a piece could read is as it was when `was_*` was kept. `was_map`/`now_map`
 * the wt*ht-entry maps, `hofs`/`vofs` the scroll both takes ran at (hud_probe's layer compare
 * holds it unchanged before this is asked), `was_chars`/`now_chars` KHDAYS_HUD_CHARS_SPAN bytes
 * from the layer's chars base. */
static inline int khdays_hud_window_same(const uint8_t *was_map, const uint8_t *now_map, uint32_t wt, uint32_t ht,
                                         uint32_t hofs, uint32_t vofs, const uint8_t *was_chars,
                                         const uint8_t *now_chars, uint32_t chars_span)
{
#ifdef HUD_WINDOW_SABOTAGE
    (void)hofs;
    (void)vofs;
#endif
    for (int j = 0; j < KHDAYS_HUD_WINDOW_CELLS_Y; ++j) {
        for (int i = 0; i < KHDAYS_HUD_WINDOW_CELLS_X; ++i) {
#ifdef HUD_WINDOW_SABOTAGE
            /* the careless compare: the window at the screen's corner, not at the layer's scroll
             * -- anything the scroll moved in under the HUD passes it (the ghost the moving box
             * finds) -- and the tiles below are left out entirely */
            const int cx = i, cy = j;
#else
            const int cx = (int)(hofs >> 3) + i, cy = (int)(vofs >> 3) + j;
#endif
            if (khdays_hud_window_entry(was_map, wt, ht, cx, cy) !=
                khdays_hud_window_entry(now_map, wt, ht, cx, cy)) {
                return 0;
            }
        }
    }
#ifdef HUD_WINDOW_SABOTAGE
    return 1;
#else
    /* the tiles those entries point at redrawn in place (a blink, a drain) change the piece with
     * the map untouched: the span every entry inside the window can reach, byte for byte */
    return memcmp(was_chars, now_chars, (size_t)chars_span) == 0;
#endif
}

#ifdef __cplusplus
}
#endif

#endif /* KHDAYS_HUD_WINDOW_H */
