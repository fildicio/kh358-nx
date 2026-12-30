/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 fildicio and contributors */
/* port/ui/text.c khdays_ui_text_letter_char against the game's LetterChar and bit reader, written here as the game has
 * them (one read a pixel), on random letters: every place about a character, 1-8 bits a pixel, 4 and 8 on the canvas. */
#define main harness_main
#include HARNESS
#undef main

typedef struct Reader { const uint8_t *src; uint32_t bits; int available; } Reader;
static uint32_t read_bits(Reader *r, int n)
{
    uint32_t value = r->bits;
    if (r->available < n) {
        const int lack = n - r->available;
        value <<= lack;
        r->bits = *r->src++;
        r->available = 8;
        value |= read_bits(r, lack);
    } else {
        value >>= r->available - n;
        r->available -= n;
    }
    return value & (0xffu >> (8 - n));
}

typedef struct Letter { uint32_t dst, src; int32_t ofs_x, ofs_y, width, height, dsrc, src_bpp, dst_bpp; uint32_t cl; } Letter;
static void game(const Letter *i, const uint8_t *src, uint32_t *dst)
{
    const int x0 = i->ofs_x > 0 ? i->ofs_x : 0, y0 = i->ofs_y > 0 ? i->ofs_y : 0;
    const int x1 = i->ofs_x + i->width < 8 ? i->ofs_x + i->width : 8;
    const int y1 = i->ofs_y + i->height < 8 ? i->ofs_y + i->height : 8;
    uint32_t offset = (uint32_t)(-(i->ofs_x < 0 ? i->ofs_x : 0) * i->src_bpp + -(i->ofs_y < 0 ? i->ofs_y : 0) * i->dsrc);
    for (int y = y0; y < y1; ++y, offset += (uint32_t)i->dsrc) {
        Reader reader = {src + offset / 8, 0, 0};
        (void)read_bits(&reader, (int)offset % 8);
        for (int x = x0; x < x1; ++x) {
            const uint32_t bits = read_bits(&reader, i->src_bpp);
            const int at = x * i->dst_bpp, word = i->dst_bpp == 4 ? y : y * 2 + (at >> 5);
            const uint32_t mask = i->dst_bpp == 4 ? 0xfu : 0xffu;
            if (bits)
                dst[word] = (dst[word] & ~(mask << (at & 31))) | (i->cl + bits) << (at & 31);
        }
    }
}

int main(void)
{
    static uint8_t memory[4096];
    khdays_window = memory;
    srand(30);
    unsigned painted = 0;
    for (int run = 0; run < 400000; ++run) {
        uint32_t want[16], before[16];
        Letter i = {64, 256, rand() % 24 - 16, rand() % 24 - 16, 1 + rand() % 16, 1 + rand() % 16, 0,
                    1 << rand() % 4, rand() & 1 ? 4 : 8, (uint32_t)(rand() % 18)};
        if (rand() % 8 == 0)
            i.src_bpp = 3;
        i.dsrc = i.width * i.src_bpp + rand() % 9;
        for (int k = 64; k < 1024; ++k)
            memory[k] = (uint8_t)(rand() >> 7 & (run & 1 ? rand() >> 9 : 255));
        memcpy(before, memory + 64, 64);
        memcpy(want, before, 64);
        memcpy(memory + 8, &i, sizeof(i));
        const int took = khdays_ui_text_letter_char(memory + 8); /* a host address: the generated LetterChar calls it with khdays_host(i) */
        const int outside = i.ofs_x + i.width < 0 || i.ofs_y + i.height < 0; /* the game's unsigned bounds: its own */
        if (took == outside) {
            printf("letter_char: run %d taken %d\n", run, took);
            return 1;
        }
        if (took)
            game(&i, memory + 256, want);
#ifdef LETTER_SABOTAGE
        if (run == 5000)
            want[0] ^= 1;
#endif
        painted += memcmp(before, want, 64) != 0;
        if (memcmp(memory + 64, want, 64) != 0) {
            printf("letter_char: run %d differs (at %d,%d %dx%d, %d to %d bits)\n", run, i.ofs_x, i.ofs_y, i.width,
                   i.height, i.src_bpp, i.dst_bpp);
            return 1;
        }
    }
    printf("letter_char: 400000 letters the same, %u with ink\n", painted);
    return painted < 50000;
}
