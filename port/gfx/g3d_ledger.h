/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* g3d_ledger.h (20 Dec, cutscene 3D): a small ring of what each SwapBuffers closed, so one hardware session can prove
 * where the game's own polygons go in a story cutscene (the "black Darkside": a list of only the mods' polygons, and
 * the flashing frames). Per swap: the polygons recorded for the game and for the mods, the camera flushes, how many of
 * the game's model shape lists the mod path ate (khdays_models_shape: matrices only, nothing sent) and how many it
 * passed, the deepest model draw nesting seen, whether a third SwapBuffers dropped the list before a VBlank showed it,
 * and whether a VBlank showed it. Pure: no logging, no globals (the caller owns the ring). Text by ledger_format.
 * -DG3D_LEDGER_SABOTAGE_NODROP (the drop is never marked) must FAIL tools/tests/g3d_ledger_test.sh. */
#ifndef KHDAYS_G3D_LEDGER_H
#define KHDAYS_G3D_LEDGER_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define G3D_LEDGER_N 16u /* swaps remembered (a power of two) */

typedef struct G3dLedgerNote {
    uint32_t swap;       /* the SwapBuffers' number (1 on), 0 = empty slot */
    int32_t game, mods;  /* polygons recorded for the game's own / for the mods' (before clipping) */
    int32_t flushes;     /* camera flushes in the list */
    int32_t eaten, passed; /* model shape lists the mod path swallowed / left to the game, since the swap before */
    int32_t draws, claimed; /* outermost model draws begun / of them claimed by a mod, since the swap before */
    int32_t depth;       /* deepest model draw nesting seen in the list (stuck above 1 = a draw never ended) */
    uint8_t dropped;     /* a third SwapBuffers before a VBlank dropped it */
    uint8_t shown;       /* a VBlank showed it */
} G3dLedgerNote;

typedef struct G3dLedger {
    G3dLedgerNote ring[G3D_LEDGER_N];
    uint32_t vblanks_empty; /* VBlanks with no list waiting (the picture before stays) */
} G3dLedger;

/* The counters the list being built collects between two swaps */
typedef struct G3dLedgerLive {
    int32_t eaten, passed, draws, claimed, depth;
} G3dLedgerLive;

static inline G3dLedgerNote *g3d_ledger_find(G3dLedger *l, uint32_t swap)
{
    G3dLedgerNote *n = &l->ring[swap & (G3D_LEDGER_N - 1u)];
    return n->swap == swap ? n : NULL;
}

/* A SwapBuffers closed list number `swap`; the live counters are taken and cleared */
static inline void g3d_ledger_swap(G3dLedger *l, G3dLedgerLive *live, uint32_t swap, int32_t game, int32_t mods,
                                   int32_t flushes)
{
    G3dLedgerNote *n = &l->ring[swap & (G3D_LEDGER_N - 1u)];
    memset(n, 0, sizeof(*n));
    n->swap = swap;
    n->game = game;
    n->mods = mods;
    n->flushes = flushes;
    n->eaten = live->eaten;
    n->passed = live->passed;
    n->draws = live->draws;
    n->claimed = live->claimed;
    n->depth = live->depth;
    memset(live, 0, sizeof(*live));
}

/* A third SwapBuffers dropped list `swap` before any VBlank showed it */
static inline void g3d_ledger_dropped(G3dLedger *l, uint32_t swap)
{
#ifndef G3D_LEDGER_SABOTAGE_NODROP
    G3dLedgerNote *n = g3d_ledger_find(l, swap);
    if (n != NULL) {
        n->dropped = 1;
    }
#else
    (void)l;
    (void)swap;
#endif
}

static inline void g3d_ledger_shown(G3dLedger *l, uint32_t swap)
{
    G3dLedgerNote *n = g3d_ledger_find(l, swap);
    if (n != NULL) {
        n->shown = 1;
    }
}

/* The newest `count` swaps (up to the ring), oldest first, as "s1018 g733 m2550 f2 eat0/pass12 d3/c1 dep1 [SHOWN]",
 * ';' between, into `out`; the notes written. `newest` is the last swap's number. */
static inline int g3d_ledger_format(const G3dLedger *l, uint32_t newest, unsigned count, char *out, size_t room)
{
    size_t len = 0;
    int written = 0;
    if (room == 0) {
        return 0;
    }
    out[0] = 0;
    if (count > G3D_LEDGER_N) {
        count = G3D_LEDGER_N;
    }
    for (unsigned k = count; k-- > 0;) {
        const uint32_t swap = newest - k;
        const G3dLedgerNote *n = &l->ring[swap & (G3D_LEDGER_N - 1u)];
        int w;
        if (n->swap != swap || len + 1 >= room) {
            continue;
        }
        w = snprintf(out + len, room - len, "%ss%u g%d m%d f%d eat%d/pass%d d%d/c%d dep%d %s", written ? "; " : "",
                     (unsigned)n->swap, (int)n->game, (int)n->mods, (int)n->flushes, (int)n->eaten, (int)n->passed,
                     (int)n->draws, (int)n->claimed, (int)n->depth,
                     n->dropped ? "DROPPED" : n->shown ? "shown" : "unshown");
        if (w < 0 || (size_t)w >= room - len) {
            break;
        }
        len += (size_t)w;
        ++written;
    }
    return written;
}

/* The rate limit of the ledger's lines (flashing: an empty picture, or a list dropped since the picture before):
 * at most G3D_LEDGER_LINES for the run, G3D_LEDGER_GAP pictures apart */
#define G3D_LEDGER_LINES 24u
#define G3D_LEDGER_GAP 45u

typedef struct G3dLedgerSay {
    unsigned lines, since;
} G3dLedgerSay;

/* One picture built: whether the ledger's line is due (an empty list, or `new_drops` since the last picture) */
static inline int g3d_ledger_due(G3dLedgerSay *s, int empty, unsigned new_drops)
{
    ++s->since;
    if ((empty || new_drops != 0) && (s->lines == 0 || s->since >= G3D_LEDGER_GAP) && s->lines < G3D_LEDGER_LINES) {
        s->since = 0;
        ++s->lines;
        return 1;
    }
    return 0;
}

#endif
