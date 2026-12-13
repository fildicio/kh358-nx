/* hitch_vram's host test: runtime/core/vram.c before the lever (ref_, the base commit's file) and after
 * (new_, hitch_vram on) are driven by the same random VRAMCNT writes and game writes into the mapped windows;
 * after every step every window byte, every store byte, the page tables (as place + offset), the dirty bits
 * and the display-remap calls must be identical. PASS exit 0; any difference: FAIL, exit 1. */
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
    void p##khdays_vram_remap_stats(unsigned long long[7], int); \
    int p##remaps(void); \
    const u8 *p##store_bytes(void);
DECL(ref_)
DECL(new_)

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

static int fails;
static void check(int step)
{
    for (size_t r = 0; r < sizeof(regions) / sizeof(regions[0]); ++r) {
        if (memcmp(ref_khdays_window + regions[r].base, new_khdays_window + regions[r].base, regions[r].size) != 0) {
            printf("FAIL step %d: window %08x differs\n", step, regions[r].base);
            ++fails;
        }
    }
    if (memcmp(ref_store_bytes(), new_store_bytes(), KHDAYS_VRAM_TOTAL) != 0) {
        printf("FAIL step %d: store differs\n", step);
        ++fails;
    }
    const KhdaysVramPages *a = ref_khdays_vram_pages(), *b = new_khdays_vram_pages();
    for (int area = 0; area < KHDAYS_AREA_COUNT; ++area) {
        for (int page = 0; page < KHDAYS_AREA_MAX_PAGES; ++page) {
            if (loc(a->page[area][page], ref_khdays_window, ref_store_bytes()) !=
                loc(b->page[area][page], new_khdays_window, new_store_bytes())) {
                printf("FAIL step %d: pages[%d][%d] differ\n", step, area, page);
                ++fails;
            }
            if (ref_khdays_vram_is_dirty(area, page) != new_khdays_vram_is_dirty(area, page)) {
                printf("FAIL step %d: dirty[%d][%d] differs\n", step, area, page);
                ++fails;
            }
        }
    }
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        if (loc(ref_khdays_vram_bank(bank), ref_khdays_window, ref_store_bytes()) !=
            loc(new_khdays_vram_bank(bank), new_khdays_window, new_store_bytes())) {
            printf("FAIL step %d: bank %d memory differs\n", step, bank);
            ++fails;
        }
    }
    if (ref_remaps() != new_remaps()) {
        printf("FAIL step %d: display_vram_remapped calls differ\n", step);
        ++fails;
    }
}

int main(int argc, char **argv)
{
    const int seeds = argc > 1 ? atoi(argv[1]) : 6;
    const int steps = argc > 2 ? atoi(argv[2]) : 1500;
    unsigned long long total_ref[7], total_new[7];
    memset(total_ref, 0, sizeof(total_ref));
    memset(total_new, 0, sizeof(total_new));
    for (int seed = 1; seed <= seeds && fails == 0; ++seed) {
        rng_state = 12345u * (u32)seed;
        ref_khdays_window = calloc(WINSIZE, 1);
        new_khdays_window = calloc(WINSIZE, 1);
        ref_khdays_io_host = calloc(0x1000, 1);
        new_khdays_io_host = calloc(0x1000, 1);
        if (!ref_khdays_window || !new_khdays_window) {
            return 2;
        }
        ref_khdays_hitch_vram_on = 0;
        new_khdays_hitch_vram_on = 1;
        ref_khdays_vram_reset();
        new_khdays_vram_reset();
        for (int step = 0; step < steps && fails == 0; ++step) {
            const u32 what = rnd() % 10;
            if (what < 4) {
                /* VRAMCNT writes: one to three banks get a new value (valid mostly, bad now and then) */
                const int n = 1 + (int)(rnd() % 3);
                for (int i = 0; i < n; ++i) {
                    const int bank = (int)(rnd() % KHDAYS_VRAM_BANKS);
                    u8 v = (u8)(((rnd() % 10) ? 0x80 : 0) | (rnd() % 5) | ((rnd() % 4) << 3));
                    if (rnd() % 16 == 0) {
                        v = (u8)rnd();
                    }
                    ref_khdays_io_host[khdays_vram_cnt_reg[bank]] = v;
                    new_khdays_io_host[khdays_vram_cnt_reg[bank]] = v;
                }
                ref_khdays_vram_control_written();
                new_khdays_vram_control_written();
            } else {
                /* a game write (store, DMA or memset) into a bank's window, where it is mapped */
                const int bank = (int)(rnd() % KHDAYS_VRAM_BANKS);
                const u8 *m = ref_khdays_vram_bank(bank);
                if (m >= ref_khdays_window && m < ref_khdays_window + WINSIZE) {
                    const u32 at = (u32)(m - ref_khdays_window);
                    const u32 size = khdays_vram_bank_size[bank];
                    u32 off = rnd() % size;
                    u32 len = 1 + rnd() % (rnd() % 4 == 0 ? size : 512);
                    if (off + len > size) {
                        len = size - off;
                    }
                    for (u32 i = 0; i < len; ++i) {
                        const u8 byte = (u8)rnd();
                        ref_khdays_window[at + off + i] = byte;
                        new_khdays_window[at + off + i] = byte;
                    }
                    ref_khdays_vram_mark_range_dirty(at + off, len);
                    new_khdays_vram_mark_range_dirty(at + off, len);
                }
            }
            check(step);
        }
        unsigned long long sr[7], sn[7];
        ref_khdays_vram_remap_stats(sr, 1);
        new_khdays_vram_remap_stats(sn, 1);
        for (int i = 0; i < 6; ++i) {
            total_ref[i] += sr[i];
            total_new[i] += sn[i];
        }
        free(ref_khdays_window);
        free(new_khdays_window);
        free(ref_khdays_io_host);
        free(new_khdays_io_host);
    }
    if (fails != 0) {
        printf("hitch_vram_test: FAIL (%d differences)\n", fails);
        return 1;
    }
    printf("hitch_vram_test: %d seeds x %d steps; remaps %llu; bytes cleared %llu, loaded %llu "
           "(base file: all of each bank), left out %llu\n",
           seeds, steps, total_new[0], total_new[3], total_new[4], total_new[5]);
    printf("hitch_vram_test: PASS (every window byte, store byte, page table, dirty bit identical at every step)\n");
    return 0;
}
