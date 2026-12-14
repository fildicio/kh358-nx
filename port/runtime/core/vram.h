/* The VRAM banks behind the ARM9's VRAM windows (vram.c). */
#ifndef KHDAYS_VRAM_H
#define KHDAYS_VRAM_H

#include "../../gpu/vram_map.h"
#include "../../hal/hal.h"

/* Every bank disabled, as at power-on. */
void khdays_vram_reset(void);

/* After a write to VRAMCNT_A-I (0x04000240-0x04000249): move the banks whose
 * mapping changed. */
void khdays_vram_control_written(void);

/* The remap census: out = {remaps, banks moved, bytes saved to store, cleared, loaded, left out by
 * hitch_vram, nanoseconds, parked round trips (one save each), parked banks materialised because another
 * bank was mapped over them / because they moved to another window / because hitch_vram went off, bytes
 * actually copied or cleared, bytes of writes to a parked window dropped (restored from store)}; reset != 0
 * zeroes it. */
void khdays_vram_remap_stats(unsigned long long out[13], int reset);

/* Lazy VRAM (hitch_vram on) leaves a bank that left a CPU window for a window-less place parked in that
 * window; this clears every parked window (the eager state). The bank's bytes are already in store. */
void khdays_vram_materialise_all(void);

/* What the display hardware reads (the page tables of the current mapping). */
const KhdaysVramPages *khdays_vram_pages(void);

/* Where bank `bank` (0 = A) holds its contents now. */
const u8 *khdays_vram_bank(int bank);

/* The same, for the display capture, which writes into the bank. */
u8 *khdays_vram_bank_written(int bank);

/* Dirty page tracking: mark a page as modified when written to. */
void khdays_vram_mark_dirty(int area, int page);

/* Check if a page is dirty (modified since last clear). */
int khdays_vram_is_dirty(int area, int page);

/* Clear dirty flag for a page (called after tracking). */
void khdays_vram_clear_dirty(int area, int page);

/* Clear all dirty flags (called on VRAM remap). */
void khdays_vram_clear_all_dirty(void);

/* Mark all pages dirty (conservative fallback until write hooks are implemented). */
void khdays_vram_mark_all_dirty(void);

/* Mark pages dirty for a memory range written by DMA or CPU.
 * Called after DMA transfers or bulk memory writes to VRAM.
 * `dest` is the DS address, `size` is the byte count. */
void khdays_vram_mark_range_dirty(u32 dest, u32 size);

#endif
