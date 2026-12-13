/* The DS's nine VRAM banks (GBATEK, "DS Memory Control - VRAM"). A bank the ARM9 sees (LCDC, a BG or
 * OBJ window) lives in that window of the address space, so stores and DMA reach it directly; one it
 * does not see lives in `store`. When VRAMCNT changes a mapping the contents move: the visible banks
 * saved, their old windows cleared (no bank reads zero), the banks loaded into their new windows. The
 * display reads through page tables to wherever each bank lives. */
#include "vram.h"
#include "io.h"
#include "window.h"
#include "../display/display.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

/* hitch_vram (profile_switch.c's setting, ab: compose2d's turn): 1 = the remap skips the clears and the
 * reloads whose result cannot differ (see control_written); 0 = every moving bank saved, cleared, loaded. */
volatile int khdays_hitch_vram_on;

/* The remap's own census (logged every 300 frames by compose2d): calls that moved a bank, banks moved,
 * bytes saved to store / cleared / loaded, bytes the hitch_vram path left out, nanoseconds spent. */
static unsigned long long stat_remaps, stat_banks, stat_saved, stat_cleared, stat_loaded, stat_skipped, stat_ns;

static unsigned long long now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000000ull + (unsigned long long)ts.tv_nsec;
}

void khdays_vram_remap_stats(unsigned long long out[7], int reset)
{
    out[0] = stat_remaps;
    out[1] = stat_banks;
    out[2] = stat_saved;
    out[3] = stat_cleared;
    out[4] = stat_loaded;
    out[5] = stat_skipped;
    out[6] = stat_ns;
    if (reset) {
        stat_remaps = stat_banks = stat_saved = stat_cleared = stat_loaded = stat_skipped = stat_ns = 0;
    }
}

static u8 store[KHDAYS_VRAM_TOTAL];
static u8 current[KHDAYS_VRAM_BANKS]; /* the VRAMCNT values in effect */
static KhdaysBankPlace place[KHDAYS_VRAM_BANKS];
static KhdaysVramPages pages;

/* Dirty page tracking: one bit per page, set on write, cleared after tracking. */
#define DIRTY_BITS_PER_WORD 32
#define DIRTY_WORDS ((KHDAYS_AREA_COUNT * KHDAYS_AREA_MAX_PAGES + DIRTY_BITS_PER_WORD - 1) / DIRTY_BITS_PER_WORD)
static uint32_t dirty_pages[DIRTY_WORDS];

static inline int dirty_index(int area, int page)
{
    return area * KHDAYS_AREA_MAX_PAGES + page;
}

void khdays_vram_mark_dirty(int area, int page)
{
    if (area < 0 || area >= KHDAYS_AREA_COUNT || page < 0 || page >= KHDAYS_AREA_MAX_PAGES) {
        return;
    }
    const int idx = dirty_index(area, page);
    dirty_pages[idx / DIRTY_BITS_PER_WORD] |= (1u << (idx % DIRTY_BITS_PER_WORD));
}

int khdays_vram_is_dirty(int area, int page)
{
    if (area < 0 || area >= KHDAYS_AREA_COUNT || page < 0 || page >= KHDAYS_AREA_MAX_PAGES) {
        return 0;
    }
    const int idx = dirty_index(area, page);
    return (dirty_pages[idx / DIRTY_BITS_PER_WORD] & (1u << (idx % DIRTY_BITS_PER_WORD))) != 0;
}

void khdays_vram_clear_dirty(int area, int page)
{
    if (area < 0 || area >= KHDAYS_AREA_COUNT || page < 0 || page >= KHDAYS_AREA_MAX_PAGES) {
        return;
    }
    const int idx = dirty_index(area, page);
    dirty_pages[idx / DIRTY_BITS_PER_WORD] &= ~(1u << (idx % DIRTY_BITS_PER_WORD));
}

void khdays_vram_clear_all_dirty(void)
{
    memset(dirty_pages, 0, sizeof(dirty_pages));
}

void khdays_vram_mark_all_dirty(void)
{
    memset(dirty_pages, 0xFF, sizeof(dirty_pages));
}

