/* The DS's ARM9 address space in the game's memory window (window.h), on the Switch: one flat
 * mapping, every region at the window's start plus its DS address, instead of the PC's 64 KB
 * VirtualAlloc placeholders. The Switch has no partial commits and no userland page faults to
 * commit through. Horizon hands a process its whole heap at start, so the flat window's 1 GiB-ish
 * is real memory whether touched or not; settings.ini lean_memory maps only the used regions
 * instead (lean_window below).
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
#include <stdint.h>
/* libnx's own (svc.h, virtmem.h), declared here: <switch.h>'s u64 clashes with the runtime's */
uint32_t svcMapMemory(void *dst_addr, void *src_addr, uint64_t size); /* a Result: 0 on success */
void virtmemLock(void);
void virtmemUnlock(void);
void *virtmemFindStack(size_t size, size_t guard_size);
void *virtmemAddReservation(void *mem, size_t size);

#include "../../runtime/core/enemy_overlays.h"
#include "include/switch_sys.h"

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

/* settings.ini lean_memory: the window is address space only, with memory mapped in just where the
 * game has something (the regions the PC's memory.c maps, the stacks as they are made, the heaps).
 * Horizon gives a process its whole heap up front, so the flat window's untouched pages are real
 * memory too: lean saves most of it. Unmapped DS ranges fault, as on the PC. */
static int lean;
static unsigned long long lean_mapped;

/* Maps fresh zeroed memory at [address, address + size), granule-aligned: heap pages moved into the
 * reserved window with svcMapMemory (as libnx does for thread stacks). */
static int lean_map(unsigned address, unsigned size)
{
    void *backing = memalign(0x1000, size);
    if (backing == NULL) {
        return 0;
    }
    if (svcMapMemory(at(address), backing, size) != 0) {
        free(backing);
        return 0;
    }
    memset(at(address), 0, size);
    lean_mapped += size;
    return 1;
}

