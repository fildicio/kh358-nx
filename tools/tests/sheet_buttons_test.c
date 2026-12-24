/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* sheet_buttons (port/ui/sheet_buttons.c) proved on the host: on a synthetic copy of the "HUD" mod's battle
 * sheet (2048 x 1216, dark discs with coloured PlayStation symbols in the known boxes), every symbol is painted
 * out in its disc's colour and the button's icon drawn on it; texels outside the boxes never change; another
 * sheet's name, or a box without a symbol, is left alone.
 * Build and run (from the repository root): sh tools/tests/sheet_buttons_test.sh */
#include "sheet_buttons.h"
#include "button_icons.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 2048
#define H 1216

static int failures;

static void fail(const char *what)
{
    printf("FAIL %s\n", what);
    ++failures;
}

/* the stub icons: 16 x 16, a white letter block in the middle 8 x 8, the rest clear (so a symbol left
 * unpainted round it still shows) */
static uint8_t icon_px[16 * 16 * 4];
static int asked[KHDAYS_BUTTON_COUNT];
static const uint8_t *icon_of(int button, int *w, int *h)
{
    ++asked[button];
    *w = 16;
    *h = 16;
    return icon_px;
}

static uint32_t rgba(int r, int g, int b, int a)
{
    return (uint32_t)r | (uint32_t)g << 8 | (uint32_t)b << 16 | (uint32_t)a << 24;
}

static int spread(uint32_t t)
{
    const int r = (int)(t & 255u), g = (int)((t >> 8) & 255u), b = (int)((t >> 16) & 255u);
    const int hi = r > g ? (r > b ? r : b) : (g > b ? g : b);
    const int lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
    return hi - lo;
}

static const struct {
    int x, y, w, h;
    uint32_t colour;
} boxes[] = {
    {768, 640, 128, 128, 0},  {896, 640, 128, 128, 1},  {1024, 640, 128, 128, 2}, {1152, 640, 128, 128, 3},
    {1408, 768, 64, 128, 2},  {1472, 768, 64, 128, 1},  {1920, 992, 64, 96, 0},   {1984, 992, 64, 96, 3},
};
static const uint32_t symbol_colours[4][3] = {{220, 50, 30}, {230, 120, 180}, {30, 170, 90}, {90, 90, 210}};

static void draw_sheet(uint32_t *s)
{
    for (int i = 0; i < W * H; ++i) {
        s[i] = (i % 7) == 0 ? rgba(200, 30, 30, 255) : rgba(0, 0, 0, 0); /* red things elsewhere (HP bars) */
    }
    for (unsigned b = 0; b < sizeof(boxes) / sizeof(boxes[0]); ++b) {
        const int cx = boxes[b].x + boxes[b].w / 2, cy = boxes[b].y + boxes[b].h / 2;
        const int r = (boxes[b].w < boxes[b].h ? boxes[b].w : boxes[b].h) * 2 / 5;
        const uint32_t *c = symbol_colours[boxes[b].colour];
        for (int y = boxes[b].y; y < boxes[b].y + boxes[b].h; ++y) {
            for (int x = boxes[b].x; x < boxes[b].x + boxes[b].w; ++x) {
                const int dx = x - cx, dy = y - cy, d2 = dx * dx + dy * dy;
                uint32_t t = d2 <= r * r ? rgba(42, 42, 46, 255) : rgba(0, 0, 0, 0); /* the disc */
                if (d2 <= (r * 3 / 4) * (r * 3 / 4) && d2 >= (r / 2) * (r / 2)) {
                    t = rgba((int)c[0], (int)c[1], (int)c[2], 255); /* the symbol's ring */
                }
                if (x >= boxes[b].x + boxes[b].w - 4) {
                    t = rgba(150, 150, 150, 255); /* the grey ring beside the disc */
                }
                s[(size_t)y * W + (size_t)x] = t;
            }
        }
    }
}

static int inside_box(int x, int y)
{
    for (unsigned b = 0; b < sizeof(boxes) / sizeof(boxes[0]); ++b) {
        if (x >= boxes[b].x && y >= boxes[b].y && x < boxes[b].x + boxes[b].w && y < boxes[b].y + boxes[b].h) {
            return 1;
        }
    }
    return 0;
}

int main(void)
{
    uint32_t *sheet = malloc((size_t)W * H * 4u), *was = malloc((size_t)W * H * 4u);
    if (sheet == NULL || was == NULL) {
        return 2;
    }
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            uint8_t *p = &icon_px[(y * 16 + x) * 4];
            const int in = x >= 4 && x < 12 && y >= 4 && y < 12;
            p[0] = p[1] = p[2] = 255;
            p[3] = in ? 255 : 0;
        }
    }

    draw_sheet(sheet);
    memcpy(was, sheet, (size_t)W * H * 4u);
    const int n = khdays_sheet_buttons_apply("UI/btl/main.p2#4/chr/0", sheet, W, H, icon_of);
    if (n != 8) {
        printf("FAIL: %d discs replaced, 8 expected\n", n);
        ++failures;
    }
    if (asked[KHDAYS_BUTTON_A] != 2 || asked[KHDAYS_BUTTON_B] != 2 || asked[KHDAYS_BUTTON_X] != 2 ||
        asked[KHDAYS_BUTTON_Y] != 2) {
        fail("each of A, B, X, Y asked for twice (four large discs, four small)");
    }
    int coloured = 0, white = 0, outside_changed = 0, grey_changed = 0;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const uint32_t t = sheet[(size_t)y * W + (size_t)x], o = was[(size_t)y * W + (size_t)x];
            if (!inside_box(x, y)) {
                outside_changed += t != o;
                continue;
            }
            coloured += (t >> 24) >= 128u && spread(t) > 40;
            white += t == rgba(255, 255, 255, 255);
            grey_changed += o == rgba(150, 150, 150, 255) && t != o;
        }
    }
    if (coloured != 0) {
        printf("FAIL: %d symbol texels still coloured\n", coloured);
        ++failures;
    }
    if (white < 8 * 64) {
        printf("FAIL: the icons not drawn (%d white texels)\n", white);
        ++failures;
    }
    if (outside_changed != 0) {
        printf("FAIL: %d texels outside the discs' boxes changed\n", outside_changed);
        ++failures;
    }
    if (grey_changed != 0) {
        printf("FAIL: %d texels of the grey rings changed\n", grey_changed);
        ++failures;
    }

    /* another sheet's name, and a wrong size: untouched */
    draw_sheet(sheet);
    if (khdays_sheet_buttons_apply("UI/btl/main.p2#1/chr/0", sheet, W, H, icon_of) != 0 ||
        memcmp(sheet, was, (size_t)W * H * 4u) != 0) {
        fail("another sheet's name changed it");
    }
    if (khdays_sheet_buttons_apply("UI/btl/main.p2#4/chr/0", sheet, W, H - 64, icon_of) != 0) {
        fail("a sheet of another size changed");
    }
    /* the same name with no symbols in the boxes (another mod's layout): nothing */
    for (int i = 0; i < W * H; ++i) {
        sheet[i] = rgba(42, 42, 46, 255);
    }
    if (khdays_sheet_buttons_apply("UI/btl/main.p2#4/chr/0", sheet, W, H, icon_of) != 0) {
        fail("a sheet without symbols changed");
    }
    free(sheet);
    free(was);
    if (failures != 0) {
        printf("sheet_buttons_test: %d failures\n", failures);
        return 1;
    }
    printf("sheet_buttons_test: PASS\n");
    return 0;
}
