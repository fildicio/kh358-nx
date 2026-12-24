/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* fsr3d's size math (onescreen_switch.c's fsr_pic_scale and raster3d's dyn size, restated): for both modes the 3D is
 * drawn at hd_scale (3) / hd_scale_docked (4) over a 256x192 DS screen, the picture composed at the display's N
 * (ceil(height / 192): 4 handheld, 6 docked), and the present's linear stretch fits it to the game image 960x720 /
 * 1440x1080. Exit 0 when every number is the goal's. */
#include <stdio.h>
#define H 192
#define COLUMNS 256
static int pic_n(int present_h)
{
    const int n = (present_h + H - 1) / H;
    return n < 1 ? 1 : n > 6 ? 6 : n;
}
static int fails;
static void expect(const char *what, int got, int want)
{
    if (got != want) {
        printf("fsr3d_test: %s: %d, wanted %d\n", what, got, want);
        ++fails;
    }
}
int main(void)
{
    const int modes[2][4] = {{720, 1280, 3, 960}, {1080, 1920, 4, 1440}}; /* height, width, draw N, game image width */
    for (int m = 0; m < 2; ++m) {
        const int ph = modes[m][0], pw = modes[m][1], draw = modes[m][2], image_w = modes[m][3];
        const int n = pic_n(ph);
        const int draw_w = COLUMNS * draw, draw_h = H * draw;
        const int tgt_w = COLUMNS * n, tgt_h = H * n;
        /* the present's fit: the picture's rectangle on the screen */
        const float fit = (float)pw / (COLUMNS * n) < (float)ph / (H * n) ? (float)pw / (COLUMNS * n)
                                                                         : (float)ph / (H * n);
        expect("picture N", n, m == 0 ? 4 : 6);
        expect("draw width", draw_w, m == 0 ? 768 : 1024);
        expect("draw height", draw_h, m == 0 ? 576 : 768);
        expect("game image width", (int)(tgt_w * fit + 0.5f), image_w);
        expect("game image height", (int)(tgt_h * fit + 0.5f), m == 0 ? 720 : 1080);
        expect("the 3D is grown (draw under the target)", draw_w < tgt_w && draw_h < tgt_h, 1);
        /* the EASU ratio stays at or under 2 (FSR 1's range) */
        expect("EASU ratio <= 2", tgt_w <= 2 * draw_w, 1);
    }
    if (fails == 0) {
        printf("fsr3d_test: size math ok (handheld 768x576 -> 960x720, docked 1024x768 -> 1440x1080)\n");
    }
    return fails != 0;
}
