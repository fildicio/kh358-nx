/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* models_evict.h's rule. tools/tests/models_evict_test.sh builds it plain (must PASS) and with
 * -DMODELS_EVICT_SABOTAGE_EARLY / -DMODELS_EVICT_SABOTAGE_NOFLOOR (each must FAIL). */
#include <stdio.h>

#include "models_evict.h"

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
    unsigned drawn[40], out[40], now = 100000, n, i;
    unsigned char room[40] = {0};
    /* at or under the floor: nothing, however old */
    for (i = 0; i < 32; ++i) drawn[i] = 1000 + i;
    CHECK(khdays_models_evict_pick(drawn, room, 32, now, 32, out, 40) == 0);
    /* 36 models, all long idle: only down to the floor (4), oldest first */
    for (i = 0; i < 36; ++i) drawn[i] = 1000 + i * 10;
    drawn[7] = 50; /* the oldest */
    n = khdays_models_evict_pick(drawn, room, 36, now, 32, out, 40);
    CHECK(n == 4 && out[0] == 7 && out[1] == 0 && out[2] == 1 && out[3] == 2);
    /* the batch cap */
    n = khdays_models_evict_pick(drawn, room, 36, now, 0, out, 3);
    CHECK(n == 3);
    /* recently drawn (within the gap) stay, and the gap's edge: age == GAP stays */
    for (i = 0; i < 36; ++i) drawn[i] = now - 10;
    CHECK(khdays_models_evict_pick(drawn, room, 36, now, 32, out, 40) == 0);
    drawn[3] = now - KHDAYS_MODELS_EVICT_GAP;
    CHECK(khdays_models_evict_pick(drawn, room, 36, now, 32, out, 40) == 0);
    drawn[3] = now - KHDAYS_MODELS_EVICT_GAP - 1;
    n = khdays_models_evict_pick(drawn, room, 36, now, 32, out, 40);
    CHECK(n == 1 && out[0] == 3);
    /* never drawn (0) is never taken */
    for (i = 0; i < 36; ++i) drawn[i] = 0;
    CHECK(khdays_models_evict_pick(drawn, room, 36, now, 32, out, 40) == 0);
    /* a room waits longer */
    for (i = 0; i < 36; ++i) drawn[i] = now - 10;
    drawn[5] = now - KHDAYS_MODELS_EVICT_GAP - 100;
    room[5] = 1;
    CHECK(khdays_models_evict_pick(drawn, room, 36, now, 32, out, 40) == 0);
    drawn[5] = now - KHDAYS_MODELS_EVICT_ROOM_GAP - 1;
    n = khdays_models_evict_pick(drawn, room, 36, now, 32, out, 40);
    CHECK(n == 1 && out[0] == 5);
    /* little memory left: the floor falls, a held model past its time goes though few are held */
    CHECK(khdays_models_evict_floor(2048ull << 20) == KHDAYS_MODELS_EVICT_FLOOR);
    CHECK(khdays_models_evict_floor(KHDAYS_MODELS_EVICT_LOW_BYTES) == KHDAYS_MODELS_EVICT_FLOOR);
    CHECK(khdays_models_evict_floor(KHDAYS_MODELS_EVICT_LOW_BYTES - 1) == KHDAYS_MODELS_EVICT_FLOOR_LOW);
    for (i = 0; i < 8; ++i) { drawn[i] = 1000 + i; room[i] = 0; }
    CHECK(khdays_models_evict_pick(drawn, room, 8, now, khdays_models_evict_floor(2048ull << 20), out, 40) == 0);
    CHECK(khdays_models_evict_pick(drawn, room, 8, now, khdays_models_evict_floor(100ull << 20), out, 40) == 4);
    /* models_keep: kept under both limits only */
    CHECK(khdays_models_keep_small(20ull << 20, 400ull << 20));
    CHECK(!khdays_models_keep_small(20ull << 20, KHDAYS_MODELS_KEEP_FREE - 1));
    CHECK(!khdays_models_keep_small(KHDAYS_MODELS_KEEP_BYTES, 400ull << 20));
    if (failures) {
        fprintf(stderr, "models_evict_test: %d FAILED\n", failures);
        return 1;
    }
    printf("models_evict_test: PASS\n");
    return 0;
}
