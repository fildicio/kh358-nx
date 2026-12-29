/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* A page's letters drawn in a run, with writes of the game's own no hook tells of between them and pieces wiped before
 * it: text.c, which compares the whole canvas only now and then, must keep the letters and the pixels the one that
 * compared it at each letter kept. Prints a line per frame; the two builds' must be the same.
 * HARNESS: hd_text_test.c with the text.c to test. */
#define main hd_text_main
#include HARNESS
#undef main
#ifndef OLD_TEXT
#define NEXT_FRAME() (++text_frames)
#else
#define NEXT_FRAME() ((void)0)
#endif
static unsigned long long hash = 1469598103934665603ull;
static void eat(const void *p, size_t n)
{
    for (const unsigned char *b = p; n--; ++b)
        hash = (hash ^ *b) * 1099511628211ull;
}
static void letter(int x, int y)
{
    khdays_ui_text_glyph_before(cc, font, x, y, 1, glyph);
    for (int py = y; py < y + 8; ++py)
        for (int px = x; px < x + 4; ++px)
            put_pixel(c, KHDAYS_W(cc->char_base), px, py, 1);
    khdays_ui_text_glyph(cc, font, x, y, 1, glyph);
}
int main(int argc, char **argv)
{
    unsigned r = (unsigned)atoi(argc > 1 ? argv[1] : "1") * 2654435761u + 1u;
#define R(n) ((int)((r = r * 1664525u + 1013904223u) >> 12) % (n))
    (void)hd_text_main;
    for (int bpp = 4; bpp <= 8; bpp += 4) {
        setup(bpp);
        const int w = bpp == 4 ? 16 : 11, h = 12;
        cc->char_base = 4096;
        cc->area_width = w;
        cc->area_height = h;
        cc->param = w;
        for (int frame = 0; frame < 150; ++frame) {
            NEXT_FRAME();
            letter(0, 0); /* both look at the whole canvas here */
            c = find(KHDAYS_REF(cc));
            eat(&c->op_count, sizeof(c->op_count));
            eat(c->ops, (size_t)c->op_count * sizeof(*c->ops));
            eat(c->source, c->bytes);
            eat(c->base, c->bytes);
            printf("%d %d %d %016llx\n", bpp, frame, c->op_count, hash);
            if (frame % 3 == 0) {
                const int x = R(w * 4), y = R(h * 4), cw = 8 + R(w * 8 - x), ch = 8 + R(h * 8 - y);
                for (int py = y; py < y + ch && py < h * 8; ++py)
                    for (int px = x; px < x + cw && px < w * 8; ++px)
                        put_pixel(c, KHDAYS_W(cc->char_base), px, py, 0);
                khdays_ui_text_clear_area(cc, 0, x, y, cw, ch);
            }
            const int letters = 10 + R(90);
            for (int i = 0; i < letters; ++i) {
                letter(R(w * 8 - 8), R(h * 8 - 8));
                if (R(12) == 0) {
                    const int px = R(w * 8), py = R(h * 8);
                    put_pixel(c, KHDAYS_W(cc->char_base), px, py, (unsigned)R(15));
                }
            }
        }
    }
    return 0;
}
