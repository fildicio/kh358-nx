/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* text.c's observe_vram, then observe_source, on random pages written behind the game's back: the letters kept, the tiles marked and the
 * snapshots written to stdout; tools/tests/text_watch_test.sh compares them with an earlier text.c's, byte for byte.
 * HARNESS: hd_text_test.c with the text.c to test. -DTEXT_WATCH_SABOTAGE moves the letters' footprints a pixel on half the pages, -DTEXT_SOURCE_SABOTAGE observe_source's. */
#define main hd_text_main
#include HARNESS
#undef main
#include <time.h>
static unsigned seed = 5;
static int rnd(int a, int b)
{
    seed = seed * 1664525u + 1013904223u;
    return a + (int)((seed >> 8) % (unsigned)(b - a + 1));
}
static unsigned lost;
int main(void)
{
    double ms = 0, worst = 0;
    (void)hd_text_main;
    khdays_window = ram;
    for (int page = 0; page < 500; ++page) {
        Canvas k;
        memset(&k, 0, sizeof(k));
        k.bpp = rnd(0, 3) ? 4 : 8;
        k.area_w = rnd(2, 32);
        k.area_h = rnd(1, k.bpp == 8 ? 8 : 16);
        k.param = k.area_w + rnd(0, 3) * rnd(0, 1); /* its characters a row, some outside the area */
        const int n = k.area_w * k.area_h, chars = k.param * k.area_h;
        k.bytes = (uint32_t)(chars * 8 * k.bpp) - (rnd(0, 3) ? 0u : 8u * (uint32_t)k.bpp);
        k.vram = (uint32_t)rnd(0, 40) * 32u;
        k.hd_image = k.image = -1;
        k.dirty = calloc((size_t)n, 1);
        k.seen = calloc(k.bytes + 64, 1);
        k.display_base = calloc(k.bytes + 64, 1);
        for (uint32_t i = 0; i < k.bytes; ++i)
            k.seen[i] = k.display_base[i] = vram[k.vram + i] = (uint8_t)rnd(0, 255);
        k.display_count = k.display_room = rnd(1, 200);
        k.display_ops = calloc((size_t)k.display_count, sizeof(GlyphOp));
        for (int i = 0; i < k.display_count; ++i) {
            GlyphOp *op = &k.display_ops[i];
            op->source_x = rnd(-9, k.area_w * 8 + 4);
            op->source_y = rnd(-9, k.area_h * 8 + 4);
            op->source_w = rnd(0, 16);
            op->source_h = rnd(0, 16);
            op->clip_l = op->source_x + rnd(-2, 2);
            op->clip_t = op->source_y + rnd(-2, 2);
            op->clip_r = op->clip_l + rnd(0, 18);
            op->clip_b = op->clip_t + rnd(0, 18);
            op->glyph = i;
        }
#ifdef TEXT_WATCH_SABOTAGE
        if (page >= 250)
            for (int i = 0; i < k.display_count; ++i)
                ++k.display_ops[i].source_x;
#endif
        for (int pass = 0; pass < 4; ++pass) {
            const int before = k.display_count, kind = rnd(0, 3);
            if (kind == 0) /* a pixel or a few */
                for (int i = rnd(1, 4); i > 0; --i)
                    vram[k.vram + (uint32_t)rnd(0, (int)k.bytes - 1)] ^= (uint8_t)(1 << rnd(0, 7));
            else if (kind < 3) { /* a run */
                const int from = rnd(0, (int)k.bytes - 1), to = rnd(from, (int)k.bytes - 1);
                for (int i = from; i < (kind == 1 && to > from + 200 ? from + 200 : to); ++i)
                    vram[k.vram + (uint32_t)i] = (uint8_t)rnd(0, 255);
            } /* else: nothing */
            struct timespec a, b;
            clock_gettime(CLOCK_MONOTONIC, &a);
            observe_vram(&k);
            clock_gettime(CLOCK_MONOTONIC, &b);
            const double took = (double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) / 1e6;
            ms += took;
            worst = took > worst ? took : worst;
            lost += (unsigned)(before - k.display_count);
            fwrite(&k.display_count, sizeof(int), 1, stdout);
            fwrite(&k.version, sizeof(k.version), 1, stdout);
            for (int i = 0; i < k.display_count; ++i)
                fwrite(&k.display_ops[i].glyph, sizeof(int), 1, stdout);
            fwrite(k.dirty, 1, (size_t)n, stdout);
            fwrite(k.seen, 1, k.bytes, stdout);
            fwrite(k.display_base, 1, k.bytes, stdout);
        }
        free(k.dirty); free(k.seen); free(k.display_base); free(k.display_ops);
    }
    /* the page in the game's own memory (observe_source): the letters kept, the base and the source */
    for (int page = 0; page < 500; ++page) {
        Canvas k;
        memset(&k, 0, sizeof(k));
        k.bpp = rnd(0, 3) ? 4 : 8;
        k.area_w = rnd(2, 32);
        k.area_h = rnd(1, k.bpp == 8 ? 8 : 16);
        k.param = k.area_w + rnd(0, 3) * rnd(0, 1);
        k.bytes = (uint32_t)(k.param * k.area_h * 8 * k.bpp) - (rnd(0, 3) ? 0u : 8u * (uint32_t)k.bpp);
        k.editing_display = rnd(0, 1);
        k.buffer = 1024;
        k.dirty = calloc((size_t)(k.area_w * k.area_h), 1);
        k.source = calloc(k.bytes + 64, 1);
        k.base = calloc(k.bytes + 64, 1);
        uint8_t *now = KHDAYS_W(k.buffer);
        for (uint32_t i = 0; i < k.bytes; ++i)
            k.source[i] = k.base[i] = now[i] = (uint8_t)rnd(0, 255);
        k.op_count = k.op_room = rnd(1, 200);
        k.ops = calloc((size_t)k.op_count, sizeof(GlyphOp));
        for (int i = 0; i < k.op_count; ++i) {
            GlyphOp *op = &k.ops[i];
            op->source_x = rnd(-9, k.area_w * 8 + 4);
            op->source_y = rnd(-9, k.area_h * 8 + 4);
            op->source_w = rnd(0, 16);
            op->source_h = rnd(0, 16);
            op->clip_l = op->source_x + rnd(-2, 2);
            op->clip_t = op->source_y + rnd(-2, 2);
            op->clip_r = op->clip_l + rnd(0, 18);
            op->clip_b = op->clip_t + rnd(0, 18);
            op->glyph = i;
        }
#ifdef TEXT_SOURCE_SABOTAGE
        if (page >= 250)
            for (int i = 0; i < k.op_count; ++i)
                ++k.ops[i].source_x;
#endif
        for (int pass = 0; pass < 4; ++pass) {
            const int kind = rnd(0, 3);
            if (kind == 0)
                for (int i = rnd(1, 4); i > 0; --i)
                    now[rnd(0, (int)k.bytes - 1)] ^= (uint8_t)(1 << rnd(0, 7));
            else if (kind < 3) {
                const int from = rnd(0, (int)k.bytes - 1), to = rnd(from, (int)k.bytes - 1);
                for (int i = from; i < (kind == 1 && to > from + 200 ? from + 200 : to); ++i)
                    now[i] = (uint8_t)rnd(0, 255);
            }
            observe_source(&k);
            fwrite(&k.op_count, sizeof(int), 1, stdout);
            for (int i = 0; i < k.op_count; ++i)
                fwrite(&k.ops[i].glyph, sizeof(int), 1, stdout);
            fwrite(k.dirty, 1, (size_t)(k.area_w * k.area_h), stdout);
            fwrite(k.source, 1, k.bytes, stdout);
            fwrite(k.base, 1, k.bytes, stdout);
        }
        free(k.dirty); free(k.source); free(k.base); free(k.ops);
    }
    fprintf(stderr, "%.4f ms each, %.3f at worst\n", ms / 2000, worst);
    return lost < 1000; /* letters do go */
}
