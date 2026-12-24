/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* kept_bytes.h: what a replacement keeps in memory (the 5-minute "mem: consumers2:" line). */
#include <stdio.h>
#include "../../port/runtime/mods/kept_bytes.h"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++bad; } } while (0)

int main(void)
{
    CHECK(khdays_replacement_bytes(0, 4, 0) == 0);
    CHECK(khdays_replacement_bytes(1024, 1024, 0) == 4u * 1024 * 1024);                        /* RGBA8 */
    CHECK(khdays_replacement_bytes(256, 256, KHDAYS_KEPT_INFO_SMALLER) ==
          4u * (256u * 256u + khdays_mips_words(256, 256)));                                   /* + its smaller copies */
    CHECK(khdays_replacement_bytes(256, 256, KHDAYS_KEPT_INFO_SMALLER) > 4u * 256 * 256);
    CHECK(khdays_replacement_bytes(1024, 1024, KHDAYS_KEPT_INFO_BC1) == 4u * khdays_bc_words(1024, 1024, 2)); /* BC1 */
    CHECK(khdays_replacement_bytes(1024, 1024, KHDAYS_KEPT_INFO_BC3) ==
          2u * khdays_replacement_bytes(1024, 1024, KHDAYS_KEPT_INFO_BC1));                    /* BC3 twice BC1 */
    CHECK(khdays_replacement_bytes(1024, 1024, KHDAYS_KEPT_INFO_BC1) < 4u * 1024 * 1024 / 4); /* blocks far under RGBA8 */
    if (bad) { return 1; }
    printf("kept_bytes_test: PASS\n");
    return 0;
}
