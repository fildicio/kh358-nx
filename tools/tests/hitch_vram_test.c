/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hitch_vram (lazy VRAM) host test: runtime/core/vram.c eager (ref_, the file before the lever) and lazy (new_,
 * hitch_vram on, flipped on/off at random like the ab turns) are driven by the same random VRAMCNT writes, game
 * writes (ONLY into windows the reference has mapped) and renderer reads. After every step every byte a
 * renderer can read (khdays_vram_bank for each bank, every page of khdays_vram_pages), every MAPPED window
 * byte, the dirty bits and the display-remap calls must match. An unmapped window may differ while a bank is
 * parked in it, so those bytes (and the store of unmapped banks) are compared only after
 * khdays_vram_materialise_all. A third instance (eag_, the new file with hitch_vram off) counts the copying
 * the eager code does, for the real pattern: tex slot <-> LCDC round trips with uploads between.
 * PASS exit 0; any difference: FAIL, exit 1. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../port/gpu/vram_map.h"

typedef uint8_t u8;
typedef uint32_t u32;

#define DECL(p) \
    extern unsigned char *p##khdays_window; \
    extern u8 *p##khdays_io_host; \
    extern volatile int p##khdays_hitch_vram_on; \
    void p##khdays_vram_reset(void); \
    void p##khdays_vram_control_written(void); \
    const KhdaysVramPages *p##khdays_vram_pages(void); \
    const u8 *p##khdays_vram_bank(int); \
    int p##khdays_vram_is_dirty(int, int); \
    void p##khdays_vram_mark_range_dirty(u32, u32); \
    void p##khdays_vram_remap_stats(unsigned long long[13], int); \
    void p##khdays_vram_materialise_all(void); \
    int p##remaps(void); \
    const u8 *p##store_bytes(void); \
    void p##clear_store(void);
int new_khdays_vram_upload(int, u32, u32, u32, void (*)(u32, int, u32, u32));
DECL(ref_)
DECL(new_)
DECL(eag_)

#define WINSIZE 0x06900000u
static const struct {
    u32 base, size;
} regions[] = {{0x06000000, 0x80000}, {0x06200000, 0x20000}, {0x06400000, 0x40000}, {0x06600000, 0x20000},
               {0x06800000, 0xa4000}};

static u32 rng_state;
static u32 rnd(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}

/* a pointer as (0 null | 1 window + offset | 2 store + offset) */
static unsigned long long loc(const u8 *p, const u8 *win, const u8 *store)
{
    if (p == NULL) {
        return 0;
    }
    if (p >= win && p < win + WINSIZE) {
        return (1ull << 60) | (unsigned long long)(p - win);
    }
    return (2ull << 60) | (unsigned long long)(p - store);
}

static int fails, fewer_remaps, direct, by_hand, told_bytes;
static void expect(int step, const char *what, const void *got, const void *want, u32 len)
{
    if (memcmp(got, want, len) != 0) {
        printf("FAIL step %d: %s\n", step, what);
        ++fails;
    }
}
static int in_window(const u8 *p, const u8 *win)
{
    return p >= win && p < win + WINSIZE;
}