void khdays_vram_mark_range_dirty(u32 dest, u32 size)
{
    /* Map CPU address ranges to VRAM areas and mark affected pages dirty.
     * The DS VRAM windows (GBATEK):
     *   0x06000000-0x061fffff: Engine A BG (512 KB) + Engine B BG (128 KB at 0x06200000)
     *   0x06200000-0x063fffff: Engine B BG (128 KB)
     *   0x06400000-0x065fffff: Engine A OBJ (256 KB)
     *   0x06600000-0x067fffff: Engine B OBJ (128 KB)
     *   0x06800000-0x0689ffff: LCDC (not tracked by display capture)
     */
    
    struct {
        u32 base;
        u32 size;
        int area;
    } windows[] = {
        {0x06000000, 0x80000, KHDAYS_AREA_ABG},   /* Engine A BG: 512 KB */
        {0x06200000, 0x20000, KHDAYS_AREA_BBG},   /* Engine B BG: 128 KB */
        {0x06400000, 0x40000, KHDAYS_AREA_AOBJ},  /* Engine A OBJ: 256 KB */
        {0x06600000, 0x20000, KHDAYS_AREA_BOBJ},  /* Engine B OBJ: 128 KB */
    };
    
    for (int i = 0; i < 4; ++i) {
        const u32 win_start = windows[i].base;
        const u32 win_end = win_start + windows[i].size;
        const int area = windows[i].area;
        
        /* Check if [dest, dest+size) overlaps [win_start, win_end). */
        if (dest >= win_end || dest + size <= win_start) {
            continue;
        }
        
        /* Calculate the page range that was written. */
        const u32 write_start = dest < win_start ? win_start : dest;
        const u32 write_end = dest + size > win_end ? win_end : dest + size;
        const int first_page = (write_start - win_start) / KHDAYS_VRAM_PAGE;
        const int last_page = (write_end - 1 - win_start) / KHDAYS_VRAM_PAGE;
        
        for (int page = first_page; page <= last_page; ++page) {
            khdays_vram_mark_dirty(area, page);
        }
    }
}

static u8 *bank_memory(int bank)
{
    return place[bank].cpu != 0 ? (u8 *)KHDAYS_W(place[bank].cpu) : store + khdays_vram_bank_offset[bank];
}

static void rebuild_pages(void)
{
    u8 *memory[KHDAYS_VRAM_BANKS];
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        memory[bank] = bank_memory(bank);
    }
    if (khdays_vram_build_pages(current, memory, &pages) != 0) {
        static int said;
        if (!said) {
            said = 1;
            fprintf(stderr, "vram: two banks mapped to the same place (the hardware ORs their "
                            "reads; here the later bank wins)\n");
        }
    }
}

void khdays_vram_reset(void)
{
    memset(current, 0, sizeof(current));
    memset(place, 0, sizeof(place));
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        place[bank].area = -1;
    }
    rebuild_pages();
}

/* Whether bank a's ARM9 window at `pa` and bank b's at `pb` share a byte (0 addresses: no window). */
static int windows_overlap(int a, u32 pa, int b, u32 pb)
{
    return pa != 0 && pb != 0 && pa < pb + khdays_vram_bank_size[b] && pb < pa + khdays_vram_bank_size[a];
}

