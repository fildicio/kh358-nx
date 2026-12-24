/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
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
#include "../../runtime/core/memory_regions.h"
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
#include "alloc_ledger.h"

/* The mem: report (evidence/PLAN.md's step 0) is below; its two window helpers are at the end of
 * this file, where WINDOW_SIZE and lean/lean_mapped are known. */

/* ---- The mem: report (evidence/PLAN.md step 0) ---------------------------------------------------
 * What the app's memory looks like on the console: logged at boot and every 5 minutes
 * (khdays_mem_tick, called from the frame in onescreen_switch.c). It only logs -- nothing about
 * play changes -- so it runs whatever settings.ini says. Each number and what it means:
 *  - applet: appletGetAppletType: 0 = Application (full memory: hbmenu's title takeover), 2 =
 *    LibraryApplet (applet mode, a few hundred MB -- the port is not to be started this way);
 *  - process memory: svcGetInfo(InfoType_TotalMemorySize / UsedMemorySize) on CUR_PROCESS_HANDLE:
 *    the app's real total memory limit on Horizon, what it has taken of it, and the free rest;
 *  - physical limit: the process's ResourceLimit (svcGetInfo(InfoType_ResourceLimit)'s handle)
 *    read with svcGetResourceLimitLimitValue/CurrentValue for LimitableResource_Memory -- "how
 *    much memory a process can map", the plan's physical-memory budget. Both are privileged
 *    syscalls (0x30/0x31), asked only when envIsSyscallHinted says the loader grants them;
 *  - heap: newlib's mallinfo over the C heap every allocation here comes from (the game's flat
 *    window is its first big block): arena = what the heap took from the kernel, allocated =
 *    uordblks given out, free = fordblks left inside. Its fields are int bytes, shown as
 *    unsigned (they wrap at 2 GiB; the heap has not reached that);
 *  - consumers, by name where a counter exists: the game's memory window (this file's
 *    WINDOW_SIZE, flat or lean_memory's mapped MB), file_cache's kept bytes now and their
 *    budget (rom.cpp's accessor over runtime/core/file_cache.h), the bytes the game has read
 *    off the SD since boot (rom.cpp's counter), and the present path's deko3d memory blocks
 *    (present_deko3d.cpp: the swapchain's images, the data/code pools, the timestamps).
 * What has no counter of its own yet (the HD texture replacements, the mods' PNG atlases, the
 * sound's buffers) is the difference left between process used / heap arena and these named
 * ones; MEM_REPORT.md says how to read the lines on hardware. */
void log_present(const char *format, ...); /* present_deko3d.cpp's queue, as window_switch.c asks */
unsigned long long khdays_rom_reads(unsigned long long *bytes);            /* runtime/core/rom.cpp */
void khdays_rom_file_cache_bytes(unsigned long long *used, unsigned long long *cap); /* rom.cpp */
unsigned long long khdays_present_pools_bytes(void);
/* The 5-minute line's other consumers: each counted where it is kept (never walked per frame). */
void khdays_textures_kept(unsigned long long *total, unsigned long long *on_demand, unsigned long long *changing,
                          unsigned *registered);
void khdays_sound_mods_kept(unsigned long long *bytes, unsigned *ready, unsigned *total);
void khdays_sound_shots_kept(unsigned long long *bytes, unsigned *count);
unsigned long long khdays_unpack_cache_bytes(void);
void khdays_models_kept(unsigned long long *mesh_bytes, unsigned long long *entries, unsigned long long *real,
                        unsigned long long *tables);                       /* present_deko3d.cpp */
/* The window's own numbers (the definitions are at this file's end, after the window is known). */
static double mem_window_mb(void);
static void mem_window_kind(char *out, size_t size);

/* libnx's own (svc.h, env.h, applet.h), declared here as above: <switch.h>'s u64 clashes with the
 * runtime's. A Result is 0 on success. */
