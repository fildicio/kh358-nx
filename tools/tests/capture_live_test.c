/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#include "../../port/runtime/display/capture_live.h"
#include <stdio.h>
#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); return 1; } } while (0)
enum { LAYERS = 0x00010f18, SHOWN_D = 0x000e0f18 };
#define TAKE 0xc0330010u
int main(void)
{
    KhdaysCaptureLive s = {{0}, 0};
    uint32_t t = 100;
    /* the scene of 21 Dec: its layers captured into D, then D shown and captured into every other VBlank */
    CHECK(!khdays_capture_live_step(&s, t, LAYERS, TAKE, 0) && !khdays_capture_live_skip(&s, 0, LAYERS, TAKE));
    khdays_capture_live_written(&s, 3);
    for (int i = 0; i < 200; ++i) {
        const uint32_t cnt = i & 1 ? TAKE : 0u;
        const int live = khdays_capture_live_step(&s, ++t, SHOWN_D, cnt, 1);
        CHECK(live && khdays_capture_live_skip(&s, live, SHOWN_D, cnt) == (i & 1));
    }
    for (int i = 0; i < 100; ++i) CHECK(khdays_capture_live_step(&s, ++t, SHOWN_D, 0, 1)); /* held: the bank is old */
    CHECK(!khdays_capture_live_step(&s, ++t, LAYERS, 0, 1));
    CHECK(!khdays_capture_live_step(&s, t += 20, SHOWN_D, 0, 0)); /* a picture loaded into the bank is shown */
    CHECK(!khdays_capture_live_step(&s, ++t, SHOWN_D, 0, 1));
    /* one capture, then held: the bank, once the capture is not lately */
    CHECK(!khdays_capture_live_step(&s, ++t, LAYERS, TAKE, 1));
    khdays_capture_live_written(&s, 3);
    CHECK(khdays_capture_live_step(&s, ++t, SHOWN_D, 0, 1) && !khdays_capture_live_step(&s, t + 30, SHOWN_D, 0, 1));
    /* the 3D alone, a part of the screen, the bank copied: not engine A's picture; another bank shown; 3D off */
    CHECK(!khdays_capture_live_whole(TAKE | 1u << 24) && !khdays_capture_live_whole(TAKE & ~(1u << 20)));
    CHECK(!khdays_capture_live_whole(0xa0331000u) && !khdays_capture_live_whole(TAKE & 0x7fffffffu));
    CHECK(!khdays_capture_live_skip(&s, 1, SHOWN_D, 0xc0320010u) && khdays_capture_live_bank(SHOWN_D & ~8u) < 0);
    puts("ok");
    return 0;
}