void khdays_vram_control_written(void)
{
    u8 next[KHDAYS_VRAM_BANKS];
    KhdaysBankPlace to[KHDAYS_VRAM_BANKS];
    int valid[KHDAYS_VRAM_BANKS];
    unsigned moved = 0;
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        next[bank] = IO8(khdays_vram_cnt_reg[bank]);
        if (next[bank] != current[bank]) {
            moved |= 1u << bank;
        }
    }
    if (moved == 0) {
        return;
    }
    /* VRAM remapping invalidates all dirty tracking. */
    khdays_vram_clear_all_dirty();
    khdays_display_vram_remapped(); /* Force full tracking on next frame. */
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        valid[bank] = khdays_vram_place(bank, next[bank], &to[bank]);
    }
    /* Only the banks whose control changed move -- and, so the result is what saving, clearing and loading
     * every bank gives, each bank whose window shares bytes with a moving bank's old or new window (cleared
     * or loaded over), until no more join. A texture upload's LCDC swaps then copy one bank, not all. */
    for (unsigned grown = moved;; moved = grown) {
        for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
            if (grown & (1u << bank)) {
                continue;
            }
            for (int m = 0; m < KHDAYS_VRAM_BANKS; ++m) {
                if ((moved & (1u << m)) && (windows_overlap(bank, place[bank].cpu, m, place[m].cpu) ||
                                            windows_overlap(bank, place[bank].cpu, m, to[m].cpu))) {
                    grown |= 1u << bank;
                    break;
                }
            }
        }
        if (grown == moved) {
            break;
        }
    }
    const unsigned long long t0 = now_ns();
    const int hitch = khdays_hitch_vram_on;
    /* hitch_vram, what is left out and why the bytes cannot differ:
     *  - a bank whose window stays where it is and shares no byte with another moving bank's old or new
     *    window: its save to store stays (store is read back), but clearing the window and copying the
     *    same bytes back is a no-op, so both go;
     *  - a cleared old window's bytes that a moving bank's new window covers: the load below overwrites
     *    every one of them (loads run after all clears, whole bank each), so clearing them first is dead. */
    unsigned still = 0;
    if (hitch) {
        for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
            if (!(moved & (1u << bank)) || place[bank].cpu == 0 || place[bank].cpu != to[bank].cpu) {
                continue;
            }
            int alone = 1;
            for (int m = 0; m < KHDAYS_VRAM_BANKS && alone; ++m) {
                if (m != bank && (moved & (1u << m)) &&
                    (windows_overlap(bank, place[bank].cpu, m, place[m].cpu) ||
                     windows_overlap(bank, place[bank].cpu, m, to[m].cpu))) {
                    alone = 0;
                }
            }
            if (alone) {
                still |= 1u << bank;
            }
        }
    }
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        if ((moved & (1u << bank)) && place[bank].cpu != 0) {
            memcpy(store + khdays_vram_bank_offset[bank], (const void *)KHDAYS_W(place[bank].cpu),
                   khdays_vram_bank_size[bank]);
            stat_saved += khdays_vram_bank_size[bank];
        }
        if (moved & (1u << bank)) {
            ++stat_banks;
        }
    }
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        if (!((moved & (1u << bank)) && place[bank].cpu != 0)) {
            continue;
        }
        const u32 size = khdays_vram_bank_size[bank];
        if (!hitch) {
            memset((void *)KHDAYS_W(place[bank].cpu), 0, size);
            stat_cleared += size;
            continue;
        }
        if (still & (1u << bank)) {
            stat_skipped += size;
            continue;
        }
        u32 pos = place[bank].cpu;
        const u32 end = pos + size;
        while (pos < end) {
            u32 next = end; /* the next byte a covering window starts at, or the end */
            u32 covered_to = 0;
            for (int m = 0; m < KHDAYS_VRAM_BANKS; ++m) {
                if (!(moved & (1u << m)) || to[m].cpu == 0) {
                    continue;
                }
                const u32 lo = to[m].cpu, hi = to[m].cpu + khdays_vram_bank_size[m];
                if (lo <= pos && pos < hi) {
                    if (hi > covered_to) {
                        covered_to = hi;
                    }
                } else if (lo > pos && lo < next) {
                    next = lo;
                }
            }
            if (covered_to != 0) {
                stat_skipped += (covered_to < end ? covered_to : end) - pos;
                pos = covered_to;
            } else {
                memset((void *)KHDAYS_W(pos), 0, next - pos);
                stat_cleared += next - pos;
                pos = next;
            }
        }
    }
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        if (!(moved & (1u << bank))) {
            continue;
        }
        current[bank] = next[bank];
        place[bank] = to[bank];
        if (!valid[bank]) {
            fprintf(stderr,
                    "vram: bank %c control 0x%02x is not a mapping GBATEK lists; "
                    "the bank is left unmapped\n",
                    'A' + bank, next[bank]);
        }
    }
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        if ((moved & (1u << bank)) && place[bank].cpu != 0) {
            if (still & (1u << bank)) {
                stat_skipped += khdays_vram_bank_size[bank];
                continue;
            }
            memcpy((void *)KHDAYS_W(place[bank].cpu), store + khdays_vram_bank_offset[bank],
                   khdays_vram_bank_size[bank]);
            stat_loaded += khdays_vram_bank_size[bank];
        }
    }
    rebuild_pages();
    ++stat_remaps;
    stat_ns += now_ns() - t0;
}

const KhdaysVramPages *khdays_vram_pages(void)
{
    return &pages;
}

const u8 *khdays_vram_bank(int bank)
{
    return bank_memory(bank);
}

u8 *khdays_vram_bank_written(int bank)
{
    return bank_memory(bank);
}
