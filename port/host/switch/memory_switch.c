/* The DS's ARM9 address space in the game's memory window (window.h), on the Switch: one flat
 * mapping, every region at the window's start plus its DS address, instead of the PC's 64 KB
 * VirtualAlloc placeholders. The Switch has no partial commits and no userland page faults to
 * commit through, and does not need them: its memory is demand-paged, so a region the game never
 * touches costs nothing physical, and the whole window can be one allocation.
 *
 * What that gives up, said plainly:
 *  - no guard pages (a stack overflow runs into the next stack's granule, not a fault) -- a
 *    diagnostics gap the PC has, harmless to gameplay;
 *  - an access at a raw DS address (0x02xxxxxx) is a bare data abort, not the io_guard's named
 *    stop -- every access the rewrite missed was a stop on the PC; none remain in practice,
 *    and the guard (io_guard.c) needs Windows' exception handling to work at all;
 *  - khdays_heaps_touched says every granule has memory (the window is flat): the scripts'
 *    "untouched" query answers from the real bytes, which are zero until written, as the PC's.
 * The map itself -- which region is where -- is docs/PLATFORM.md, "Memory". */
#include "../../runtime/core/game_heap.h"
#include "../../runtime/core/io.h"
#include "../../runtime/core/runtime.h"
#include "../../runtime/core/session_log.h"
#include "../../runtime/core/window.h"
#include "../../host/app/context.h"
#include "../../sound/snd7_native.h"
#include "khdays_data_area.h" /* the window's areas above the DS's ranges (build/port/gen-nx) */

#include <stdio.h>
#include <stdlib.h>
/* memalign's declaration: newlib keeps it in malloc.h, not stdlib.h. Without it the call is an
 * implicit one, int-typed: the returned heap pointer (above 4 GiB here) is read sign-extended
 * from its low half, and the first memset below aborts on the bogus window. */
#include <malloc.h>
#include <string.h>

#define GRANULE 0x10000u

/* The stacks area: 256 MB, each stack after a granule the next stack starts above. */
#define STACKS_BASE 0x0c000000u
#define STACKS_SIZE 0x10000000u

_Static_assert(STACKS_BASE + STACKS_SIZE <= KHDAYS_HEAPS_BASE, "the stacks area runs into the game's heaps");

/* The window: from reference 0 to the heaps' end, one allocation. The PC reserves the whole
 * 2 GiB sparsely; the Switch's window.h halves the heaps' end (its physical memory is not the
 * PC's to spare, and no game or mod has come near that much). */
#define WINDOW_SIZE ((size_t)KHDAYS_HEAPS_END)

/* The host address of a DS address (window.h's W). */
static unsigned char *at(unsigned address)
{
    return khdays_window + address;
}

/* The registers' own memory (io_regs.c), in the window at KHDAYS_IO_VIEW. */
u8 *khdays_io_host;
u8 *khdays_io2_host;

/* The contexts' stacks (host/app/context.h), from the stacks area; a stack given back is used
 * again for one of its size. The granule below each stack is a guard on the PC; here it is
 * zero-filled memory the next stack starts above, so a runaway stack has no stop. */
static unsigned stacks_next = STACKS_BASE;
static struct {
    unsigned address;
    size_t size;
} *returned;
static size_t returned_count, returned_room;

static void *window_stack(size_t size)
{
    const unsigned rounded = (unsigned)((size + GRANULE - 1) & ~(size_t)(GRANULE - 1));
    unsigned address;
    for (size_t i = 0; i < returned_count; ++i) {
        if (returned[i].size == rounded) {
            address = returned[i].address;
            returned[i] = returned[--returned_count];
            memset(at(address), 0, rounded); /* a stack given back starts on zero, as a new one */
            return at(address);
        }
    }
    if ((size_t)stacks_next + GRANULE + rounded > (size_t)STACKS_BASE + STACKS_SIZE) {
        fprintf(stderr, "memory map: the window's stacks area (0x%x bytes from 0x%08x) is full\n", STACKS_SIZE,
                STACKS_BASE);
        return NULL;
    }
    address = stacks_next + GRANULE; /* the granule under it stays unclaimed (a guard on the PC) */
    stacks_next = address + rounded;
    return at(address);
}

static void window_stack_release(void *stack, size_t size)
{
    if (returned_count == returned_room) {
        const size_t room = returned_room ? returned_room * 2 : 16;
        void *grown = realloc(returned, room * sizeof(*returned));
        if (grown == NULL) {
            return; /* kept, never used again */
        }
        returned = grown;
        returned_room = room;
    }
    returned[returned_count].address = (unsigned)((unsigned char *)stack - khdays_window);
    returned[returned_count].size = (size + GRANULE - 1) & ~(size_t)(GRANULE - 1);
    ++returned_count;
}

/* The game's heaps: the PC commits each granule as the game first touches it; here the whole
 * region is the window's, and zero until written. */
static volatile unsigned long long heaps_committed_bytes;

unsigned long long khdays_heaps_committed(void)
{
    return heaps_committed_bytes;
}

int khdays_heaps_touched(KhdaysRef reference, unsigned *rest)
{
    const unsigned offset = reference - KHDAYS_HEAPS_BASE;
    *rest = GRANULE - offset % GRANULE;
    return 1; /* the window is flat: every granule has memory (zero until the game writes it) */
}

void khdays_heaps_reset(void)
{
    /* What the PC reaches by decommitting: the heaps start on zero memory again. The Switch's
     * pages are physical once written, so this really zeroes the two heaps' spans (a console
     * reset is the only caller). */
    memset(at(KHDAYS_HEAPS_BASE), 0, KHDAYS_MAIN_HEAP_END - KHDAYS_HEAPS_BASE);
    memset(at(KHDAYS_MAIN_HEAP_END), 0, KHDAYS_HEAPS_END - KHDAYS_MAIN_HEAP_END);
}

int khdays_memory_map(void)
{
    /* One allocation for the whole window. The Switch's loader gives an NRO the memory it was
     * launched with: full-memory mode (hbmenu's title takeover) has room; applet mode does not,
     * and the game is told to be started the first way. */
    khdays_window = (unsigned char *)memalign(GRANULE, WINDOW_SIZE);
    if (khdays_window == NULL) {
        fprintf(stderr,
                "memory map: no room for the game's memory (0x%llx bytes; start the port in full-memory "
                "mode: hbmenu's title takeover, not applet mode)\n",
                (unsigned long long)WINDOW_SIZE);
        return 0;
    }
    /* No clearing of the whole window: the console's memory is demand-paged, so a page never
     * touched costs nothing physical and still reads zero, which is exactly what the PC's
     * untouched granules read as. */
    heaps_committed_bytes = 0;
    /* The GBA slot, empty: it reads FFFFh, as on the DSi (GBATEK). The PC's is read-only; the
     * flat window cannot enforce that, and nothing writes to it. */
    memset(at(0x08000000), 0xff, GRANULE);
    memset(at(0x0a000000), 0xff, GRANULE);
    khdays_snd7_native_set_ds_base((uintptr_t)khdays_window);
    khdays_context_stack_source(window_stack, window_stack_release);
    khdays_io_host = at(KHDAYS_IO_VIEW);
    khdays_io2_host = at(KHDAYS_IO2_VIEW);
    return 1;
}
