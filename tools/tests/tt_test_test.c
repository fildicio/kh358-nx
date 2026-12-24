/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* tt_test.c on made-up play: the counts, the cause of each freeze, the loads left out, the turns. */
#include "../../port/host/switch/tt_test.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static char all[1 << 18];
static void say(const char *l) { strcat(all, l); strcat(all, "\n"); }
int main(void)
{
    KhdaysTtFrame f;
    double at = 100.0;
    int sides[2] = {0, 0};
    memset(&f, 0, sizeof(f));
    khdays_tt_reset();
    f.at = at; khdays_tt_frame(&f, say); /* not in the town: nothing */
    assert(khdays_tt_lean(at, 1) == 1 && khdays_tt_lean(at, 0) == 0);
    khdays_tt_room("mi/wd/wd_tt#4/mdl/tt_03");
    for (int i = 0; i < 1000; ++i) { /* 33.3 ms a picture, each second one of 100 a repeat; one slow submit, one late game, one load */
        double gap = 0.0333;
        khdays_tt_seen(at);
        memset(&f, 0, sizeof(f));
        f.at = at; f.number = (unsigned)i; f.cost = 10; f.busy = 8; f.part[4] = 5; f.signature = i % 100 == 1 ? (unsigned)i - 1u : (unsigned)i;
        if (i == 200) { f.part[4] = 60; f.cost = 66; gap = 0.070; }
        if (i == 300) gap = 0.090;
        if (i == 400) gap = 2.0;
        khdays_tt_seen(at); khdays_tt_frame(&f, say);
        khdays_tt_gpu(1, 12, 3);
        { const int s = khdays_tt_lean(at, 1); ++sides[s]; khdays_tt_draws(s, s ? 10 : 12); }
        at += gap;
    }
    fputs(all, stdout);
    assert(sides[0] >= 490 && sides[1] >= 490);
    assert(strstr(all, "freeze 70 ms after picture 200 in tt_03: 3D submit 60.0 ms") != NULL);
    assert(strstr(all, "freeze 90 ms after picture 300 in tt_03: waiting for the game 80.0 ms") != NULL);
    assert(strstr(all, "2 freezes (worst 90 ms), 1 loads: 3D submit 1 (70 ms each) waiting for the game 1 (90 ms each)") != NULL);
    assert(strstr(all, "29.7 new pictures a second (+0.3 repeats)") != NULL);
    assert(strstr(all, "new pixel shaders 10.00 ms") != NULL && strstr(all, "old ones 12.00 ms") != NULL);
    assert(strstr(all, "freeze 2000") == NULL);
    puts("tt_test_test: PASS");
    return 0;
}
