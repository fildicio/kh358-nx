/* The DS's nine VRAM banks (GBATEK, "DS Memory Control - VRAM"). A bank the ARM9 sees (LCDC, a BG or
 * OBJ window) lives in that window of the address space, so stores and DMA reach it directly; one it
 * does not see lives in `store`. When VRAMCNT changes a mapping the contents move: the visible banks
 * saved, their old windows cleared (no bank reads zero), the banks loaded into their new windows. The
 * display reads through page tables to wherever each bank lives.
 *
 * LAZY VRAM (hitch_vram on). The game maps a bank to a texture or palette slot (no ARM9 window) and back
 * to the LCDC around every texture upload, thousands of times a minute; saving, clearing and loading the
 * whole bank each time is ~500 MB of copying. So a bank that leaves a CPU window for a place with no
 * window is "parked": its bytes are saved to `store` once (the window kept, not cleared) and the window is
 * left as the bank's fast way home. bank_memory() returns `store` while the bank is parked, so a store to
 * that window is dropped -- as on hardware, where no bank is mapped there and writes go nowhere (the
 * cutscene fades write a palette window with no VRAMCNT change around it; keeping the parked window live
 * fed their darkened bytes back into the bank and blacked out the 3D, sd-1215/run57). Coming back to the
 * same window compares it with `store` and copies nothing when they match (the common case); when they do
 * not, the window was written while the bank was parked and is restored from `store`, the write not
 * counted. The bytes are only moved (saved to store, the window cleared) when the window is needed:
 * another bank is mapped over a byte of it, the bank is mapped to a different window, or hitch_vram goes
 * off (khdays_vram_materialise_all). INVARIANT: a parked window shares no byte with any mapped or parked
 * window of another bank; a window that is neither mapped nor parked reads zero; `store` holds the bytes
 * of every bank that is not mapped to a window (parked banks included, since the park saves them there).
 * THE ONE DIFFERENCE from hardware left: an ARM9 read of a parked window sees the bank's kept copy instead
 * of open bus. NitroSDK does not read an unmapped LCDC/BG/OBJ window, so the game does not do this
 * (assumed); every port reader goes through khdays_vram_bank()/khdays_vram_pages(), which return `store`
 * for a parked bank. */
#include "vram.h"
#include "io.h"
#include "window.h"
#include "../display/display.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

/* hitch_vram (profile_switch.c's setting, ab: compose2d's turn): 1 = lazy VRAM (see the top of the file);
 * 0 = every moving bank saved, cleared, loaded. Going 1 -> 0 materialises the parked banks at the next remap
 * (control_written) -- not from the setter's thread, which is not the game's. */
volatile int khdays_hitch_vram_on;

/* The remap's own census (logged every 300 frames by compose2d): calls that moved a bank, banks moved,
 * bytes saved to store / cleared / loaded, bytes the hitch_vram path left out, nanoseconds spent. */
static void rebuild_pages(void);
static unsigned long long stat_remaps, stat_banks, stat_saved, stat_cleared, stat_loaded, stat_skipped, stat_ns;
/* lazy VRAM: round trips home (the park's save is the only copy), parked banks materialised (a mapping
 * over their window / a move to another window / hitch_vram turned off), and writes to a parked window
 * dropped (the window restored from store on the way home) */
static unsigned long long stat_trips, stat_mat_overlap, stat_mat_move, stat_mat_flip, stat_parked_writes_dropped;

static unsigned long long stat_uploads, stat_upload_bytes; /* khdays_vram_upload */

static unsigned long long now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000000ull + (unsigned long long)ts.tv_nsec;
}

void khdays_vram_remap_stats(unsigned long long out[13], int reset)
{
    out[7] = stat_trips;
    out[8] = stat_mat_overlap;
    out[9] = stat_mat_move;
    out[10] = stat_mat_flip;
    out[11] = stat_saved + stat_cleared + stat_loaded + stat_parked_writes_dropped; /* bytes copied or cleared */
    out[12] = stat_parked_writes_dropped;
    out[0] = stat_remaps;
    out[1] = stat_banks;
    out[2] = stat_saved;
    out[3] = stat_cleared;
    out[4] = stat_loaded;
    out[5] = stat_skipped;
    out[6] = stat_ns;
    if (reset) {
        stat_remaps = stat_banks = stat_saved = stat_cleared = stat_loaded = stat_skipped = stat_ns = 0;
        stat_trips = stat_mat_overlap = stat_mat_move = stat_mat_flip = stat_parked_writes_dropped = 0;
    }
}

static u8 store[KHDAYS_VRAM_TOTAL];
static u8 current[KHDAYS_VRAM_BANKS]; /* the VRAMCNT values in effect */
static KhdaysBankPlace place[KHDAYS_VRAM_BANKS];
static u32 parked[KHDAYS_VRAM_BANKS]; /* the ARM9 window a bank not mapped to one still lives in (0: not parked) */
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

/* The ARM9 window a bank's bytes are in: its mapping's, or the one it is parked in (0: in store). */
static u32 home_cpu(int bank)
{
    return place[bank].cpu != 0 ? place[bank].cpu : parked[bank];
}

