/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* text.c's build_hd on random pages (letters, fits, clips, button icons with shadows, flips, repaints), its pictures
 * written to stdout: tools/tests/text_rows_test.sh compares them with an earlier text.c's. HARNESS: hd_text_test.c with
 * the text.c to test. -DTEXT_ROWS_SABOTAGE moves one letter a pixel. The letters keep their DS pixels, as the game's
 * small ones do; a page drawn again unchanged must take its tiles from the kept ones (-DKEPT_ONES checks it: an
 * earlier text.c kept none of them). */
#define main hd_text_main
#include HARNESS
#undef main
#include <time.h>
static uint8_t art[96 * 80 * 4];
static int icons;
const uint8_t *khdays_button_icon(int button, int field, int *width, int *height)
{
    (void)field;
    ++icons;
    *width = button == KHDAYS_BUTTON_A ? 96 : 33;
    *height = button == KHDAYS_BUTTON_A ? 80 : 40;
    return art;
}
static unsigned seed = 9;
static int rnd(int a, int b)
{
    seed = seed * 1664525u + 1013904223u;
    return a + (int)((seed >> 8) % (unsigned)(b - a + 1));
}
int main(void)
{
    double ms = 0;
    int again = 0;
#ifdef MAPPED
    int mapped_most = 0, mapped_kept = 0;
    long mapped_off = 0, mapped_bytes = 0;
#endif
    (void)hd_text_main;
    khdays_window = ram;
    khdays_hitch_text = 1;
    for (size_t i = 0; i < sizeof(art); ++i)
        art[i] = (uint8_t)((i & 3) == 3 ? (rnd(0, 3) ? 255 * rnd(0, 1) : rnd(0, 255)) : rnd(0, 255));
    for (int page = 0; page < 400; ++page) {
        Canvas k;
        memset(&k, 0, sizeof(k));
        k.area_w = rnd(4, 28);
        k.area_h = rnd(2, 17);
        k.bpp = 4;
        k.hd_image = -1;
        const int n = k.area_w * k.area_h, scale = rnd(1, 3);
        k.cells = calloc((size_t)n, sizeof(*k.cells));
        k.dirty = malloc((size_t)n);
        memset(k.dirty, 3, (size_t)n);
        k.tile_hash = calloc((size_t)n, sizeof(*k.tile_hash));
        k.graphics = calloc((size_t)n, sizeof(*k.graphics));
        k.owned = calloc((size_t)n, sizeof(*k.owned));
        k.seen = calloc((size_t)n, 32);
        for (int i = 0; i < n; ++i) {
            k.cells[i] = (uint16_t)(rnd(0, 9) ? (rnd(0, 3) << 12) | (rnd(0, 7) ? 0 : rnd(0, 3) << 10) : 0xffff);
            k.owned[i] = rnd(0, 6) ? UINT64_MAX : ~(UINT64_MAX >> rnd(1, 63));
        }
        k.display_count = rnd(1, 170);
        k.display_ops = calloc((size_t)k.display_count, sizeof(GlyphOp));
        for (int i = 0; i < k.display_count; ++i) {
            GlyphOp *op = &k.display_ops[i];
            op->x = rnd(-8, k.area_w * 8) + rnd(0, 3) * .25 * rnd(0, 1);
            op->y = rnd(-8, k.area_h * 8) + rnd(0, 3) * .3 * rnd(0, 1);
            op->w = rnd(4, 16);
            op->h = rnd(6, 16);
            op->paint_w = rnd(0, 5) ? op->w : rnd(0, op->w);
            op->cl = rnd(1, 15);
            op->glyph = rnd(0, 31);
            op->x_scale = rnd(0, 3) ? 0 : .5 + rnd(0, 50) / 100.0;
            op->clip_l = (int)op->x - rnd(0, 2) + (rnd(0, 6) ? 0 : 3);
            op->clip_t = (int)op->y - rnd(0, 2);
            op->clip_r = (int)op->x + op->w + rnd(-2, 3);
            op->clip_b = (int)op->y + op->h + rnd(-2, 2);
            op->native_saved = 4;
            memset(op->native_pixels, rnd(0, 255), sizeof(op->native_pixels));
            op->native_glyph = page % 10 == 9 && rnd(0, 9) == 0;
            op->source_x = (int)op->x;
            op->source_y = (int)op->y;
            snprintf(op->resource, sizeof(op->resource), "text/f%d.nftr", rnd(0, 2));
            if (rnd(0, 9) == 0) {
                op->button = rnd(0, 1) ? KHDAYS_BUTTON_A : KHDAYS_BUTTON_R;
                op->field = rnd(0, 1);
                if (i > 0 && rnd(0, 1)) { /* the button before's shadow */
                    k.display_ops[i - 1] = *op;
                    --k.display_ops[i - 1].source_x;
                    --k.display_ops[i - 1].source_y;
                }
            }
        }
#ifdef TEXT_ROWS_SABOTAGE
        if (page == 200)
            k.display_ops[0].x += 1;
#endif
        for (int pass = 0; pass < 4; ++pass) {
            if (pass == 3) {
                memset(k.dirty, 3, (size_t)n);
            } else if (pass) { /* some tiles again, one letter gone elsewhere */
                GlyphOp *op = &k.display_ops[rnd(0, k.display_count - 1)];
                op->y += rnd(-3, 3);
                op->clip_t = (int)op->y;
                op->clip_b = op->clip_t + op->h;
                for (int i = 0; i < 4; ++i) /* another palette on some tiles */
                    k.cells[rnd(0, n - 1)] ^= 0x1000;
                memset(k.dirty, pass == 1 ? 3 : 0, (size_t)n);
                k.dirty[rnd(0, n - 1)] = 3;
            }
            struct timespec a, b;
            if (pass == 3 && page % 10 != 9) { /* what the page drew by tiles is kept from here on */
                build_hd(&k, scale, 77);
                memset(k.dirty, 3, (size_t)n);
            }
            const int painted = paint_calls;
            clock_gettime(CLOCK_MONOTONIC, &a);
            build_hd(&k, scale, 77);
            clock_gettime(CLOCK_MONOTONIC, &b);
            if (pass == 3 && page % 10 != 9)
                again += paint_calls - painted;
            ms += (double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) / 1e6;
            if (k.hd_image >= 0)
                fwrite(test_images[k.hd_image], 4, (size_t)n * 64u * (size_t)(scale * scale), stdout);
        }
#ifdef MAPPED
        /* a tile shown at a second place, from the kept tiles build_hd just made and painted anew: the same picture */
        k.param = k.area_w;
        for (int t = 0; t < n; ++t) {
            static uint32_t kept[24 * 24], anew[24 * 24];
            const uint16_t cell = (uint16_t)(k.cells[t] == 0xffff ? 0x1000 : k.cells[t]);
            const int painted = paint_calls;
            khdays_hitch_text = 1;
            mapped_tile(&k, t, cell, scale, 1, 1, kept);
            const int kept_painted = paint_calls - painted;
            khdays_hitch_text = 0;
            mapped_tile(&k, t, cell, scale, 1, 1, anew);
            mapped_kept += kept_painted == 0 && paint_calls != painted;
            for (int b = 0; b < 64 * scale * scale * 4; ++b) {
                const uint8_t *x = (uint8_t *)kept, *y = (uint8_t *)anew;
                /* a colour as it shows: by its alpha (a nearly clear pixel's is rounding noise) */
                const int d = (b & 3) == 3 ? abs(x[b] - y[b]) : abs(x[b] * x[b | 3] - y[b] * y[b | 3]) / 255;
                mapped_most = d > mapped_most ? d : mapped_most;
                mapped_off += d != 0;
                ++mapped_bytes;
            }
        }
        khdays_hitch_text = 1;
#endif
        khdays_ui_image_put(k.hd_image);
        free(k.cells); free(k.dirty); free(k.tile_hash); free(k.graphics); free(k.owned); free(k.seen); free(k.display_ops);
    }
    fprintf(stderr, "%.3f\n", ms / 1600);
#ifdef MAPPED
    fprintf(stderr, "mapped: %ld bytes, %ld different, %d levels at most, %d tiles from the kept ones\n", mapped_bytes, mapped_off,
            mapped_most, mapped_kept);
    if (mapped_most > 2 || mapped_off * 20000 > mapped_bytes || mapped_kept < 1000)
        return 1;
#endif
#ifdef KEPT_ONES
    if (again > 1000) { /* (a tile of thirty letters or more is not kept) */
        fprintf(stderr, "%d letters painted again on pages that had not changed\n", again);
        return 1;
    }
#endif
    return icons < 1000; /* the icons are drawn at all */
}
