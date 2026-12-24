/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* g3d_ledger.h: a swap's note keeps the live counters and clears them; a third-swap drop marks the OLDEST closed list
 * (not the newest), a VBlank marks the one shown; the text names them; the ring forgets old swaps; the flashing line
 * is rate limited. -DG3D_LEDGER_SABOTAGE_NODROP (the drop never marked) must FAIL. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "g3d_ledger.h"

static int failures;
#define CHECK(c)                                                                            \
    do {                                                                                    \
        if (!(c)) {                                                                         \
            if (failures < 20) fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++failures;                                                                     \
        }                                                                                   \
    } while (0)

int main(void)
{
    G3dLedger l;
    G3dLedgerLive live;
    char text[400];
    G3dLedgerSay say;
    memset(&l, 0, sizeof(l));
    memset(&live, 0, sizeof(live));

    /* swap 1: the game's list; swap 2: only the mods' (the black), its shape lists eaten, a draw stuck at depth 3 */
    live.passed = 12;
    live.draws = 5;
    live.claimed = 1;
    live.depth = 1;
    g3d_ledger_swap(&l, &live, 1, 733, 2550, 2);
    CHECK(live.passed == 0 && live.draws == 0 && live.depth == 0); /* cleared */
    live.eaten = 40;
    live.depth = 3;
    g3d_ledger_swap(&l, &live, 2, 0, 3872, 2);
    g3d_ledger_swap(&l, &live, 3, 733, 0, 1);
    CHECK(l.ring[1].game == 733 && l.ring[1].passed == 12 && l.ring[1].claimed == 1);
    CHECK(l.ring[2].game == 0 && l.ring[2].mods == 3872 && l.ring[2].eaten == 40 && l.ring[2].depth == 3);

    /* the third SwapBuffers before a VBlank dropped swap 1 (the oldest), then a VBlank showed 2 */
    g3d_ledger_dropped(&l, 1);
    g3d_ledger_shown(&l, 2);
    CHECK(l.ring[1].dropped == 1);
    CHECK(l.ring[2].dropped == 0 && l.ring[3].dropped == 0);
    CHECK(l.ring[2].shown == 1 && l.ring[1].shown == 0);

    CHECK(g3d_ledger_format(&l, 3, 3, text, sizeof(text)) == 3);
    CHECK(strstr(text, "s1 g733 m2550 f2 eat0/pass12 d5/c1 dep1 DROPPED") != NULL);
    CHECK(strstr(text, "s2 g0 m3872 f2 eat40/pass0 d0/c0 dep3 shown") != NULL);
    CHECK(strstr(text, "s3 g733 m0 f1") != NULL && strstr(text, "unshown") != NULL);
    CHECK(strstr(text, "s1 ") < strstr(text, "s2 ")); /* oldest first */
    CHECK(g3d_ledger_format(&l, 3, 3, text, 20) <= 1);  /* a small room: never overrun */

    /* the ring forgets: swap 1 is overwritten by swap 17 (16 slots); a drop of 1 then marks nothing */
    g3d_ledger_swap(&l, &live, 17, 1, 1, 1);
    g3d_ledger_dropped(&l, 1);
    CHECK(l.ring[1].swap == 17 && l.ring[1].dropped == 0);
    CHECK(g3d_ledger_format(&l, 17, 3, text, sizeof(text)) == 1); /* 15 and 16 were never noted */

    /* the line is rate limited: only on an empty list or a drop, the first at once, then every GAP pictures, capped */
    memset(&say, 0, sizeof(say));
    CHECK(!g3d_ledger_due(&say, 0, 0)); /* a normal picture never speaks */
    CHECK(g3d_ledger_due(&say, 1, 0));
    for (unsigned i = 1; i < G3D_LEDGER_GAP; ++i)
        CHECK(!g3d_ledger_due(&say, 1, 0));
    CHECK(g3d_ledger_due(&say, 0, 1));
    unsigned lines = 2;
    for (unsigned i = 0; i < 100000; ++i)
        lines += g3d_ledger_due(&say, 1, 1);
    CHECK(lines == G3D_LEDGER_LINES);

    if (failures) {
        fprintf(stderr, "g3d_ledger_test: %d FAILED\n", failures);
        return 1;
    }
    printf("g3d_ledger_test: PASS\n");
    return 0;
}