static u8 *bank_memory(int bank)
{
    const u32 home = home_cpu(bank);
    /* a parked bank's bytes are store's (saved at the park): its window is only a kept copy, and stores to
     * it while the bank is parked must not reach the bank, as on hardware */
    return home != 0 && parked[bank] == 0 ? (u8 *)KHDAYS_W(home) : store + khdays_vram_bank_offset[bank];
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
    memset(parked, 0, sizeof(parked)); /* as the windows' stale bytes, which the eager code also left */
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

/* Clear every parked bank's window: the state the eager code is in. The bytes are already in `store` since
 * the park, so nothing is saved here -- a write to the window while the bank was parked never counted. */
void khdays_vram_materialise_all(void)
{
    int any = 0;
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        if (parked[bank] == 0) {
            continue;
        }
        memset((void *)KHDAYS_W(parked[bank]), 0, khdays_vram_bank_size[bank]);
        stat_cleared += khdays_vram_bank_size[bank];
        parked[bank] = 0;
        ++stat_mat_flip;
        any = 1;
    }
    if (any) {
        rebuild_pages();
    }
}

enum { WAY_GENERAL, WAY_STAY, WAY_PARK };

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
    const int lazy = khdays_hitch_vram_on;
    if (!lazy) {
        khdays_vram_materialise_all(); /* hitch_vram turned off: start from the eager code's exact state */
    }
    /* VRAM remapping invalidates all dirty tracking. */
    khdays_vram_clear_all_dirty();
    khdays_display_vram_remapped(); /* Force full tracking on next frame. */
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        valid[bank] = khdays_vram_place(bank, next[bank], &to[bank]);
    }
    /* Only the banks whose control changed move -- and, so the result is what saving, clearing and loading
     * every bank gives, each bank whose window (where its bytes are now: mapped or parked) shares bytes
     * with a moving bank's old or new window (cleared or loaded over), until no more join. A parked bank
     * that joins is thereby materialised. */
    for (unsigned grown = moved;; moved = grown) {
        for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
            if (grown & (1u << bank)) {
                continue;
            }
            for (int m = 0; m < KHDAYS_VRAM_BANKS; ++m) {
                if ((moved & (1u << m)) && (windows_overlap(bank, home_cpu(bank), m, home_cpu(m)) ||
                                            windows_overlap(bank, home_cpu(bank), m, to[m].cpu))) {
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
    /* How each moving bank moves. A bank whose bytes are in a window and which shares no byte with another
     * moving bank's old or new window is "alone": it STAYs (to the same window: nothing to copy; a parked
     * bank returns home) or is PARKed (to a place without a window: bytes left where they are). Anything
     * else is GENERAL: saved to store, its old window cleared (except bytes a general bank's new window
     * covers: the load overwrites them), loaded into its new window. */
    int way[KHDAYS_VRAM_BANKS];
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        way[bank] = WAY_GENERAL;
        if (!(moved & (1u << bank)) || !lazy || home_cpu(bank) == 0 || (to[bank].cpu != home_cpu(bank) && to[bank].cpu != 0)) {
            continue;
        }
        int alone = 1;
        for (int m = 0; m < KHDAYS_VRAM_BANKS && alone; ++m) {
            if (m != bank && (moved & (1u << m)) &&
                (windows_overlap(bank, home_cpu(bank), m, home_cpu(m)) ||
                 windows_overlap(bank, home_cpu(bank), m, to[m].cpu))) {
                alone = 0;
            }
        }
        if (alone) {
            way[bank] = to[bank].cpu != 0 ? WAY_STAY : WAY_PARK;
        }
    }
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        if (!(moved & (1u << bank))) {
            continue;
        }
        ++stat_banks;
        if (way[bank] == WAY_GENERAL && parked[bank] != 0) {
            /* materialised: because another window is mapped over it (not alone) or it moves elsewhere */
            if (to[bank].cpu != 0 && to[bank].cpu != parked[bank]) {
                ++stat_mat_move;
            } else {
                ++stat_mat_overlap;
            }
        } else if (way[bank] == WAY_STAY && parked[bank] != 0) {
            ++stat_trips;
        }
        if (way[bank] != WAY_GENERAL) {
            stat_skipped += khdays_vram_bank_size[bank];
        }
    }
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        if (!(moved & (1u << bank))) {
            continue;
        }
        const u32 size = khdays_vram_bank_size[bank], offset = khdays_vram_bank_offset[bank];
        if (parked[bank] != 0) {
            /* the bytes went to `store` when the bank parked (the branch below), so a store to the window
             * while it was parked changed nothing of the bank. A bank returning to its own window puts the
             * window back from `store`, but only when something did write it */
            if (way[bank] == WAY_STAY && memcmp((const void *)KHDAYS_W(home_cpu(bank)), store + offset, size) != 0) {
                memcpy((void *)KHDAYS_W(home_cpu(bank)), store + offset, size);
                stat_parked_writes_dropped += size;
            }
        } else if ((way[bank] == WAY_GENERAL || way[bank] == WAY_PARK) && home_cpu(bank) != 0) {
            /* saved to store: the general move clears and reloads around it, a park leaves the window as
             * the bank's fast way home (bank_memory() reads `store` from now on) */
            memcpy(store + offset, (const void *)KHDAYS_W(home_cpu(bank)), size);
            stat_saved += size;
        }
    }
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        if (!((moved & (1u << bank)) && way[bank] == WAY_GENERAL && home_cpu(bank) != 0)) {
            continue;
        }
        const u32 size = khdays_vram_bank_size[bank];
        u32 pos = home_cpu(bank);
        const u32 end = pos + size;
        while (pos < end) {
            u32 next_at = end; /* the next byte a covering window starts at, or the end */
            u32 covered_to = 0;
            for (int m = 0; m < KHDAYS_VRAM_BANKS && lazy; ++m) {
                if (!(moved & (1u << m)) || way[m] != WAY_GENERAL || to[m].cpu == 0) {
                    continue;
                }
                const u32 lo = to[m].cpu, hi = to[m].cpu + khdays_vram_bank_size[m];
                if (lo <= pos && pos < hi) {
                    if (hi > covered_to) {
                        covered_to = hi;
                    }
                } else if (lo > pos && lo < next_at) {
                    next_at = lo;
                }
            }
            if (covered_to != 0) {
                stat_skipped += (covered_to < end ? covered_to : end) - pos;
                pos = covered_to;
            } else {
                memset((void *)KHDAYS_W(pos), 0, next_at - pos);
                stat_cleared += next_at - pos;
                pos = next_at;
            }
        }
    }
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        if (!(moved & (1u << bank))) {
            continue;
        }
        const u32 home = home_cpu(bank);
        current[bank] = next[bank];
        place[bank] = to[bank];
        parked[bank] = way[bank] == WAY_PARK ? home : 0;
        if (!valid[bank]) {
            fprintf(stderr,
                    "vram: bank %c control 0x%02x is not a mapping GBATEK lists; "
                    "the bank is left unmapped\n",
                    'A' + bank, next[bank]);
        }
    }
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        if ((moved & (1u << bank)) && way[bank] == WAY_GENERAL && place[bank].cpu != 0) {
            memcpy((void *)KHDAYS_W(place[bank].cpu), store + khdays_vram_bank_offset[bank],
                   khdays_vram_bank_size[bank]);
            stat_loaded += khdays_vram_bank_size[bank];
        }
    }
    rebuild_pages();
    ++stat_remaps;
    stat_ns += now_ns() - t0;
}

