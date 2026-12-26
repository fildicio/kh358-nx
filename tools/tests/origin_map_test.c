/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* origin.c's map (which file's bytes lie where) against commit 13d8aaa5's: random loads, copies, clears and uploads,
 * every answer the same as they go and over the whole memory at the end; then the time of a room's worth of them with a
 * long session's map. ORIGIN: the origin.c to test. Answers to stdout, times to stderr. */
#include ORIGIN
#include <time.h>
unsigned char *khdays_window;
static unsigned char *mem;
KhdaysRef khdays_reference(const void *host) { return (KhdaysRef)((const unsigned char *)host - khdays_window); }
int khdays_game_heap_ds_memory(void) { return 0; }
int khdays_textures_wanted(void) { return 1; }
void khdays_sheets_ahead_loaded(const char *file) { (void)file; }
void khdays_diag_callers(char *out, int size, int skip) { (void)skip; if (size) *out = 0; }
void khdays_log(const char *f, ...) { (void)f; }
/* the first four banks, 128 KB each (gfx) */
const u32 khdays_vram_bank_size[KHDAYS_VRAM_BANKS] = {0x20000, 0x20000, 0x20000, 0x20000};
const u32 khdays_vram_bank_offset[KHDAYS_VRAM_BANKS] = {0, 0x20000, 0x40000, 0x60000};
static unsigned char banks[KHDAYS_VRAM_BANKS][0x20000];
const u8 *khdays_vram_bank(int bank) { return banks[bank]; }
int khdays_rom_find(const char *path, u32 *top, u32 *size) { (void)path; *top = 0; *size = 100; return 1; }
int khdays_rom_file_at(u32 top, char *path, int size, u32 *within)
{
    snprintf(path, (size_t)size, "%s/ch/f%u.p2", top % 3 ? "mi" : "UI", top / 64);
    *within = top % 64;
    return 1;
}
static unsigned seed = 3;
static unsigned rnd(unsigned n) { seed = seed * 1664525u + 1013904223u; return (seed >> 9) % n; }
static u32 place(unsigned reach) /* somewhere in main RAM or in a heap */
{
    return rnd(3) ? KHDAYS_HEAPS_BASE + rnd(reach) * 4u : 0x02000000u + rnd(reach < 0x3f0000 / 4 ? reach : 0x3f0000 / 4) * 4u;
}
static void step(unsigned reach)
{
    const unsigned what = rnd(20);
    const u32 size = (rnd(4) ? rnd(64) : rnd(3000)) * 4u + 4u;
    if (what < 3)
        khdays_origin_loaded(rnd(400000), 1u << 20, KHDAYS_W(place(reach)), size * (1 + rnd(8)), 0);
    else if (what < 11)
        khdays_origin_copy(place(reach), place(reach), size);
    else if (what < 15)
        khdays_origin_copy_bank(place(reach), (int)rnd(4), rnd(0x4000) * 4u, size < 0x4000 ? size : 0x4000);
    else
        khdays_origin_clear(place(reach), size);
}
static void ask(u32 at, int bank)
{
    const char *file = "";
    u32 offset = 0, run = 0;
    const int is = bank >= 0 ? khdays_origin_of_bank(bank, at, &file, &offset, &run) : khdays_origin_of_ram(at, &file, &offset, &run);
    printf("%x %d %s %x %x\n", at, is, is ? file : "", is ? offset : 0, is ? run : 0);
}
static double ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); /* its own time: a busy Mac does not count */
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}
int main(void)
{
    khdays_window = mem = malloc(1); /* only addresses are taken, nothing is read */
    char name[128];
    for (int k = 0; k < 60000; ++k) {
        step(k < 30000 ? 60000 : 600000);
#ifdef ORIGIN_SABOTAGE
        if (k == 40000)
            khdays_origin_clear(KHDAYS_HEAPS_BASE, 4096);
#endif
        if (k % 5 == 0)
            ask(place(60000), -1);
        if (k % 7 == 0)
            ask(rnd(0x4000) * 4u, (int)rnd(4));
        if (k % 9 == 0 && khdays_origin_next_loaded(name, sizeof(name)))
            printf("next %s\n", name);
    }
    for (u32 at = 0; at < 600000u * 4u; at += 256)
        ask(KHDAYS_HEAPS_BASE + at, -1);
    for (int b = 0; b < 4; ++b) {
        printf("bank %d: %u changes, %u\n", b, khdays_origin_bank_changes(b), khdays_origin_window_changes(b, 5000));
        for (u32 at = 0; at < 0x14000; at += 16)
            ask(at, b);
    }
    /* a room: files loaded, each cut up into its place in 8 copies one behind the other */
    double worst = 0, sum = 0;
    for (int room = 0; room < 20; ++room) {
        const double from = ms();
        for (int f = 0; f < 250; ++f) {
            const u32 to = KHDAYS_HEAPS_BASE + rnd(500000) * 4u, src = 0x02000000u + rnd(1000) * 64u;
            khdays_origin_loaded(rnd(400000), 1u << 20, KHDAYS_W(src), 4096, 0);
            for (u32 k = 0; k < 8; ++k)
                khdays_origin_copy(src + k * 512u, to + k * 640u, 512);
        }
        const double took = ms() - from;
        sum += took;
        worst = took > worst ? took : worst;
    }
    fprintf(stderr, "%.3f ms a room, %.3f at worst (%d spans, %u names)\n", sum / 20, worst, nspans, nnames);
    return 0;
}