uint32_t svcGetInfo(uint64_t *out, uint32_t id0, uint32_t handle, uint64_t id1);
uint32_t svcGetResourceLimitLimitValue(int64_t *out, uint32_t reslimit, uint32_t which);
uint32_t svcGetResourceLimitCurrentValue(int64_t *out, uint32_t reslimit, uint32_t which);
uint64_t svcGetSystemTick(void);
int envIsSyscallHinted(unsigned svc);
int appletGetAppletType(void); /* AppletType: 0 application, 2 library applet (applet mode) */

#define MEM_CUR_PROCESS_HANDLE 0xFFFF8001u /* libnx's CUR_PROCESS_HANDLE */
#define MEM_INFO_TOTAL 6u        /* InfoType_TotalMemorySize: what the process may have */
#define MEM_INFO_USED 7u         /* InfoType_UsedMemorySize: what it has taken */
#define MEM_INFO_RES_LIMIT 9u    /* InfoType_ResourceLimit: its ResourceLimit's handle */
#define MEM_LIMITABLE_MEMORY 0u  /* LimitableResource_Memory (libnx's name for the plan's
                                  * LimitableResource_PhysicalMemory): the map-able budget */
#define MEM_SVC_RES_LIMIT 0x30u  /* svcGetResourceLimitLimitValue (0x31: ...CurrentValue) */
#define MEM_MB (1048576.0)

static uint32_t mem_reslimit; /* the process's ResourceLimit handle, asked once. Not closed: the
                               * kernel's answer is the process's own limit, not a new reference
                               * to give back. 0 = not (or not yet) answered. */

/* The memory breakdown (idea from sonofskywalker3/khdays-358-android's memory_parts, which reads Linux's
 * smaps; here newlib's heap and a walk of the address space with svcQueryMemory). The walk is a few hundred
 * regions at most, so it runs only on the 5-minute line and when the heap's allocated bytes have grown by
 * MEM_BREAKDOWN_STEP since the last breakdown -- never per frame. memory_regions.c adds the regions up. */
struct mem_info2 { /* newlib's struct mallinfo2 (size_t fields: no 2 GiB wrap), when libc has the function */
    size_t arena, ordblks, smblks, hblks, hblkhd, usmblks, fsmblks, uordblks, fordblks, keepcost;
};
extern struct mem_info2 khdays_mallinfo2(void) __asm__("mallinfo2") __attribute__((weak));
typedef struct mem_query { /* libnx's MemoryInfo */
    uint64_t addr, size;
    uint32_t type, attr, perm, ipc_refcount, device_refcount, pad;
} mem_query;
uint32_t svcQueryMemory(mem_query *info, uint32_t *page_info, uint64_t addr); /* a Result */

#define MEM_BREAKDOWN_STEP (200ull * 1048576ull)
static unsigned long long mem_breakdown_last; /* the heap's allocated bytes at the last breakdown */

static unsigned long long mem_heap_allocated(unsigned long long *arena)
{
    if (khdays_mallinfo2 != NULL) {
        const struct mem_info2 i2 = khdays_mallinfo2();
        *arena = i2.arena;
        return i2.uordblks;
    }
    const struct mallinfo mi = mallinfo(); /* int bytes: shown as unsigned, good to 4 GiB */
    *arena = (unsigned)mi.arena;
    return (unsigned)mi.uordblks;
}

static void mem_breakdown(const char *when)
{
    KhdaysMemoryRegions sum;
    khdays_memory_regions_begin(&sum);
    uint64_t addr = 0;
    for (unsigned guard = 0; guard < 4096u; guard++) { /* the address space is a few hundred regions */
        mem_query q;
        uint32_t page = 0;
        if (svcQueryMemory(&q, &page, addr) != 0u) {
            break;
        }
        khdays_memory_regions_add(&sum, q.type, q.perm, q.size, q.device_refcount);
        const uint64_t next = q.addr + q.size;
        if (q.size == 0u || next <= addr) { /* the last region ends at the top: the sum wraps to 0 */
            break;
        }
        addr = next;
    }
    unsigned long long arena = 0;
    const unsigned long long allocated = mem_heap_allocated(&arena);
    char line[320];
    khdays_memory_regions_format(&sum, line, sizeof(line));
    log_present("mem: %s: breakdown: newlib allocated %.1f MB of arena %.1f MB; regions: %s", when,
                allocated / MEM_MB, arena / MEM_MB, line);
    mem_breakdown_last = allocated;
}

