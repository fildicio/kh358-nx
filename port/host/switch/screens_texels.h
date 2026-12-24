/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#ifndef KHDAYS_SCREENS_TEXELS_H
#define KHDAYS_SCREENS_TEXELS_H
/* screens_deko3d.cpp's textures are all RGBA8. A picture handed over as SDL's ARGB8888 or XRGB8888 (32-bit words
 * 0xAARRGGBB: the DS screens as compose_cpu.c writes them) has red and blue the other way round in memory, and
 * XRGB's top byte says nothing: opaque. tools/tests/screens_texels_test.c. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { KHDAYS_TEXELS_RGBA, KHDAYS_TEXELS_ARGB, KHDAYS_TEXELS_XRGB };

static inline void khdays_texels_rgba(uint8_t *out, const uint8_t *in, int w, int h, int pitch, int kind)
{
    for (int y = 0; y < h; ++y) {
        const uint8_t *row = in + (size_t)y * (size_t)pitch;
        uint8_t *to = out + (size_t)y * (size_t)w * 4u;
#ifndef TEXELS_SABOTAGE
        if (kind != KHDAYS_TEXELS_RGBA) {
            for (int x = 0; x < w; ++x) {
                to[x * 4 + 0] = row[x * 4 + 2];
                to[x * 4 + 1] = row[x * 4 + 1];
                to[x * 4 + 2] = row[x * 4 + 0];
                to[x * 4 + 3] = kind == KHDAYS_TEXELS_XRGB ? 255u : row[x * 4 + 3];
            }
            continue;
        }
#endif
        memcpy(to, row, (size_t)w * 4u);
    }
}
#endif
