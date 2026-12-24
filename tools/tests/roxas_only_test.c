/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* mem_roxas_only's decision (port/host/switch/roxas_only.h): in the memories (mem_onescreen engaged,
 * engine A alternating) Sora's VBlanks are never captured, never more than max_run in a row, and
 * Roxas's are dropped only when late; anywhere else frame_skip's answer stands byte for byte.
 * Game state is never touched (the decision is the only thing here). tools/tests/roxas_only_test.sh
 * builds it plain (must PASS) and with -DROXAS_ONLY_SABOTAGE_ROXAS / _NOCAP / _LOOSE
 * (each must FAIL). */
#include <stdio.h>

#include "roxas_only.h"

static int failures;
#define CHECK(c)                                                                                  \
    do {                                                                                          \
        if (!(c)) {                                                                               \
            if (failures < 20) fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);       \
            ++failures;                                                                           \
        }                                                                                         \
    } while (0)

static void test_unchanged_elsewhere(void)
{
    /* lever off, not engaged, or engine A not alternating: frame_skip's answer, every combination */
    for (int lever = 0; lever <= 1; ++lever)
        for (int engaged = 0; engaged <= 1; ++engaged)
            for (int alt = 0; alt <= 5; alt += 5) { /* 0 and 5 swaps: below the entry rate */
                if (lever && engaged && alt) continue;
                for (int roxas = 0; roxas <= 1; ++roxas)
                    for (int fs = 0; fs <= 1; ++fs)
                        for (int late = 0; late <= 1; ++late) {
                            KhdaysRoxasOnly s = {0, 0, 0, 0};
                            CHECK(khdays_roxas_only_step(&s, lever, engaged, alt, roxas, fs, late, 4) == fs);
                            CHECK(s.engaged == 0 && s.sora_dropped == 0 && s.roxas_kept == 0);
                        }
            }
}

static void test_roxas_never_dropped_for_load(void)
{
    KhdaysRoxasOnly s = {0, 0, 0, 0};
    CHECK(khdays_roxas_only_step(&s, 1, 1, 8, 1, 1, 0, 4) == 0); /* frame_skip would drop, kept */
    CHECK(s.roxas_kept == 1 && s.engaged == 1);
    CHECK(khdays_roxas_only_step(&s, 1, 1, 8, 1, 0, 0, 4) == 0);
    CHECK(s.roxas_kept == 1);
    CHECK(khdays_roxas_only_step(&s, 1, 1, 8, 1, 1, 1, 4) == 1); /* a late step still merges */
}

static void test_sora_never_captured_and_cap(void)
{
    KhdaysRoxasOnly s = {0, 0, 0, 0};
    /* the real alternation: Sora, Roxas, Sora, Roxas ... frame_skip never wanting a drop */
    int sora_taken = 0, roxas_taken = 0;
    for (int i = 0; i < 100; ++i) {
        const int roxas = i & 1;
        const int drop = khdays_roxas_only_step(&s, 1, 1, 8, roxas, 0, 0, 4);
        if (!drop) { if (roxas) ++roxas_taken; else ++sora_taken; }
    }
    CHECK(sora_taken == 0 && roxas_taken == 50 && s.sora_dropped == 50);
    /* a stuck engine A on the lower screen: a picture is taken after max_run drops, so the window still
     * gets packages (the situation disengages on them) */
    {
        KhdaysRoxasOnly t = {0, 0, 0, 0};
        int taken = 0, longest = 0, run = 0;
        for (int i = 0; i < 100; ++i) {
            if (khdays_roxas_only_step(&t, 1, 1, 8, 0, 0, 0, 4)) {
                if (++run > longest) longest = run;
            } else {
                ++taken;
                run = 0;
            }
        }
        CHECK(longest == 4 && taken == 20);
    }
}

static void test_ordinary_cutscene_not_engaged(void)
{
    /* Axel + Roxas on a beach: engine A swaps now and then (2 of 8), the situation may say field-3d-both
     * and mem_onescreen engage -- the lever must not drop a single picture */
    KhdaysRoxasOnly s = {0, 0, 0, 0};
    for (int i = 0; i < 100; ++i) {
        CHECK(khdays_roxas_only_step(&s, 1, 1, 2, i & 1, 0, 0, 4) == 0);
        CHECK(khdays_roxas_only_step(&s, 1, 1, 5, i & 1, 0, 0, 4) == 0); /* still below the entry rate */
    }
    CHECK(s.engaged == 0 && s.sora_dropped == 0);
    /* the flashback: near-every-VBlank swaps engage; a skipped swap or two keep it; a rare one drops it */
    CHECK(khdays_roxas_only_step(&s, 1, 1, 7, 0, 0, 0, 4) == 1 && s.engaged == 1);
    CHECK(khdays_roxas_only_step(&s, 1, 1, 3, 0, 0, 0, 4) == 1 && s.engaged == 1);
    CHECK(khdays_roxas_only_step(&s, 1, 1, 2, 0, 0, 0, 4) == 0 && s.engaged == 0);
}

int main(void)
{
    test_ordinary_cutscene_not_engaged();
    test_unchanged_elsewhere();
    test_roxas_never_dropped_for_load();
    test_sora_never_captured_and_cap();
    if (failures) {
        fprintf(stderr, "roxas_only_test: FAIL (%d)\n", failures);
        return 1;
    }
    printf("roxas_only_test: PASS\n");
    return 0;
}
