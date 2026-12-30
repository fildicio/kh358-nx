/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* load_boost proved on the host (port/host/switch/load_boost.c, the file the Switch builds -- no <switch.h>):
 *
 * 1. off (load_boost off, or fast_clocks on): nothing ever boosts;
 * 2. play: the game's thread busy 20-130 ms a frame (its hitches) and waiting between, workers building
 *    ahead meanwhile (they ask nothing) -- never boosts;
 * 3. a room_wait the room was ready for (3 ms, 15 ms) never boosts; a long one (1.5 s) boosts after 16 ms and
 *    goes back the moment it ends;
 * 4. a load on the game's thread (1224 ms without a wait, polled every 100 ms) boosts once 200 ms in and goes
 *    back at its first wait;
 * 5. nesting: an inner scope closing keeps the boost; the outer one ends it;
 * 6. the safety timeout: 5 s boosted goes back (TIMEOUT), stays normal while the same load lasts, and the
 *    next load boosts again;
 * 7. the log: each of the first 40 said, later only those of 500 ms or more; a summary every 10; the
 *    count and the total time right.
 * 8. khdays_load_boost_since: a frame begun before, in or just after a boost had the GPU's clock down; one begun
 *    later, or with no boost ever, had not.
 *
 * The sabotage: -DKHDAYS_LOAD_BOOST_SABOTAGE boosts any scope at once -- check 3 must FAIL.
 *
 * Build and run (host cc):
 *   cc -std=c11 -O2 -Wall -Wextra -I port/host/switch -o build/load_boost_test tools/tests/load_boost_test.c \
 *      port/host/switch/load_boost.c && build/load_boost_test
 * The sabotage (must FAIL):
 *   cc -std=c11 -O2 -DKHDAYS_LOAD_BOOST_SABOTAGE -I port/host/switch -o build/load_boost_sabotage \
 *      tools/tests/load_boost_test.c port/host/switch/load_boost.c && build/load_boost_sabotage */

#include <stdio.h>
#include <string.h>

#include "load_boost.h"

static int failed;

#define CHECK(what, cond)                                                                                              \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            printf("FAIL %s: %s (line %d)\n", what, #cond, __LINE__);                                                  \
            ++failed;                                                                                                  \
        }                                                                                                              \
    } while (0)

/* A room_wait of `ms`, polled every 2 ms as models.cpp's loop does; returns the ONs seen. */
static int room_wait(KhdaysLoadBoost *b, uint64_t *now, uint64_t ms, int *off_late)
{
    int ons = 0;
    const uint64_t began = *now;
    khdays_load_boost_enter(b, *now, "room_wait");
    for (; *now - began < ms; *now += 2) {
        ons += khdays_load_boost_step(b, *now, 0.0) == KHDAYS_LOAD_BOOST_ON;
    }
    khdays_load_boost_leave(b);
    const int r = khdays_load_boost_step(b, *now, 0.0);
    if (off_late != NULL) {
        *off_late = b->boosted || (ons > 0 && r != KHDAYS_LOAD_BOOST_OFF);
    }
    return ons;
}

/* The game's thread busy `ms` without a wait, the window's thread polling every `poll` ms; then a wait. */
static int stall(KhdaysLoadBoost *b, uint64_t *now, uint64_t ms, uint64_t poll, int *timeouts, int *off)
{
    int ons = 0;
    for (uint64_t t = 0; t < ms; t += poll, *now += poll) {
        const int r = khdays_load_boost_step(b, *now, (double)t);
        ons += r == KHDAYS_LOAD_BOOST_ON;
        if (timeouts != NULL) {
            *timeouts += r == KHDAYS_LOAD_BOOST_TIMEOUT;
        }
    }
    const int r = khdays_load_boost_step(b, *now, 0.0);
    if (off != NULL) {
        *off = r == KHDAYS_LOAD_BOOST_OFF;
    }
    return ons;
}

