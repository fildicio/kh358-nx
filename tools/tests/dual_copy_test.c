/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* dual_copy.h: which captures of the 3D on both screens are left out, drawn beside the game or drawn at once, against
 * a model of the banks: whenever a picture may read the upper screen's copy, it holds the latest. */
#include "../../port/runtime/display/dual_copy.h"

#include <stdio.h>

#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); return 1; } } while (0)
enum { LAYERS = 0x00010118, UP = (int)0xc0330010, LOW = (int)0xc0320010 };

static KhdaysDualCopy usual(void)
{
    const KhdaysDualCopy d = {1, 1, 1, 1, 1, 1, 1, 8, LAYERS, (uint32_t)UP};
    return d;
}

static int decisions(void)
{
    KhdaysDualCopy d = usual();
    CHECK(khdays_dual_decide(&d) == KHDAYS_DUAL_SKIP);
    d.one_screen = 0; /* screens = two: the copy is on the display */
    CHECK(khdays_dual_decide(&d) == KHDAYS_DUAL_DIRECT);
    d = usual(), d.told_both = 0;
    CHECK(khdays_dual_decide(&d) == KHDAYS_DUAL_DIRECT);
    d = usual(), d.still_both = 0;
    CHECK(khdays_dual_decide(&d) == KHDAYS_DUAL_DIRECT);
    d = usual(), d.skip_on = 0;
    CHECK(khdays_dual_decide(&d) == KHDAYS_DUAL_DIRECT);
    d = usual(), d.soft = 0;
    CHECK(khdays_dual_decide(&d) == KHDAYS_DUAL_DIRECT);
    d = usual(), d.swaps = 1; /* an ordinary screen blend's first capture: the same word, no swaps */
    CHECK(khdays_dual_decide(&d) == KHDAYS_DUAL_DIRECT);
    d = usual(), d.dispcnt = 0x000e0f18; /* the bank shown */
    CHECK(khdays_dual_decide(&d) == KHDAYS_DUAL_DIRECT);
    d = usual(), d.cnt = 0xc0330b05u; /* a blend with the bank */
    CHECK(khdays_dual_decide(&d) == KHDAYS_DUAL_DIRECT);
    d.upper = 0;
    CHECK(khdays_dual_decide(&d) == KHDAYS_DUAL_DIRECT);
    d = usual(), d.upper = 0, d.cnt = (uint32_t)LOW;
    CHECK(khdays_dual_decide(&d) == KHDAYS_DUAL_THREAD);
    d.thread_on = 0;
    CHECK(khdays_dual_decide(&d) == KHDAYS_DUAL_DIRECT);
    d.thread_on = 1, d.told_both = d.still_both = d.one_screen = 0; /* the lower one is seen in any layout: still a copy */
    CHECK(khdays_dual_decide(&d) == KHDAYS_DUAL_THREAD);
    CHECK(khdays_dual_plain(0x81360010u) && khdays_dual_plain(0x80360010u)); /* the game's plain ones: 3D alone or whole */
    CHECK(!khdays_dual_plain(0xa0330000u) && !khdays_dual_plain((uint32_t)UP & ~(1u << 20)));

    /* the copy owed */
    d = usual(), d.cnt = 0;
    CHECK(!khdays_dual_settle(&d, (uint32_t)UP));
    d.cnt = (uint32_t)UP;
    CHECK(!khdays_dual_settle(&d, (uint32_t)UP)); /* the next one over it */
    d.cnt = (uint32_t)LOW;
    CHECK(!khdays_dual_settle(&d, (uint32_t)UP));
    d.cnt = ((uint32_t)UP & ~(3u << 20)) | 1u << 20; /* a strip of it */
    CHECK(khdays_dual_settle(&d, (uint32_t)UP));
    d.cnt = (uint32_t)UP | 1u << 18; /* at another place in it */
    CHECK(khdays_dual_settle(&d, (uint32_t)UP));
    d.cnt = 0xc0320808u, d.dispcnt = LAYERS | 3u << 18; /* blended into the lower one */
    CHECK(khdays_dual_settle(&d, (uint32_t)UP));
    d.cnt = 0, d.dispcnt = 0x000e0f18;
    CHECK(khdays_dual_settle(&d, (uint32_t)UP));
    d.dispcnt = 0x00020f18; /* bank A shown */
    CHECK(!khdays_dual_settle(&d, (uint32_t)UP));
    for (int i = 0; i < 4; ++i) {
        d = usual(), d.cnt = 0;
        *(i == 0 ? &d.told_both : i == 1 ? &d.still_both : &d.one_screen) = 0;
        d.swaps = i == 3 ? 1 : 8, d.one_screen = i == 3 ? 1 : d.one_screen;
        CHECK(khdays_dual_settle(&d, (uint32_t)UP));
    }
    return 0;
}