/* `full`: the new instance has just been materialised, so every window byte and unmapped store must match */
static void check(int step, int full)
{
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        const u8 *a = ref_khdays_vram_bank(bank), *b = new_khdays_vram_bank(bank);
        const u32 size = khdays_vram_bank_size[bank];
        if (memcmp(a, b, size) != 0) {
            printf("FAIL step %d: bank %d bytes differ (renderer read)\n", step, bank);
            ++fails;
        }
        if (in_window(a, ref_khdays_window)) { /* mapped: its window must match byte for byte */
            if (memcmp(ref_khdays_window + (a - ref_khdays_window), new_khdays_window + (a - ref_khdays_window), size)) {
                printf("FAIL step %d: bank %d mapped window differs\n", step, bank);
                ++fails;
            }
        } else if (full && memcmp(a, b, size) != 0) {
            printf("FAIL step %d: bank %d store differs after materialise\n", step, bank);
            ++fails;
        }
    }
    if (full) {
        for (size_t r = 0; r < sizeof(regions) / sizeof(regions[0]); ++r) {
            if (memcmp(ref_khdays_window + regions[r].base, new_khdays_window + regions[r].base, regions[r].size)) {
                printf("FAIL step %d: window %08x differs after materialise\n", step, regions[r].base);
                ++fails;
            }
        }
    }
    const KhdaysVramPages *a = ref_khdays_vram_pages(), *b = new_khdays_vram_pages();
    for (int area = 0; area < KHDAYS_AREA_COUNT; ++area) {
        for (int page = 0; page < KHDAYS_AREA_MAX_PAGES; ++page) {
            const u8 *pa = a->page[area][page], *pb = b->page[area][page];
            if ((pa == NULL) != (pb == NULL) || (pa && memcmp(pa, pb, KHDAYS_VRAM_PAGE) != 0)) {
                printf("FAIL step %d: pages[%d][%d] differ (renderer read)\n", step, area, page);
                ++fails;
            }
            if (ref_khdays_vram_is_dirty(area, page) != new_khdays_vram_is_dirty(area, page)) {
                printf("FAIL step %d: dirty[%d][%d] differs\n", step, area, page);
                ++fails;
            }
        }
    }
    if (ref_remaps() != new_remaps() + fewer_remaps) {
        printf("FAIL step %d: display_vram_remapped calls differ\n", step);
        ++fails;
    }
}

static void cnt_write(int bank, u8 v)
{
    ref_khdays_io_host[khdays_vram_cnt_reg[bank]] = v;
    new_khdays_io_host[khdays_vram_cnt_reg[bank]] = v;
    eag_khdays_io_host[khdays_vram_cnt_reg[bank]] = v;
}

static void control(void)
{
    ref_khdays_vram_control_written();
    new_khdays_vram_control_written();
    eag_khdays_vram_control_written();
}

/* a game write of len random bytes at off in bank's window, if the reference has the bank mapped there */
static void game_write(int bank, u32 off, u32 len)
{
    const u8 *m = ref_khdays_vram_bank(bank);
    if (!in_window(m, ref_khdays_window)) {
        return;
    }
    const u32 at = (u32)(m - ref_khdays_window), size = khdays_vram_bank_size[bank];
    if (off + len > size) {
        len = size - off;
    }
    for (u32 i = 0; i < len; ++i) {
        const u8 byte = (u8)rnd();
        ref_khdays_window[at + off + i] = byte;
        new_khdays_window[at + off + i] = byte;
        eag_khdays_window[at + off + i] = byte;
    }
    ref_khdays_vram_mark_range_dirty(at + off, len);
    new_khdays_vram_mark_range_dirty(at + off, len);
}

/* vram_direct: a texture upload the game's way (each bank under it to the LCDC, written there, and back) on the reference, and
 * khdays_vram_upload on the new instance -- which does the same by hand where it says no. */
