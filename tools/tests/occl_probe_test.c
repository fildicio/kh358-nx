/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* occl_probe proved on the host (port/host/switch/occl_probe.c, the file the Switch builds):
 * 1. the sampler: off never samples; on samples exactly every OCCL_PERIOD-th frame, the first not;
 * 2. the collect: zero-sample draws counted with their triangles and corners, unwritten reports not counted as
 *    zero, the span from the two stamps; 3. the line.
 * Build: cc -std=c11 -Wall -Wextra -I port/host/switch -o build/occl_probe_test tools/tests/occl_probe_test.c \
 *    port/host/switch/occl_probe.c && build/occl_probe_test
 * Sabotage (must FAIL): add -DKHDAYS_OCCL_SABOTAGE (the sampler is off by one). */
#include <stdio.h>
#include <string.h>
#include "occl_probe.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)

int main(void)
{
    OcclSampler s = {0};
    int hits = 0, first = -1;
    for (int f = 1; f <= 900; ++f) {
        if (khdays_occl_sampler_frame(&s, 0)) CHECK(0);
    }
    CHECK(s.frames == 0);
    for (int f = 1; f <= 900; ++f) {
        if (khdays_occl_sampler_frame(&s, 1)) { ++hits; if (first < 0) first = f; }
    }
    CHECK(hits == 3);
    CHECK(first == 300);

    {
        uint64_t rep[2 * OCCL_SLOTS];
        OcclQuery q[4] = {{10, 30}, {20, 60}, {5, 15}, {1, 3}};
        OcclResult r;
        char line[512];
        for (size_t i = 0; i < 2 * OCCL_SLOTS; ++i) rep[i] = OCCL_REPORT_UNWRITTEN;
        rep[2 * OCCL_AT_START + 1] = 1000;
        rep[2 * OCCL_AT_END + 1] = 1000 + 614400 * 13 / 2; /* 6.5 ms */
        rep[2 * OCCL_AT_QUERY(0)] = 500;
        rep[2 * OCCL_AT_QUERY(1)] = 0;
        rep[2 * OCCL_AT_QUERY(2)] = 0;
        /* query 3 never written */
        khdays_occl_collect(rep, q, 4, 7, &r);
        CHECK(r.draws == 3 && r.zero == 2 && r.unread == 1 && r.unqueried == 7);
        CHECK(r.tris == 35 && r.tris_zero == 25 && r.verts == 105 && r.verts_zero == 75);
        CHECK(r.samples == 500);
        CHECK(r.gpu3d_ms > 6.49 && r.gpu3d_ms < 6.51);
        khdays_occl_format(&r, 300, line, sizeof(line));
        CHECK(strstr(line, "0 samples 2 (66.7%)") != NULL);
        CHECK(strstr(line, "hidden 75 (71.4%)") != NULL);
        rep[2 * OCCL_AT_END + 1] = OCCL_REPORT_UNWRITTEN;
        khdays_occl_collect(rep, q, 4, 0, &r);
        CHECK(r.gpu3d_ms == 0.0);
        puts(line);
    }
    puts(fails ? "FAILED" : "PASS");
    return fails != 0;
}