int main(void)
{
    KhdaysLoadBoost b;
    uint64_t now = 1000;
    int off, late, timeouts;

    /* 1 */
    khdays_load_boost_init(&b, 0);
    CHECK("1 off: room_wait", room_wait(&b, &now, 1500, NULL) == 0);
    CHECK("1 off: stall", stall(&b, &now, 1224, 100, NULL, NULL) == 0);
    CHECK("1 off: never boosted", !b.boosted && b.count == 0);

    /* 2 */
    khdays_load_boost_init(&b, 1);
    {
        int ons = 0;
        for (int frame = 0; frame < 20000; ++frame) {
            const uint64_t busy = 20 + (uint64_t)(frame * 37 % 111); /* 20..130 ms */
            ons += stall(&b, &now, busy, frame % 2 ? 5 : 100, NULL, NULL);
            now += 3; /* the wait */
        }
        CHECK("2 play never boosts", ons == 0 && b.count == 0);
    }

    /* 3 */
    khdays_load_boost_init(&b, 1);
    CHECK("3 room ready in 3 ms", room_wait(&b, &now, 3, NULL) == 0);
    CHECK("3 room ready in 14 ms", room_wait(&b, &now, 14, NULL) == 0);
    CHECK("3 short waits counted none", b.count == 0);
    {
        const uint64_t began = now;
        int ons = room_wait(&b, &now, 1500, &late);
        CHECK("3 long room_wait boosts once", ons == 1);
        CHECK("3 back the moment it ends", !late && !b.boosted);
        CHECK("3 boosted ~the wait less 16 ms", b.count == 1 && b.last_ms + 16 >= now - began - 2 &&
                                                    b.last_ms <= now - began - 16);
        CHECK("3 reason", strcmp(b.reason, "room_wait") == 0);
    }

    /* 4 */
    khdays_load_boost_init(&b, 1);
    CHECK("4 stall boosts once", stall(&b, &now, 1224, 100, NULL, &off) == 1);
    CHECK("4 back at its wait", off && !b.boosted && b.count == 1);
    CHECK("4 reason", strcmp(b.reason, "game_stall") == 0);
    CHECK("4 time ~1024 ms", b.last_ms >= 1000 && b.last_ms <= 1100);
    CHECK("4 199 ms stall none", stall(&b, &now, 199, 1, NULL, NULL) == 0 && b.count == 1);

    /* 5 */
    khdays_load_boost_init(&b, 1);
    khdays_load_boost_enter(&b, now, "room_wait");
    now += 20;
    CHECK("5 on", khdays_load_boost_step(&b, now, 0.0) == KHDAYS_LOAD_BOOST_ON);
    khdays_load_boost_enter(&b, now, "inner");
    now += 20;
    khdays_load_boost_leave(&b);
    CHECK("5 inner end keeps it", khdays_load_boost_step(&b, now, 0.0) == KHDAYS_LOAD_BOOST_KEEP && b.boosted);
    khdays_load_boost_leave(&b);
    CHECK("5 outer end ends it", khdays_load_boost_step(&b, now, 0.0) == KHDAYS_LOAD_BOOST_OFF);
    khdays_load_boost_leave(&b); /* an extra leave is harmless */
    CHECK("5 depth never negative", b.depth == 0);

    /* 6 */
    khdays_load_boost_init(&b, 1);
    timeouts = 0;
    CHECK("6 a 12 s load boosts once", stall(&b, &now, 12000, 50, &timeouts, &off) == 1);
    CHECK("6 it timed out once and stayed normal", timeouts == 1 && !off && !b.boosted);
    CHECK("6 boosted no more than the limit", b.count == 1 && b.last_ms >= KHDAYS_LOAD_BOOST_LIMIT_MS &&
                                                  b.last_ms < KHDAYS_LOAD_BOOST_LIMIT_MS + 50);
    {
        /* a room_wait inside the same latch's load: still normal until no signal asks */
        khdays_load_boost_enter(&b, now, "room_wait");
        now += 6000;
        CHECK("6 a scope alone re-arms (the stall ended)", khdays_load_boost_step(&b, now, 0.0) == KHDAYS_LOAD_BOOST_ON);
        now += 5000;
        CHECK("6 the scope times out", khdays_load_boost_step(&b, now, 0.0) == KHDAYS_LOAD_BOOST_TIMEOUT);
        now += 1000;
        CHECK("6 latched while the scope lasts", khdays_load_boost_step(&b, now, 300.0) == KHDAYS_LOAD_BOOST_KEEP &&
                                                     !b.boosted);
        khdays_load_boost_leave(&b);
    }
    CHECK("6 the next load boosts again", stall(&b, &now, 400, 100, NULL, &off) == 1 && off);

    /* 7 */
    khdays_load_boost_init(&b, 1);
    {
        int said_on = 0, said_off = 0, summaries = 0;
        uint64_t total = 0;
        for (int i = 0; i < 100; ++i) {
            const uint64_t ms = i % 7 == 0 ? 600 : 300;
            khdays_load_boost_enter(&b, now, "room_wait");
            now += KHDAYS_LOAD_BOOST_SCOPE_MS;
            if (khdays_load_boost_step(&b, now, 0.0) == KHDAYS_LOAD_BOOST_ON) {
                said_on += i < 40; /* the switch_sys.c order: asked right after ON, count not yet bumped */
                CHECK("7 say_on as counted", khdays_load_boost_say_on(&b) == (i < 40));
            }
            now += ms;
            khdays_load_boost_leave(&b);
            CHECK("7 off", khdays_load_boost_step(&b, now, 0.0) == KHDAYS_LOAD_BOOST_OFF);
            total += ms;
            said_off += khdays_load_boost_say_off(&b, b.last_ms);
            summaries += khdays_load_boost_say_summary(&b);
        }
        int long_after = 0;
        for (int i = 40; i < 100; ++i) {
            long_after += i % 7 == 0;
        }
        CHECK("7 first 40 said", said_on == 40);
        CHECK("7 off lines: 40 + the long ones", said_off == 40 + long_after);
        CHECK("7 a summary every 10", summaries == 10);
        CHECK("7 count and total", b.count == 100 && b.total_ms == total);
    }

    /* 8 */
    khdays_load_boost_init(&b, 1);
    CHECK("8 no boost yet", !khdays_load_boost_since(&b, 0));
    khdays_load_boost_enter(&b, now, "fade_textures");
    CHECK("8 a scope alone is no boost", !khdays_load_boost_since(&b, now));
    now += 20;
    khdays_load_boost_step(&b, now, 0.0);
    CHECK("8 boosted now", b.boosted && khdays_load_boost_since(&b, now));
    now += 126;
    khdays_load_boost_leave(&b);
    khdays_load_boost_step(&b, now, 0.0);
    CHECK("8 begun before it, read after", !b.boosted && khdays_load_boost_since(&b, now - 150));
    CHECK("8 begun as the clock comes back", khdays_load_boost_since(&b, now + KHDAYS_LOAD_BOOST_CLOCK_MS));
    CHECK("8 begun later", !khdays_load_boost_since(&b, now + KHDAYS_LOAD_BOOST_CLOCK_MS + 1));

    if (failed) {
        printf("load_boost_test: %d FAILED\n", failed);
        return 1;
    }
    printf("load_boost_test: all passed\n");
    return 0;
}