/* The bank whose `store` bytes `at` is in, and where in it; -1: not store's (a mapped window's, or no bank). */
static int stored_bank(const u8 *at, u32 *offset)
{
    if (at == NULL || (uintptr_t)at < (uintptr_t)store || (uintptr_t)at >= (uintptr_t)store + sizeof(store)) {
        return -1;
    }
    const u32 from = (u32)(at - store);
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        if (from - khdays_vram_bank_offset[bank] < khdays_vram_bank_size[bank]) {
            *offset = from - khdays_vram_bank_offset[bank];
            return bank;
        }
    }
    return -1;
}

int khdays_vram_upload(int area, u32 offset, u32 source, u32 size, void (*moved)(u32 source, int bank, u32 at, u32 n))
{
    const u32 room = khdays_vram_area_size[area];
    if (size == 0 || ((offset | size | source) & 3u) != 0 || offset >= room || size > room - offset) {
        return 0;
    }
    for (u32 page = offset / KHDAYS_VRAM_PAGE; page <= (offset + size - 1) / KHDAYS_VRAM_PAGE; ++page) {
        u32 at;
        if (stored_bank(pages.page[area][page], &at) < 0) {
            return 0; /* nothing written yet: the game's own way does it all */
        }
    }
    /* what a remap says of the display's kept state, as the two the game's way makes */
    khdays_vram_clear_all_dirty();
    khdays_display_vram_remapped();
    for (u32 done = 0; done < size;) {
        const u32 in = (offset + done) % KHDAYS_VRAM_PAGE;
        const u32 n = size - done < KHDAYS_VRAM_PAGE - in ? size - done : KHDAYS_VRAM_PAGE - in;
        u8 *to = pages.page[area][(offset + done) / KHDAYS_VRAM_PAGE] + in;
        u32 at = 0;
        const int bank = stored_bank(to, &at);
        moved(source + done, bank, at, n);
        memcpy(to, KHDAYS_W(source + done), n);
        if (parked[bank] != 0) { /* its kept window too: what the bank's trip there would have left */
            memcpy((void *)KHDAYS_W(parked[bank] + at), KHDAYS_W(source + done), n);
        }
        done += n;
    }
    ++stat_uploads;
    stat_upload_bytes += size;
    return 1;
}

void khdays_vram_upload_stats(unsigned long long out[2], int reset)
{
    out[0] = stat_uploads;
    out[1] = stat_upload_bytes;
    if (reset) {
        stat_uploads = stat_upload_bytes = 0;
    }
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