static void told(u32 source, int bank, u32 at, u32 n)
{
    (void)source;
    if (bank < 0 || at + n > khdays_vram_bank_size[bank]) {
        printf("FAIL: an upload told of bytes outside bank %d\n", bank);
        ++fails;
    }
    told_bytes += (int)n;
}
static void upload(void)
{
    const int area = rnd() % 3 ? KHDAYS_AREA_TEX : KHDAYS_AREA_TEXPAL;
    const u32 room = khdays_vram_area_size[area];
    const u32 offset = (rnd() % room) & ~3u, most = room - offset < 0x9000 ? room - offset : 0x9000;
    const u32 size = (4 + rnd() % most) & ~3u, from = 0x02000000u + (rnd() % 0x1000 & ~3u);
    u8 old[KHDAYS_VRAM_BANKS], banks[KHDAYS_VRAM_BANKS] = {0};
    const u8 *base[KHDAYS_VRAM_BANKS];
    int whole = 1;
    if (size > room - offset) {
        return;
    }
    for (int b = 0; b < KHDAYS_VRAM_BANKS; ++b) {
        base[b] = ref_khdays_vram_bank(b);
        old[b] = ref_khdays_io_host[khdays_vram_cnt_reg[b]];
    }
    for (u32 p = offset / KHDAYS_VRAM_PAGE; p <= (offset + size - 1) / KHDAYS_VRAM_PAGE; ++p) {
        const u8 *at = ref_khdays_vram_pages()->page[area][p];
        int found = 0;
        for (int b = 0; b < KHDAYS_VRAM_BANKS && at != NULL; ++b) {
            if (at >= base[b] && at < base[b] + khdays_vram_bank_size[b]) {
                banks[b] = 1;
                found = 1;
            }
        }
        whole &= found;
    }
    if (!whole) {
        if (new_khdays_vram_upload(area, offset, from, size, told)) {
            printf("FAIL: an upload over a page with no bank was taken\n");
            ++fails;
        }
        return;
    }
    for (u32 i = 0; i < size; ++i) {
        new_khdays_window[from + i] = (u8)rnd();
    }
    /* where each run goes, before the banks move */
    u32 bank_of[16], at_of[16], n_of[16], runs = 0;
    for (u32 done = 0; done < size; ++runs) {
        const u32 in = (offset + done) % KHDAYS_VRAM_PAGE, left = KHDAYS_VRAM_PAGE - in;
        const u8 *at = ref_khdays_vram_pages()->page[area][(offset + done) / KHDAYS_VRAM_PAGE] + in;
        n_of[runs] = size - done < left ? size - done : left;
        for (int b = 0; b < KHDAYS_VRAM_BANKS; ++b) {
            if (at >= base[b] && at < base[b] + khdays_vram_bank_size[b]) {
                bank_of[runs] = (u32)b;
                at_of[runs] = (u32)(at - base[b]);
            }
        }
        done += n_of[runs];
    }
    for (int pass = 0; pass < 2; ++pass) { /* 0 the reference, 1 the new one: directly, or by hand */
        u8 *io = pass ? new_khdays_io_host : ref_khdays_io_host, *win = pass ? new_khdays_window : ref_khdays_window;
        void (*control_)(void) = pass ? new_khdays_vram_control_written : ref_khdays_vram_control_written;
        if (pass) {
            told_bytes = 0;
            if (new_khdays_vram_upload(area, offset, from, size, told)) {
                ++direct;
                fewer_remaps += 1;
                if (told_bytes != (int)size) {
                    printf("FAIL: %d bytes told of %u\n", told_bytes, size);
                    ++fails;
                }
                return;
            }
            ++by_hand;
        }
        for (int b = 0; b < KHDAYS_VRAM_BANKS; ++b) {
            if (banks[b]) {
                io[khdays_vram_cnt_reg[b]] = 0x80;
            }
        }
        control_();
        for (u32 r = 0, done = 0; r < runs; done += n_of[r++]) {
            memcpy(win + 0x06800000u + khdays_vram_bank_offset[bank_of[r]] + at_of[r], new_khdays_window + from + done, n_of[r]);
        }
        for (int b = 0; b < KHDAYS_VRAM_BANKS; ++b) {
            if (banks[b]) {
                io[khdays_vram_cnt_reg[b]] = old[b];
            }
        }
        control_();
    }
}

static void setup(u32 seed)
{
    fewer_remaps = ref_remaps() - new_remaps(); /* the counts run on over the seeds */
    rng_state = 12345u * seed;
    ref_khdays_window = calloc(WINSIZE, 1);
    new_khdays_window = calloc(WINSIZE, 1);
    eag_khdays_window = calloc(WINSIZE, 1);
    ref_khdays_io_host = calloc(0x1000, 1);
    new_khdays_io_host = calloc(0x1000, 1);
    eag_khdays_io_host = calloc(0x1000, 1);
    ref_khdays_hitch_vram_on = 0;
    new_khdays_hitch_vram_on = 1;
    eag_khdays_hitch_vram_on = 0;
    ref_clear_store();
    new_clear_store();
    eag_clear_store();
    ref_khdays_vram_reset();
    new_khdays_vram_reset();
    eag_khdays_vram_reset();
}