void khdays_mem_report(const char *when)
{
    const int applet = appletGetAppletType();
    log_present("mem: %s: applet %d (%s)", when, applet,
                applet == 0    ? "application: full memory"
                : applet == 2  ? "library applet: applet mode, few hundred MB"
                : applet == -2 ? "none"
                : applet == -1 ? "default"
                : applet == 1  ? "system applet"
                : applet == 3  ? "overlay applet"
                : applet == 4  ? "system application"
                               : "unknown");
    uint64_t total = 0, used = 0;
    const uint32_t rt = svcGetInfo(&total, MEM_INFO_TOTAL, MEM_CUR_PROCESS_HANDLE, 0);
    const uint32_t ru = svcGetInfo(&used, MEM_INFO_USED, MEM_CUR_PROCESS_HANDLE, 0);
    if (rt == 0 && ru == 0) {
        log_present("mem: %s: process memory: %.1f MB total, %.1f MB used, %.1f MB free", when,
                    total / MEM_MB, used / MEM_MB, (total - used) / MEM_MB);
    } else {
        log_present("mem: %s: process memory: svcGetInfo would not answer (0x%x, 0x%x)", when, rt, ru);
    }
    if (mem_reslimit == 0u) {
        uint64_t handle = 0;
        if (svcGetInfo(&handle, MEM_INFO_RES_LIMIT, MEM_CUR_PROCESS_HANDLE, 0) == 0) {
            mem_reslimit = (uint32_t)handle;
        }
    }
    if (mem_reslimit != 0u && envIsSyscallHinted(MEM_SVC_RES_LIMIT) &&
        envIsSyscallHinted(MEM_SVC_RES_LIMIT + 1u)) {
        int64_t cap = 0, now = 0;
        if (svcGetResourceLimitLimitValue(&cap, mem_reslimit, MEM_LIMITABLE_MEMORY) == 0 &&
            svcGetResourceLimitCurrentValue(&now, mem_reslimit, MEM_LIMITABLE_MEMORY) == 0) {
            log_present("mem: %s: physical limit: %.1f MB cap, %.1f MB now", when, cap / MEM_MB,
                        now / MEM_MB);
        } else {
            log_present("mem: %s: physical limit: the resource limit would not answer", when);
        }
    } else {
        log_present("mem: %s: physical limit: n/a (no handle, or the two syscalls are not the loader's)",
                    when);
    }
    struct mallinfo mi = mallinfo(); /* <malloc.h>: newlib's heap numbers (int bytes) */
    log_present("mem: %s: newlib heap: %.1f MB arena, %.1f MB allocated, %.1f MB free", when,
                (unsigned)mi.arena / MEM_MB, (unsigned)mi.uordblks / MEM_MB,
                (unsigned)mi.fordblks / MEM_MB);
    unsigned long long cache_used = 0, cache_cap = 0, rom_bytes = 0;
    char window_kind[48];
    khdays_rom_file_cache_bytes(&cache_used, &cache_cap);
    khdays_rom_reads(&rom_bytes);
    mem_window_kind(window_kind, sizeof(window_kind));
    log_present("mem: %s: consumers: window %.1f MB (%s), file_cache %.1f/%.1f MB, "
                "rom read %.1f MB, gpu pools %.1f MB",
                when, mem_window_mb(), window_kind, cache_used / MEM_MB,
                cache_cap / MEM_MB, rom_bytes / MEM_MB, khdays_present_pools_bytes() / MEM_MB);
    {
        unsigned long long tex = 0, tex_demand = 0, tex_changing = 0, snd = 0, shots = 0, mesh = 0, map_n = 0, real = 0,
                           tables = 0;
        unsigned tex_n = 0, snd_ready = 0, snd_all = 0, shots_n = 0;
        khdays_textures_kept(&tex, &tex_demand, &tex_changing, &tex_n);
        khdays_sound_mods_kept(&snd, &snd_ready, &snd_all);
        khdays_sound_shots_kept(&shots, &shots_n);
        khdays_models_kept(&mesh, &map_n, &real, &tables);
        log_present("mem: %s: consumers2: replacement texels %.1f MB in %u (3D on-demand %.1f MB, changing %.1f MB), "
                    "sound mods %.1f MB in %u of %u files, sound shots %.1f MB in %u, "
                    "models %llu held of %llu map entries %.1f MB, game-object tables %llu entries, unpack_cache %.1f MB",
                    when, tex / MEM_MB, tex_n, tex_demand / MEM_MB, tex_changing / MEM_MB, snd / MEM_MB, snd_ready,
                    snd_all, shots / MEM_MB, shots_n, real, map_n, mesh / MEM_MB, tables,
                    khdays_unpack_cache_bytes() / MEM_MB);
    }
}