/* A DS range rounded out to whole granules. */
static int lean_range(unsigned address, unsigned size)
{
    const unsigned base = address & ~(GRANULE - 1);
    const unsigned end = (address + size + GRANULE - 1) & ~(GRANULE - 1);
    return lean_map(base, end - base);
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
    if (lean && !lean_map(address, rounded)) {
        fprintf(stderr, "memory map: no memory for a stack of 0x%x bytes at 0x%08x\n", rounded, address);
        return NULL;
    }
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

/* lean_memory's heaps: far above what the game takes (the PC measured 2.5 MB committed in the
 * field, 10 MB with the largest modded room collision: docs/RUNTIME_MAP.md, KHDAYS_TRACE_HEAP). */
#define LEAN_MAIN_HEAP 0x04000000u /* 64 MB */
#define LEAN_SUB_HEAP 0x08000000u  /* 128 MB */
_Static_assert(LEAN_MAIN_HEAP <= KHDAYS_MAIN_HEAP_END - KHDAYS_HEAPS_BASE &&
                   LEAN_SUB_HEAP <= KHDAYS_HEAPS_END - KHDAYS_MAIN_HEAP_END,
               "the lean heaps are larger than their spans");

unsigned khdays_switch_heap_bytes(int which, unsigned span)
{
    const unsigned lean_bytes = which == 0 ? LEAN_MAIN_HEAP : LEAN_SUB_HEAP;
    return lean && lean_bytes < span ? lean_bytes : span;
}

int khdays_heaps_touched(KhdaysRef reference, unsigned *rest)
{
    const unsigned offset = reference - KHDAYS_HEAPS_BASE;
    if (lean) {
        const int sub = reference >= KHDAYS_MAIN_HEAP_END;
        const unsigned start = sub ? KHDAYS_MAIN_HEAP_END : KHDAYS_HEAPS_BASE;
        const unsigned end = sub ? KHDAYS_HEAPS_END : KHDAYS_MAIN_HEAP_END;
        const unsigned mapped = start + khdays_switch_heap_bytes(sub, end - start);
        if (reference >= mapped) {
            *rest = end - reference; /* the unmapped rest of that heap's span */
            return 0;
        }
    }
    *rest = GRANULE - offset % GRANULE;
    return 1; /* the window is flat: every granule has memory (zero until the game writes it) */
}

void khdays_heaps_reset(void)
{
    /* What the PC reaches by decommitting: the heaps start on zero memory again. The Switch's
     * pages are physical once written, so this really zeroes the two heaps' spans (a console
     * reset is the only caller). */
    memset(at(KHDAYS_HEAPS_BASE), 0, khdays_switch_heap_bytes(0, KHDAYS_MAIN_HEAP_END - KHDAYS_HEAPS_BASE));
    memset(at(KHDAYS_MAIN_HEAP_END), 0, khdays_switch_heap_bytes(1, KHDAYS_HEAPS_END - KHDAYS_MAIN_HEAP_END));
}

/* The lean window: WINDOW_SIZE of the stack region reserved (svcMapMemory's destinations live there),
 * then each region the game uses mapped in. 0 (nothing kept) when any step fails: the flat window. */
static int lean_window(void)
{
    const size_t span = WINDOW_SIZE + GRANULE; /* room to align the window to a granule */
    unsigned char *found;
    virtmemLock();
    found = (unsigned char *)virtmemFindStack(span, 0x10000);
    if (found == NULL || virtmemAddReservation(found, span) == NULL) {
        virtmemUnlock();
        fprintf(stderr, "memory map: no %llu MB of address space for the lean window\n",
                (unsigned long long)(span >> 20));
        return 0;
    }
    virtmemUnlock();
    khdays_window = (unsigned char *)(((uintptr_t)found + GRANULE - 1) & ~(uintptr_t)(GRANULE - 1));
    /* the PC's memory.c regions (main RAM's mirrors flat, as the flat window has them), plus the
     * I/O registers' first pages as cheap insurance; anything else faults, as on the PC */
    if (lean_range(0x01ff8000, 0x03000000 - 0x01ff8000) && lean_range(0x03000000, 0x8000) &&
        lean_range(0x037f8000, 0x03810000 - 0x037f8000) && lean_range(0x04000000, GRANULE) &&
        lean_range(0x04100000, GRANULE) && lean_range(0x05000000, 0x800) && lean_range(0x06000000, 0x008a4000) &&
        lean_range(0x07000000, 0x800) && lean_range(0x08000000, GRANULE) && lean_range(0x0a000000, GRANULE) &&
        lean_range(KHDAYS_ENEMY_OVERLAYS,
                   (KHDAYS_ENEMY_OVERLAY_LAST - KHDAYS_ENEMY_OVERLAY_FIRST + 1) * KHDAYS_ENEMY_OVERLAY_SPAN) &&
        lean_range(KHDAYS_ENEMY_HANDLERS, KHDAYS_ENEMY_SLOTS_END - KHDAYS_ENEMY_HANDLERS) &&
        lean_range(KHDAYS_IO_VIEW, KHDAYS_IO_SIZE + KHDAYS_IO2_SIZE) &&
        (KHDAYS_DATA_AREA_END == KHDAYS_DATA_AREA ||
         lean_range(KHDAYS_DATA_AREA, KHDAYS_DATA_AREA_END - KHDAYS_DATA_AREA)) &&
        lean_map(KHDAYS_HEAPS_BASE, LEAN_MAIN_HEAP) && lean_map(KHDAYS_MAIN_HEAP_END, LEAN_SUB_HEAP)) {
        return 1;
    }
    /* The process is left with what was mapped (a few MB at most); the flat window replaces it. */
    fprintf(stderr, "memory map: the lean window could not be mapped (%llu MB done); the flat one is used\n",
            lean_mapped >> 20);
    return 0;
}

int khdays_memory_map(void)
{
    khdays_switch_settings_load(); /* lean_memory, before anything is mapped (the load is once only) */
    lean = khdays_switch_settings()->lean_memory && lean_window();
    if (lean) {
        fprintf(stderr, "memory map: lean window, %llu of %llu MB mapped\n", lean_mapped >> 20,
                (unsigned long long)(WINDOW_SIZE >> 20));
    } else {
        /* One allocation for the whole window. The Switch's loader gives an NRO the memory it was
         * launched with: full-memory mode (hbmenu's title takeover) has room; applet mode does not,
         * and the game is told to be started the first way. */
        khdays_window = (unsigned char *)memalign(GRANULE, WINDOW_SIZE);
    }
    if (khdays_window == NULL) {
        fprintf(stderr,
                "memory map: no room for the game's memory (0x%llx bytes; start the port in full-memory "
                "mode: hbmenu's title takeover, not applet mode)\n",
                (unsigned long long)WINDOW_SIZE);
        return 0;
    }
    /* No clearing of the flat window: it is the heap's first big block, fresh from the kernel and
     * so still zero, which is what the PC's untouched granules read as (lean_map clears its own). */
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
