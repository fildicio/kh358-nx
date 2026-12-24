/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hw_compress: the flag chooser (port/host/switch/hw_compress.h). Build with -DHWC_SABOTAGE=1: it must FAIL. */
#include <stdio.h>
#include "../../port/host/switch/hw_compress.h"

#define BASE 0x3u
#define COMP 0x100u

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)

int main(void)
{
    for (int mode = 0; mode <= 2; ++mode) {
        CHECK(khdays_hwc_flags(BASE, COMP, mode, HWC_DEPTH) == (mode ? (BASE | COMP) : BASE));
        CHECK(khdays_hwc_flags(BASE, COMP, mode, HWC_RENDER_SAMPLED) == (mode ? (BASE | COMP) : BASE));
        CHECK(khdays_hwc_flags(BASE, COMP, mode, HWC_LOADSTORE) == BASE); /* never compressed */
    }
    puts(fails ? "hw_compress_test: FAIL" : "hw_compress_test: ok");
    return fails != 0;
}