/* Random plays: engine B shows the upper copy at the lower turns. When the picture is not the memories' one (so it
 * shows it), the bank must be the latest upper capture. */
static uint32_t word = 12345;
static uint32_t roll(uint32_t n)
{
    word ^= word << 13, word ^= word >> 17, word ^= word << 5;
    return word % n;
}

static int plays(void)
{
    uint32_t bank = 0, latest = 0, owed = 0, skipped = 0, drawn = 0;
    int stale = 0, pause = 0, told = 0, two = 0, swaps = 0, upper = 0;
    for (uint32_t t = 1; t < 400000; ++t) {
        const int swap = roll(1000) < 900u;
        KhdaysDualCopy d = usual();
        static int history[8];
        history[t & 7] = swap;
        swaps = 0;
        for (int i = 0; i < 8; ++i) swaps += history[i];
        upper ^= swap;
        if (roll(300) == 0) pause ^= 1;
        if (roll(5000) == 0) two ^= 1;
        d.one_screen = !two, d.swaps = (uint32_t)swaps, d.upper = upper;
        d.told_both = told, d.still_both = !pause && swaps >= 2;
        d.cnt = upper ? (uint32_t)UP : (uint32_t)LOW;
        if (stale && khdays_dual_settle(&d, (uint32_t)UP)) {
            bank = owed, stale = 0;
        }
        /* this VBlank's picture: the window's layout is the memories' only while the inputs give it */
        if (!upper && (two || !told || pause || swaps < 2)) {
            CHECK(bank == latest);
        }
        if (upper) {
            latest = t;
            if (khdays_dual_decide(&d) == KHDAYS_DUAL_SKIP) {
                owed = t, stale = 1, ++skipped;
            } else {
                bank = t, stale = 0, ++drawn;
            }
        }
        told = d.still_both;
    }
    CHECK(skipped > 20000 && drawn > 1000);
    return 0;
}

static int lower(void)
{
    KhdaysDualLower s = {0};
    const uint32_t c = (uint32_t)LOW;
    CHECK(khdays_dual_lower_step(&s, 100, 6, KHDAYS_COPY_IDLE, c, 0, 0) == KHDAYS_LOWER_DIRECT && s.sequence == 1);
    CHECK(khdays_dual_lower_step(&s, 104, 6, KHDAYS_COPY_IDLE, c, 0, 0) == 0);
    CHECK(khdays_dual_lower_step(&s, 108, 6, KHDAYS_COPY_IDLE, c, 0, 0) == KHDAYS_LOWER_START);
    CHECK(khdays_dual_lower_step(&s, 116, 6, KHDAYS_COPY_BUSY, c, 0, 0) == 0); /* due, but one at a time */
    CHECK(khdays_dual_lower_step(&s, 120, 6, KHDAYS_COPY_DONE, c, c & 0x7fffffffu, 1) ==
          (KHDAYS_LOWER_DELIVER | KHDAYS_LOWER_START));
    CHECK(khdays_dual_lower_step(&s, 124, 6, KHDAYS_COPY_DONE, c, c, 1) == KHDAYS_LOWER_DELIVER);
    CHECK(khdays_dual_lower_step(&s, 128, 6, KHDAYS_COPY_DONE, c, c ^ (1u << 16), 1) ==
          (KHDAYS_LOWER_DROP | KHDAYS_LOWER_START)); /* another bank's */
    /* a new sequence: drawn at once; the old one's copy never written */
    CHECK(khdays_dual_lower_step(&s, 400, 6, KHDAYS_COPY_BUSY, c, 0, 0) == KHDAYS_LOWER_DIRECT && s.sequence == 2);
    CHECK(khdays_dual_lower_step(&s, 402, 6, KHDAYS_COPY_DONE, c, c, 1) == KHDAYS_LOWER_DROP);
    CHECK(khdays_dual_lower_step(&s, 500, 6, KHDAYS_COPY_DONE, c, c, 2) == (KHDAYS_LOWER_DIRECT | KHDAYS_LOWER_DROP));
    CHECK(khdays_dual_lower_step(&s, 501, 0, KHDAYS_COPY_IDLE, c, 0, 0) == KHDAYS_LOWER_START); /* every one */
    return 0;
}

int main(void)
{
    if (decisions() || plays() || lower()) {
        return 1;
    }
    puts("ok");
    return 0;
}
