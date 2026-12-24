/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_hw_tex: hd_image_heat.h -- a blinking character keeps its image, a picture changing all the time does not, and
 * one that calms down gets it back.
 *   cc -std=c11 -Wall -Wextra -Werror -O2 -o build/heat tools/tests/hd_image_heat_test.c && build/heat    # PASS
 *   ... -DHEAT_SABOTAGE (the old rule: three changes, then never again) must print FAIL, exit 1 */
#include "../../port/host/switch/hd_image_heat.h"
#include <stdio.h>

static int old_changes;
static int ask(HdImageHeat *h, uint32_t frames, int changed)
{
#ifdef HEAT_SABOTAGE
    (void)h; (void)frames;
    old_changes += changed;
    return old_changes < 3;
#else
    (void)old_changes;
    return hd_image_heat(h, frames, changed);
#endif
}

int main(void)
{
    int bad = 0, soft = 0;
    HdImageHeat h = {0, 0};
    /* a blink: 4 changes in 8 frames, every 60 frames, ten minutes; talking: a change in 8 frames */
    for (int f = 0; f < 18000; ++f) soft += !ask(&h, 1, f % 60 < 8 && f % 2 == 0);
    if (soft) { printf("FAIL: a blinking face in software %d frames\n", soft); bad = 1; }
    soft = 0;
    for (int f = 0; f < 3000; ++f) soft += !ask(&h, 1, f % 8 == 0);
    if (soft) { printf("FAIL: a talking face in software %d frames\n", soft); bad = 1; }
    /* changing every frame: in software after a few, and it stays there */
    soft = 0;
    for (int f = 0; f < 300; ++f) soft += !ask(&h, 1, 1);
    if (soft < 280) { printf("FAIL: an animated picture in software only %d of 300 frames\n", soft); bad = 1; }
    /* calm again: its image back within two seconds, or at once after a long time unseen */
    for (int f = 0; f < 60; ++f) soft = !ask(&h, 1, 0);
    if (soft) { printf("FAIL: a calm picture still in software\n"); bad = 1; }
    for (int f = 0; f < 300; ++f) ask(&h, 1, 1);
    if (!ask(&h, 70000, 0)) { printf("FAIL: a picture unseen for long still in software\n"); bad = 1; }
    printf(bad ? "hd_image_heat_test: FAIL\n" : "hd_image_heat_test: PASS\n");
    return bad;
}
