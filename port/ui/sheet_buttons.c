/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* A mod's HUD sheet with another console's buttons baked in (sheet_buttons.h): the "HUD" mod's battle sheet
 * draws the shortcuts' A/B/X/Y as PlayStation discs (circle, square, triangle, cross). Each known disc's
 * coloured symbol is repainted in the disc's own colour and the icon of the input the player has for that
 * DS button (button_icons.c: on the Switch its A/B/X/Y) is drawn on it. A box whose symbol is not there (a
 * different sheet under the same name) is left as it is. */
#include "sheet_buttons.h"

#include "button_icons.h"

#include <string.h>

typedef struct {
    int x, y, w, h; /* the box holding one disc, in the sheet's texels */
    int button;     /* the DS button the disc stands for (by place: circle A, cross B, triangle X, square Y) */
} Disc;

/* UI/btl/main.p2#4/chr/0 of the "HUD" mod (2048 x 1216): the shortcuts' four large discs, and the small
 * ones (the shortcut setting's pair, the command hints' pair) */
static const Disc hud_discs[] = {
    {768, 640, 128, 128, KHDAYS_BUTTON_A},  {896, 640, 128, 128, KHDAYS_BUTTON_Y},
    {1024, 640, 128, 128, KHDAYS_BUTTON_X}, {1152, 640, 128, 128, KHDAYS_BUTTON_B},
    {1408, 768, 64, 128, KHDAYS_BUTTON_X},  {1472, 768, 64, 128, KHDAYS_BUTTON_Y},
    {1920, 992, 64, 96, KHDAYS_BUTTON_A},   {1984, 992, 64, 96, KHDAYS_BUTTON_B},
};

static int spread(uint32_t t)
{
    const int r = (int)(t & 255u), g = (int)((t >> 8) & 255u), b = (int)((t >> 16) & 255u);
    const int hi = r > g ? (r > b ? r : b) : (g > b ? g : b);
    const int lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
    return hi - lo;
}

static int opaque(uint32_t t)
{
    return (t >> 24) >= 128u;
}

static int luma(uint32_t t)
{
    return (int)((t & 255u) * 3u + ((t >> 8) & 255u) * 6u + ((t >> 16) & 255u)) / 10;
}

/* One disc: 1 when its symbol was found and replaced */
static int paste_disc(uint32_t *texels, int width, int height, const Disc *d, const uint8_t *icon, int iw, int ih)
{
    int x0 = d->x + d->w, y0 = d->y + d->h, x1 = -1, y1 = -1, strong = 0;
    if (d->x < 0 || d->y < 0 || d->x + d->w > width || d->y + d->h > height) {
        return 0;
    }
    /* the symbol: its strongly coloured texels (the disc and the rings beside it are grey) */
    for (int y = d->y; y < d->y + d->h; ++y) {
        for (int x = d->x; x < d->x + d->w; ++x) {
            const uint32_t t = texels[(size_t)y * (size_t)width + (size_t)x];
            if (opaque(t) && spread(t) > 60 && luma(t) > 50) {
                ++strong;
                x0 = x < x0 ? x : x0;
                y0 = y < y0 ? y : y0;
                x1 = x > x1 ? x : x1;
                y1 = y > y1 ? y : y1;
            }
        }
    }
    if (strong < 12 || x1 - x0 < 6 || y1 - y0 < 6) {
        return 0; /* no symbol here: another sheet under this name */
    }
    /* the disc's colour: the dark grey texels inside the symbol's box (between its strokes) */
    uint64_t sum[3] = {0, 0, 0}, n = 0;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const uint32_t t = texels[(size_t)y * (size_t)width + (size_t)x];
            if (opaque(t) && spread(t) < 24 && luma(t) < 90) {
                sum[0] += t & 255u;
                sum[1] += (t >> 8) & 255u;
                sum[2] += (t >> 16) & 255u;
                ++n;
            }
        }
    }
    const uint32_t disc = n != 0 ? (uint32_t)(sum[0] / n) | (uint32_t)(sum[1] / n) << 8 | (uint32_t)(sum[2] / n) << 16
                                 : 0x282828u;
#ifndef SHEET_BUTTONS_SABOTAGE
    /* the symbol painted out, its soft edges too (a little colour, inside its box and two texels round it) */
    for (int y = y0 - 2; y <= y1 + 2; ++y) {
        for (int x = x0 - 2; x <= x1 + 2; ++x) {
            if (x < d->x || y < d->y || x >= d->x + d->w || y >= d->y + d->h) {
                continue;
            }
            uint32_t *t = &texels[(size_t)y * (size_t)width + (size_t)x];
            if (opaque(*t) && spread(*t) > 14) {
                *t = (*t & 0xff000000u) | disc;
            }
        }
    }
#endif
    /* the icon over the symbol's place, as large as fits a box a little larger than the symbol, centred
     * (at least 55% of the disc's box: a small symbol, the cross, still gets a full-size icon) */
    const int floor_size = (d->w < d->h ? d->w : d->h) * 55 / 100;
    int bw = (x1 - x0 + 1) * 6 / 5, bh = (y1 - y0 + 1) * 6 / 5;
    bw = bw < floor_size ? floor_size : bw;
    bh = bh < floor_size ? floor_size : bh;
    const double sx = (double)bw / iw, sy = (double)bh / ih, s = sx < sy ? sx : sy;
    const int dw = (int)(iw * s), dh = (int)(ih * s);
    const int ox = (x0 + x1 + 1) / 2 - dw / 2, oy = (y0 + y1 + 1) / 2 - dh / 2;
    for (int y = 0; y < dh; ++y) {
        for (int x = 0; x < dw; ++x) {
            const int tx = ox + x, ty = oy + y;
            if (tx < d->x || ty < d->y || tx >= d->x + d->w || ty >= d->y + d->h) {
                continue;
            }
            const int ix = (int)((x + 0.5) / s), iy = (int)((y + 0.5) / s);
            const uint8_t *p = icon + ((size_t)(iy < ih ? iy : ih - 1) * (size_t)iw + (size_t)(ix < iw ? ix : iw - 1)) * 4u;
            const uint32_t a = p[3];
            if (a == 0u) {
                continue;
            }
            uint32_t *t = &texels[(size_t)ty * (size_t)width + (size_t)tx];
            uint32_t out = *t & 0xff000000u;
            for (int c = 0; c < 3; ++c) {
                const uint32_t under = (*t >> (8 * c)) & 255u;
                out |= ((p[c] * a + under * (255u - a) + 127u) / 255u) << (8 * c);
            }
            const uint32_t alpha = *t >> 24;
            out = (out & 0x00ffffffu) | ((alpha > a ? alpha : a) << 24);
            *t = out;
        }
    }
    return 1;
}

int khdays_sheet_buttons_apply(const char *name, uint32_t *texels, int width, int height,
                               const uint8_t *(*icon_of)(int button, int *width, int *height))
{
    int done = 0;
    if (name == NULL || texels == NULL || strcmp(name, "UI/btl/main.p2#4/chr/0") != 0 || width != 2048 ||
        height != 1216) {
        return 0;
    }
    for (unsigned i = 0; i < sizeof(hud_discs) / sizeof(hud_discs[0]); ++i) {
        int iw = 0, ih = 0;
        const uint8_t *icon = icon_of(hud_discs[i].button, &iw, &ih);
        if (icon == NULL || iw <= 0 || ih <= 0) {
            continue; /* no icon for that button: the mod's own disc stays */
        }
        done += paste_disc(texels, width, height, &hud_discs[i], icon, iw, ih);
    }
    return done;
}
