/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#include "wait_watch.h"
#include <stdio.h>
#include <string.h>
static int bad;
#define CHECK(x) do { if (!(x)) { printf("wait_watch_test: line %d: %s\n", __LINE__, #x); bad = 1; } } while (0)
int main(void)
{
    char t[300];
    khdays_ww_mark("early", 5, 5); /* outside a picture: nothing */
    CHECK(!khdays_ww_end(50, 50, t, sizeof t));
    khdays_ww_begin(1000, 100); /* a quick picture says nothing */
    khdays_ww_mark("a", 1005, 104);
    CHECK(!khdays_ww_end(1010, 108, t, sizeof t));
    khdays_ww_begin(2000, 200); /* one waiting step, one running, a step marked twice added up */
    khdays_ww_mark("a", 2003, 203);
    khdays_ww_mark("lock", 2043, 203.5);
    khdays_ww_mark("a", 2050, 210);
    CHECK(khdays_ww_end(2051, 211, t, sizeof t));
    CHECK(strcmp(t, "lock 40.0 ms (ran 0.5), a 10.0 ms (ran 9.5)") == 0);
    khdays_ww_begin(2100, 220); /* under a second later: held back */
    khdays_ww_mark("lock", 2140, 221);
    CHECK(!khdays_ww_end(2141, 222, t, sizeof t));
    khdays_ww_begin(4000, 300); /* what no mark covers is "rest" */
    CHECK(khdays_ww_end(4030, 301, t, sizeof t));
    CHECK(strcmp(t, "rest 30.0 ms (ran 1.0)") == 0);
    {
        static char names[40][8];
        khdays_ww_begin(6000, 0); /* more steps than room: their time kept */
        for (int i = 0; i < 40; ++i) {
            snprintf(names[i], sizeof names[i], "s%d", i);
            khdays_ww_mark(names[i], 6000 + (i + 1) * 3, 0);
        }
        CHECK(khdays_ww_end(6120, 0, t, sizeof t));
        CHECK(strncmp(t, "s31 27.0 ms", 11) == 0);
        khdays_ww_begin(8000, 0); /* a short room is never overrun */
        khdays_ww_mark("a long step's name", 8100, 1);
        memset(t, 'x', sizeof t);
        CHECK(khdays_ww_end(8100, 1, t, 10) && strlen(t) == 9 && t[10] == 'x');
    }
    if (!bad) printf("wait_watch_test: PASS\n");
    return bad;
}