static void teardown(void)
{
    free(ref_khdays_window);
    free(new_khdays_window);
    free(eag_khdays_window);
    free(ref_khdays_io_host);
    free(new_khdays_io_host);
    free(eag_khdays_io_host);
}

int main(int argc, char **argv)
{
    const int seeds = argc > 1 ? atoi(argv[1]) : 6;
    const int steps = argc > 2 ? atoi(argv[2]) : 1500;
    const int trips = argc > 3 ? atoi(argv[3]) : 5000;
    unsigned long long total_new[13];
    memset(total_new, 0, sizeof(total_new));
    for (int seed = 1; seed <= seeds && fails == 0; ++seed) {
        setup((u32)seed);
        for (int step = 0; step < steps && fails == 0; ++step) {
            const u32 what = rnd() % 12;
            int full = 0;
            if (what < 5) {
                /* VRAMCNT writes: one to three banks get a new value (valid mostly, bad now and then) */
                const int n = 1 + (int)(rnd() % 3);
                for (int i = 0; i < n; ++i) {
                    const int bank = (int)(rnd() % KHDAYS_VRAM_BANKS);
                    u8 v = (u8)(((rnd() % 10) ? 0x80 : 0) | (rnd() % 5) | ((rnd() % 4) << 3));
                    if (rnd() % 16 == 0) {
                        v = (u8)rnd();
                    }
                    cnt_write(bank, v);
                }
                control();
            } else if (what < 9) {
                const int bank = (int)(rnd() % KHDAYS_VRAM_BANKS);
                const u32 size = khdays_vram_bank_size[bank];
                game_write(bank, rnd() % size, 1 + rnd() % (rnd() % 4 == 0 ? size : 512));
            } else if (what == 9) {
                new_khdays_hitch_vram_on = (int)(rnd() & 1); /* an ab turn */
            } else if (what == 10) {
                new_khdays_vram_materialise_all();
                full = 1;
            } else {
                for (int k = 0; k < 4 && fails == 0; ++k) {
                    upload();
                }
            }
            check(step, full);
        }
        unsigned long long sn[13];
        new_khdays_vram_remap_stats(sn, 1);
        for (int i = 0; i < 13; ++i) {
            total_new[i] += sn[i];
        }
        teardown();
    }
    /* the real pattern: banks A-D and E-G sit in texture / palette slots; a texture upload maps one to
     * the LCDC, writes it, and maps it back, thousands of times; a renderer reads every so often */
    unsigned long long old_stats[13], new_stats[13];
    if (fails == 0) {
        setup(99);
        for (int bank = 0; bank < 7; ++bank) {
            cnt_write(bank, (u8)(0x83 | (bank < 4 ? bank << 3 : 0)));
        }
        control();
        check(-1, 0);
        new_khdays_vram_remap_stats(new_stats, 1); /* count the round trips only */
        eag_khdays_vram_remap_stats(old_stats, 1);
        for (int trip = 0; trip < trips && fails == 0; ++trip) {
            const int bank = (int)(rnd() % 7);
            const u8 tex = (u8)(0x83 | (bank < 4 ? bank << 3 : 0));
            cnt_write(bank, 0x80); /* GX_BeginLoadTex: LCDC */
            control();
            for (int up = 0; up < 3; ++up) {
                game_write(bank, (rnd() % (khdays_vram_bank_size[bank] / 2)), 2048);
            }
            cnt_write(bank, tex); /* GX_EndLoadTex */
            control();
            if (trip % 40 == 0) {
                check(trip, 0);
            }
        }
        new_khdays_vram_remap_stats(new_stats, 1);
        eag_khdays_vram_remap_stats(old_stats, 1);
        new_khdays_vram_materialise_all();
        check(trips, 1);
        printf("hitch_vram_test: real pattern, %d tex<->LCDC round trips (%d remaps): eager copied/cleared %llu MB, "
               "lazy %llu MB (%llu parked round trips, materialised %llu overlap + %llu moved)\n",
               trips, 2 * trips, (old_stats[2] + old_stats[3] + old_stats[4]) >> 20, new_stats[11] >> 20, new_stats[7],
               new_stats[8], new_stats[9]);
        teardown();
    }
    /* the cutscene fade (sd-1215/run57, hitch_vram on: black): a palette bank parked in its LCDC window is
     * written by the CPU while parked (the fade writes the palette back with no VRAMCNT change around it).
     * Hardware drops such a write -- no bank is in that window -- so the bank must keep the bytes it parked
     * with, and the window is put back from them only on the way home */
    if (fails == 0) {
        u8 parked_bytes[512], stray[512];
        unsigned long long sn[13];
        memset(sn, 0, sizeof(sn));
        setup(4242);
        cnt_write(4, 0x83); /* bank E in the TEXPAL slot (mst 3) */
        control();
        cnt_write(4, 0x80); /* the upload maps it to the LCDC */
        control();
        game_write(4, 0, (u32)sizeof(parked_bytes)); /* the palette, written while mapped */
        const u32 home = (u32)(ref_khdays_vram_bank(4) - ref_khdays_window);
        memcpy(parked_bytes, ref_khdays_window + home, sizeof(parked_bytes));
        cnt_write(4, 0x83); /* back to the TEXPAL slot: parked now */
        control();
        check(-20, 0);
        expect(-20, "the bank holds the uploaded palette once parked", new_khdays_vram_bank(4), parked_bytes,
               (u32)sizeof(parked_bytes));
        /* the fade's restore: CPU writes to the old window while the bank sits in the palette slot */
        for (u32 i = 0; i < sizeof(stray); ++i) {
            stray[i] = (u8)rnd();
            ref_khdays_window[home + i] = stray[i];
            new_khdays_window[home + i] = stray[i];
            eag_khdays_window[home + i] = stray[i];
        }
        check(-21, 0);
        expect(-21, "writes to a parked bank's window are dropped (bank)", new_khdays_vram_bank(4), parked_bytes,
               (u32)sizeof(parked_bytes));
        expect(-21, "writes to a parked bank's window are dropped (renderer view)",
               new_khdays_vram_pages()->page[KHDAYS_AREA_TEXPAL][0], parked_bytes, (u32)sizeof(parked_bytes));
        cnt_write(4, 0x80); /* the bank returns to its window */
        control();
        check(-22, 0);
        expect(-22, "the window is restored from store on the way home", new_khdays_window + home, parked_bytes,
               (u32)sizeof(parked_bytes));
        expect(-22, "the bank still holds the palette", new_khdays_vram_bank(4), parked_bytes,
               (u32)sizeof(parked_bytes));
        cnt_write(4, 0x83); /* and to the texture palette again */
        control();
        new_khdays_vram_materialise_all();
        check(-23, 1);
        new_khdays_vram_remap_stats(sn, 0);
        if (sn[12] < sizeof(parked_bytes)) {
            printf("FAIL: the dropped parked-window writes were not counted (%llu bytes)\n", sn[12]);
            ++fails;
        }
        if (fails == 0) {
            printf("hitch_vram_test: parked-window write dropped as hardware does (%llu bytes restored on the "
                   "way home); the bank kept its palette\n",
                   sn[12]);
        }
        teardown();
    }
    if (fails != 0) {
        printf("hitch_vram_test: FAIL (%d differences)\n", fails);
        return 1;
    }
    printf("hitch_vram_test: vram_direct: %d uploads made directly, %d by hand, the same memory as the game's way\n", direct, by_hand);
    if (direct < 100) {
        printf("hitch_vram_test: FAIL (too few direct uploads)\n");
        return 1;
    }
    printf("hitch_vram_test: random: %d seeds x %d steps; remaps %llu, parked round trips %llu, materialised "
           "%llu overlap + %llu moved, %llu KB copied\n",
           seeds, steps, total_new[0], total_new[7], total_new[8], total_new[9], total_new[11] / 1024);
    printf("hitch_vram_test: PASS (every renderer-readable byte and mapped window byte identical at every step; "
           "unmapped windows and store identical after materialise)\n");
    return 0;
}