/* The 5-minute tick (19.2 MHz system ticks), counted from the first call: the frame asks
 * (onescreen_switch.c), the boot's own line comes from khdays_memory_map below. */
#define MEM_REPORT_TICKS (5ull * 60ull * 19200000ull)
static uint64_t mem_report_next;
static void mem_growth_check(uint64_t now);

void khdays_mem_tick(void)
{
    const uint64_t now = svcGetSystemTick();
    if (mem_report_next == 0ull) {
        mem_report_next = now + MEM_REPORT_TICKS;
        return;
    }
    mem_growth_check(now);
    if (now < mem_report_next) {
        return;
    }
    mem_report_next = now + MEM_REPORT_TICKS;
    khdays_mem_report("5 min");
    khdays_ledger_report("5 min");
    mem_breakdown("5 min");
}

/* Between the 5-minute lines: every 10 s look at the heap's allocated bytes (mallinfo walks the heap, so
 * not per frame) and log a breakdown when they are MEM_BREAKDOWN_STEP over the last one. Called with the
 * 5-minute tick, from the frame. */
#define MEM_GROWTH_TICKS (10ull * 19200000ull)
#define MEM_LEDGER_STEP (40ull * 1048576ull)
static unsigned long long mem_ledger_last;
static uint64_t mem_growth_next;

static void mem_growth_check(uint64_t now)
{
    if (now < mem_growth_next) {
        return;
    }
    mem_growth_next = now + MEM_GROWTH_TICKS;
    unsigned long long arena = 0;
    const unsigned long long allocated = mem_heap_allocated(&arena);
    if (khdays_memory_regions_grown(allocated, mem_ledger_last, MEM_LEDGER_STEP)) {
        mem_ledger_last = allocated;
        khdays_ledger_report("grown 40 MB"); /* who took it: alloc_ledger.c */
    }
    if (khdays_memory_regions_grown(allocated, mem_breakdown_last, MEM_BREAKDOWN_STEP)) {
        mem_breakdown("grown 200 MB");
    }
}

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
static const char *lean_why = "lean_memory is off"; /* why the window is flat, for present.log (stderr goes nowhere) */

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
        lean_why = found == NULL ? "no 1 GB gap in the address space" : "the gap could not be reserved";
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
    lean_why = "a region could not be mapped";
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
    if (!lean) {
        log_present("mem: boot: the window is FLAT, 1 GB of real memory: %s (%llu MB mapped before)", lean_why, lean_mapped >> 20);
    }
    khdays_mem_report("boot"); /* the mem: report's boot line (step 0): the window just mapped */
    return 1;
}

/* The mem: report's window numbers, defined here where WINDOW_SIZE and lean/lean_mapped are
 * known (the report itself is at the top of this file). */
static double mem_window_mb(void)
{
    return (double)WINDOW_SIZE / MEM_MB;
}

static void mem_window_kind(char *out, size_t size)
{
    if (lean) {
        snprintf(out, size, "lean, %.1f MB mapped", lean_mapped / MEM_MB);
    } else {
        snprintf(out, size, "flat");
    }
}
