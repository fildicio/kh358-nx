/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The shop's list and the camp's DS screens in their own colours (24 Dec: red and blue were swapped on the Switch). */
#include "../../port/host/switch/screens_texels.h"
#include <stdio.h>
int main(void)
{
    /* one of the shop's browns, twice a row, with a wider pitch than the picture */
    const uint32_t px[2][3] = {{0x00a56b10u, 0x80ff0102u, 0xdeadbeefu}, {0x00102030u, 0xff000000u, 0xdeadbeefu}};
    uint8_t out[2 * 2 * 4];
    const uint8_t xrgb[16] = {0xa5, 0x6b, 0x10, 255, 0xff, 1, 2, 255, 0x10, 0x20, 0x30, 255, 0, 0, 0, 255};
    const uint8_t argb[16] = {0xa5, 0x6b, 0x10, 0, 0xff, 1, 2, 0x80, 0x10, 0x20, 0x30, 0, 0, 0, 0, 255};
    int bad = 0;
    khdays_texels_rgba(out, (const uint8_t *)px, 2, 2, 12, KHDAYS_TEXELS_XRGB);
    bad |= memcmp(out, xrgb, 16) != 0;
    khdays_texels_rgba(out, (const uint8_t *)px, 2, 2, 12, KHDAYS_TEXELS_ARGB);
    bad |= memcmp(out, argb, 16) != 0;
    khdays_texels_rgba(out, xrgb, 2, 2, 8, KHDAYS_TEXELS_RGBA);
    bad |= memcmp(out, xrgb, 16) != 0;
    printf("screens_texels_test: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
