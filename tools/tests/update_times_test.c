/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* update_times.h: the time given to each update, waits left out, the three longest named. tools/tests/update_times_test.sh */
#include "../../port/runtime/core/update_times.h"
static int bad;
#define CHECK(c) do { if (!(c)) { printf("update_times_test:%d failed: %s\n", __LINE__, #c); ++bad; } } while (0)
int main(void)
{
    static KhdaysUpdateTimes t;
    char line[176], small[24];
    khdays_update_times_ended(&t, 0x1010, 5); /* before any pass: nothing */
    CHECK(t.n == 0 && t.total == 0);
    khdays_update_times_begin(&t, 100);
    khdays_update_times_ended(&t, 0x1010, 110);  /* 10 */
    khdays_update_times_wait(&t, 115);           /* 0x1020: 5, a wait of 1000, 7 more */
    khdays_update_times_resume(&t, 1115);
    khdays_update_times_ended(&t, 0x1020, 1122); /* 12 */
    khdays_update_times_ended(&t, 0x1010, 1125); /* 3 more */
    khdays_update_times_ended(&t, 0x1030, 1126); /* 1: under the least */
    CHECK(t.total == 26);
    khdays_update_times_wait(&t, 1200); /* what follows the pass is nobody's */
    khdays_update_times_resume(&t, 1300);
    khdays_update_times_take(&t, line, sizeof(line), 1000, 2, 0x1000);
    CHECK(strcmp(line, "26.0 in all, @10 13.0, @20 12.0") == 0);
    khdays_update_times_begin(&t, 1400);
    khdays_update_times_ended(&t, 0x1040, 1404);
    CHECK(t.total == 4 && t.n == 1);
    for (int i = 0; i < 100; ++i) { /* more updates than it holds: still in the total */
        khdays_update_times_ended(&t, 0x2000 + (uintptr_t)i, 1405 + (uint64_t)i);
    }
    CHECK(t.n == KHDAYS_UPDATE_TIMES && t.total == 104);
    khdays_update_times_take(&t, small, sizeof(small), 1000, 1, 0);
    CHECK(strlen(small) < sizeof(small));
    khdays_update_times_take(&t, NULL, 0, 1000, 1, 0);
    CHECK(t.n == 0 && t.total == 0);
    printf("update_times_test: %s\n", bad ? "FAILED" : "PASS");
    return bad != 0;
}
