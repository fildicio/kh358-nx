/* Where the game's data in memory came from (origin.h): one sorted map of spans, each saying that the
 * bytes from `start` to `end` hold a file's data from `offset` on. Keys: main RAM by its address (the
 * mirrors folded in), the game's heaps by theirs, each VRAM bank by VRAM_KEY + bank * BANK_STRIDE +
 * offset (a bank's contents stay when the game maps it elsewhere). */
#include "origin.h"
#include "window.h"
#include "game_heap.h"
#include "rom.h"
#include "runtime.h"
#include "session_log.h"
#include "../mods/textures.h"
#include "../mods/sheets_ahead.h"
#include "vram.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef KHDAYS_SWITCH
int khdays_switch_hd_ahead(void); /* profile_switch.c: settings.ini hd_ahead */
int khdays_models_title_member(const char *file); /* models.cpp: a Heartless's body a mod replaces */
#endif

#define RAM_KEY 0x02000000u
#define RAM_SIZE 0x00400000u
#define VRAM_KEY 0x10000000u
#define BANK_STRIDE 0x00100000u

#define VRAM_KEYS_END (VRAM_KEY + KHDAYS_VRAM_BANKS * BANK_STRIDE)

_Static_assert(VRAM_KEYS_END <= KHDAYS_HEAPS_BASE, "the VRAM keys reach the heaps'");

/* A VRAM bank's key, not memory the CPU sees (the game's heaps have keys above them). */
static int vram_key(u32 key)
{
    return key >= VRAM_KEY && key < VRAM_KEYS_END;
}

typedef struct Span {
    u32 start, end; /* keys */
    u32 file;       /* into names */
    u32 offset;     /* into the file's data, at `start` */
} Span;

/* The spans in order of their keys, with the array's free room kept at `gap' (the place of the last change), not at its
 * end: a copy cuts and puts spans beside the last one's, and moved every span behind them each time. */
static Span *spans;
static int nspans, cap_spans, gap;
#define SPAN(i) (&spans[(i) < gap ? (i) : (i) + (cap_spans - nspans)])
static unsigned long long moved_spans; /* for the log's line */
static unsigned int span_copies, file_loads;

/* The files' names: blocks that never move, as a name handed out is kept by who asked; found by their hash. */
#define NAME_BLOCK 256u
static char (**name_blocks)[128];
static u32 nnames, cap_blocks;
static u32 *name_slots; /* an index + 1, 0 none; a power of two of them, half used at most */
static u32 name_slots_n;
static char *name_at(u32 i)
{
    return name_blocks[i / NAME_BLOCK][i % NAME_BLOCK];
}
#ifdef KHDAYS_SWITCH
#include "stall_parts.h"
#include "clock.h"
void log_present(const char *format, ...);
static unsigned long long map_cycles; /* the map's own time, in the copies and clears of the lines below */
#define MAP_BEGIN() const unsigned long long map_at = khdays_stall_part_now()
#define MAP_END() (map_cycles += khdays_stall_part_now() - map_at)
/* What the map costs, every 512 loads (a room or two): 26 Dec, a room's first frame ran 75 to 100 ms with 5 named. */
static void map_line(void)
{
    static unsigned said;
    if (file_loads % 512u == 0u && said < 300u) {
        ++said;
        log_present("origin: %d spans, %u names; in 512 loads %u copies and clears, %.1f ms, %llu spans moved", nspans,
                    nnames, span_copies, (double)map_cycles * 1000.0 / KHDAYS_CLOCK_HZ, moved_spans);
        map_cycles = moved_spans = 0;
        span_copies = 0;
    }
}
#else
#define MAP_BEGIN() ((void)0)
#define MAP_END() ((void)0)
static void map_line(void) {}
#endif

static int trace = -1;
static int wanted; /* khdays_origin_want */
static u32 bank_changes[KHDAYS_VRAM_BANKS];
#define BANK_WINDOWS (0x20000u / KHDAYS_ORIGIN_WINDOW) /* the biggest bank's, 128 KB */
static u32 window_changes[KHDAYS_VRAM_BANKS][BANK_WINDOWS];

/* Asked at every copy: whether the names are wanted can change with the
 * settings (data already in memory then has none until it is loaded again). */
int khdays_origin_on(void)
{
    if (trace < 0) {
        const char *v = getenv("KHDAYS_TRACE_ORIGIN");
        trace = v != NULL && *v != '\0' && *v != '0';
    }
    return trace || wanted || khdays_textures_wanted();
}

void khdays_origin_want(void)
{
    wanted = 1;
}

u32 khdays_origin_bank_changes(int bank)
{
    return bank_changes[bank];
}

u32 khdays_origin_window_changes(int bank, u32 offset)
{
    const u32 w = offset / KHDAYS_ORIGIN_WINDOW;
    return w < BANK_WINDOWS ? window_changes[bank][w] : bank_changes[bank];
}

/* --- Keys --------------------------------------------------------------------- */

/* The key of `address` and how many bytes from it stay in the same memory;
 * 0 if it is neither main RAM nor a bank the CPU sees. */
static u32 key_of(u32 address, u32 *room)
{
    if (address >= KHDAYS_HEADERS_BASE && address < 0x03000000u && !khdays_game_heap_ds_memory()) {
        *room = 0x03000000u - address; /* the headers' heaps, not a mirror */
        return address;
    }
    if (address >= 0x02000000u && address < 0x03000000u &&
        !(address >= 0x027e0000u && address < 0x027e4000u)) { /* not the DTCM */
        const u32 at = address & (RAM_SIZE - 1);
        *room = RAM_SIZE - at;
        return RAM_KEY + at;
    }
    if (address >= KHDAYS_HEAPS_BASE && address < KHDAYS_HEAPS_END) { /* above every VRAM key */
        *room = KHDAYS_HEAPS_END - address;
        return address;
    }
    if (address >= 0x06000000u && address < 0x068a4000u) {
        const u8 *host = (const u8 *)KHDAYS_W(address);
        for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
            const u8 *base = khdays_vram_bank(bank); /* where it lives (vram.c) */
            if (host >= base && (u32)(host - base) < khdays_vram_bank_size[bank]) {
                *room = khdays_vram_bank_size[bank] - (u32)(host - base);
                return VRAM_KEY + (u32)bank * BANK_STRIDE + (u32)(host - base);
            }
        }
    }
    return 0;
}

/* --- The map ---------------------------------------------------------------- */

/* The first span ending after `key`. */
static int first_after(u32 key)
{
    int lo = 0, hi = nspans;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (SPAN(mid)->end <= key)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

/* The free room moved to before span `i`. */
static void gap_to(int i)
{
    const int room = cap_spans - nspans;
    if (i < gap) {
        memmove(&spans[i + room], &spans[i], sizeof(Span) * (size_t)(gap - i));
        moved_spans += (unsigned)(gap - i);
    } else if (i > gap) {
        memmove(&spans[gap], &spans[gap + room], sizeof(Span) * (size_t)(i - gap));
        moved_spans += (unsigned)(i - gap);
    }
    gap = i;
}

static int room_for(int more)
{
    if (nspans + more > cap_spans) {
        const int n = cap_spans ? cap_spans * 2 + more : 4096 + more;
        gap_to(nspans); /* the room is the array's end again */
        Span *grown = (Span *)realloc(spans, sizeof(Span) * (size_t)n);
        if (grown == NULL) {
            return 0;
        }
        spans = grown;
        cap_spans = n;
    }
    return 1;
}

/* A span put before span `i` (there is room: room_for). */
static Span *insert(int i)
{
    gap_to(i);
    ++nspans;
    return &spans[gap++];
}

/* Nothing known of [start, end) any more: the spans there are cut away. */
static void clear(u32 start, u32 end)
{
    int i = first_after(start);
    if (vram_key(start)) {
        const u32 bank = (start - VRAM_KEY) / BANK_STRIDE % KHDAYS_VRAM_BANKS;
        const u32 base = VRAM_KEY + bank * BANK_STRIDE;
        u32 last = end > start ? (end - 1 - base) / KHDAYS_ORIGIN_WINDOW : (start - base) / KHDAYS_ORIGIN_WINDOW;
        ++bank_changes[bank];
        if (last >= BANK_WINDOWS)
            last = BANK_WINDOWS - 1;
        for (u32 w = (start - base) / KHDAYS_ORIGIN_WINDOW; w <= last; ++w)
            ++window_changes[bank][w];
    }
    while (i < nspans && SPAN(i)->start < end) {
        Span *s = SPAN(i);
        if (s->start < start && s->end > end) {
            /* the cleared range is inside: split in two */
            if (!room_for(1))
                return;
            Span after = *SPAN(i);
            after.offset += end - after.start;
            after.start = end;
            SPAN(i)->end = start;
            *insert(i + 1) = after;
            return;
        }
        if (s->start < start) {
            s->end = start;
            ++i;
        } else if (s->end > end) {
            s->offset += end - s->start;
            s->start = end;
            ++i;
        } else {
            gap_to(i);
            --nspans; /* the first behind the room joins it */
        }
    }
}

static void put(u32 start, u32 end, u32 file, u32 offset)
{
    int i;
    clear(start, end);
    if (!room_for(1))
        return;
    i = first_after(start);
    Span *s = insert(i);
    s->start = start;
    s->end = end;
    s->file = file;
    s->offset = offset;
}

static u32 name_hash(const char *name)
{
    u32 h = 2166136261u;
    for (; *name != '\0'; ++name)
        h = (h ^ (u8)*name) * 16777619u;
    return h ^ h >> 15;
}

static u32 name_index(const char *name)
{
    char kept[128];
    snprintf(kept, sizeof(kept), "%s", name);
    u32 at = name_hash(kept);
    if (name_slots_n != 0) {
        for (at &= name_slots_n - 1; name_slots[at] != 0; at = (at + 1) & (name_slots_n - 1)) {
            if (strcmp(name_at(name_slots[at] - 1), kept) == 0)
                return name_slots[at] - 1;
        }
    }
    if ((nnames + 1) * 2 > name_slots_n) {
        const u32 n = name_slots_n ? name_slots_n * 2 : 1024;
        u32 *grown = (u32 *)calloc(n, sizeof(*grown));
        if (grown == NULL)
            return 0;
        for (u32 i = 0; i < nnames; ++i) {
            u32 to = name_hash(name_at(i)) & (n - 1);
            while (grown[to] != 0)
                to = (to + 1) & (n - 1);
            grown[to] = i + 1;
        }
        free(name_slots);
        name_slots = grown;
        name_slots_n = n;
        for (at = name_hash(kept) & (n - 1); grown[at] != 0; at = (at + 1) & (n - 1)) {
        }
    }
    if (nnames == cap_blocks * NAME_BLOCK) {
        void *grown = realloc(name_blocks, sizeof(name_blocks[0]) * (cap_blocks + 1));
        if (grown == NULL)
            return 0;
        name_blocks = (char(**)[128])grown;
        if ((name_blocks[cap_blocks] = (char(*)[128])malloc(sizeof(name_blocks[0][0]) * NAME_BLOCK)) == NULL)
            return 0;
        ++cap_blocks;
    }
    memcpy(name_at(nnames), kept, sizeof(kept));
    name_slots[at] = nnames + 1;
    return nnames++;
}

/* --- What the game does -------------------------------------------------------- */

#define LOADED 512u
static u32 loaded_names[LOADED]; /* the files' names, by index */
static u32 loaded_in, loaded_out;

int khdays_origin_next_loaded(char *name, int size)
{
    if (loaded_out == loaded_in) {
        return 0;
    }
    snprintf(name, (size_t)size, "%s", name_at(loaded_names[loaded_out++ % LOADED]));
    return 1;
}

/* A load of `bytes` of the ROM of the file `path`, named `name`: noted when it is a graphics file's whole data. A
 * packed archive's header alone, read from the file's start, is not (its entries have loads of their own). */
static void note_loaded(const char *path, u32 file, u32 within, u32 bytes)
{
    u32 top, size;
#ifdef KHDAYS_SWITCH
    /* a Heartless's body with an HD model (models.cpp read that on the title): its textures from its load on, not from
     * the frame it comes out in. The other members of an Ms file (motions, effects) have none */
    if (strncmp(path, "Ms/", 3) == 0 && khdays_switch_hd_ahead() != 0 && khdays_textures_hd() != 0 &&
        khdays_models_title_member(name_at(file))) {
        khdays_textures_ahead_file(name_at(file));
        return;
    }
#endif
    if (strncmp(path, "ba/", 3) != 0 && strncmp(path, "mi/", 3) != 0 && strncmp(path, "mo/", 3) != 0 &&
        strncmp(path, "ev/", 3) != 0) {
        return;
    }
    if (strncmp(path, "mi/mi/", 6) == 0 || strncmp(path, "mi/mo/", 6) == 0 || strncmp(path, "mi/se/", 6) == 0) {
        return; /* a mission's data, motions and sounds */
    }
    if (within == 0 && (!khdays_rom_find(path, &top, &size) || bytes < size)) {
        return;
    }
    for (u32 i = loaded_out; i != loaded_in; ++i) {
        if (loaded_names[i % LOADED] == file) {
            return;
        }
    }
#ifdef KHDAYS_SWITCH
    /* its textures now, not at the first model drawn after it: 25 Dec, those of a whole load were read inside the frame
     * that first showed them, 249 to 441 ms */
    if (khdays_switch_hd_ahead() != 0 && khdays_textures_hd() != 0) {
        khdays_textures_ahead_file(name_at(file));
    }
#endif
    if (loaded_in - loaded_out == LOADED) {
        static int said;
        if (said++ < 8) {
            khdays_log("models: hd_ahead: over %u files loaded and none drawn: %s left to its first draw", LOADED,
                       name_at(loaded_names[loaded_out % LOADED]));
        }
        ++loaded_out; /* the oldest is left to its first draw */
    }
    loaded_names[loaded_in++ % LOADED] = file;
}

#ifdef KHDAYS_SWITCH
/* The window thread's heartbeat (events.c's beat lines): the last engine load begun. */
char khdays_beat_last_file[128];
unsigned khdays_beat_last_file_serial;
#endif

void khdays_origin_loaded(u32 top, u32 bottom, const void *buffer, u32 size, int compressed)
{
    char path[112], name[128];
    u32 within, key, room;
    if (!khdays_origin_on() || buffer == NULL || size == 0) {
        return;
    }
    key = key_of(KHDAYS_REF(buffer), &room); /* its DS address */
    if (key == 0) {
        return;
    }
    if (!khdays_rom_file_at(top, path, sizeof(path), &within)) {
        snprintf(path, sizeof(path), "rom@%08x", top);
        within = 0;
    }
    if (within != 0) {
        snprintf(name, sizeof(name), "%s@%x", path, within); /* a part of a file (a packed entry) */
    } else {
        snprintf(name, sizeof(name), "%s", path);
    }
    const u32 file = name_index(name);
    ++file_loads;
    map_line();
    note_loaded(path, file, within, bottom - top);
    khdays_sheets_ahead_loaded(name); /* sheets_ahead.c: its HD 2D sheets read from now on */
    if (size > room)
        size = room;
#ifdef KHDAYS_SWITCH
    /* The window thread's heartbeat (events.c's beat lines): the last engine load begun, named
     * before any of it is read -- a name that stands still is the load that hung. */
    snprintf(khdays_beat_last_file, sizeof(khdays_beat_last_file), "%s", name);
    ++khdays_beat_last_file_serial;
#endif
    put(key, key + size, file, 0);
    if (trace) {
        fprintf(stderr, "origin: %s (%u bytes in the ROM%s) loaded at 0x%08x, %u bytes\n", name, bottom - top,
                compressed ? ", decompressed" : "", KHDAYS_REF(buffer), size);
    }
}

static void say_upload(u32 destination, u32 dkey, u32 n, u32 source)
{
    char chain[480];
    const int bank = (int)((dkey - VRAM_KEY) / BANK_STRIDE);
    const u32 offset = (dkey - VRAM_KEY) % BANK_STRIDE;
    int i = first_after(dkey);
    khdays_diag_callers(chain, sizeof(chain), 3);
    if (i < nspans && SPAN(i)->start <= dkey) {
        fprintf(stderr, "origin: bank %c+0x%05x (at 0x%08x) %u bytes <- %s+0x%x  [%s]\n", 'A' + bank, offset,
                destination, n, name_at(SPAN(i)->file), SPAN(i)->offset + (dkey - SPAN(i)->start), chain);
    } else {
        /* the first 32 bytes that are not all zero, to look for in the game's files */
        char bytes[3 * 32 + 1] = "";
        u32 room, at = 0;
        if (key_of(source, &room) != 0 && room >= n && n >= 32) {
            const u8 *p = (const u8 *)KHDAYS_W(source);
            for (at = 0; at + 32 <= n; at += 32) {
                int k = 0;
                while (k < 32 && p[at + k] == 0)
                    ++k;
                if (k < 32)
                    break;
            }
            if (at + 32 <= n) {
                for (int k = 0; k < 32; ++k)
                    snprintf(bytes + 2 * k, 3, "%02x", p[at + k]);
            }
        }
        fprintf(stderr, "origin: bank %c+0x%05x (at 0x%08x) %u bytes <- no file (from 0x%08x: +%x %s)  [%s]\n",
                'A' + bank, offset, destination, n, source, at, bytes, chain);
    }
}

/* `known': the destination's key where the caller has it (a bank's), 0 to ask it of the address. */
static void copied(u32 source, u32 destination, u32 known, u32 size)
{
    if (!khdays_origin_on()) {
        return;
    }
    while (size != 0) {
        u32 sroom = 0, droom = size, n;
        const u32 skey = key_of(source, &sroom);
        const u32 dkey = known != 0 ? known : key_of(destination, &droom);
        if (dkey == 0) {
            return; /* to nothing the map keeps */
        }
        n = size;
        if (n > droom)
            n = droom;
        if (skey != 0 && n > sroom)
            n = sroom;
        clear(dkey, dkey + n);
        if (skey != 0) {
            /* the source's spans, moved to the destination */
            int i = first_after(skey);
            while (i < nspans && SPAN(i)->start < skey + n) {
                const Span from = *SPAN(i);
                const u32 a = from.start > skey ? from.start : skey;
                const u32 b = from.end < skey + n ? from.end : skey + n;
                const u32 file = from.file, offset = from.offset + (a - from.start);
                put(dkey + (a - skey), dkey + (b - skey), file, offset);
                if (b >= skey + n) {
                    break; /* the copy's end: the span may go on past it */
                }
                i = first_after(b); /* the map moved under us: find the next from b */
            }
        }
        if (trace && vram_key(dkey) && n >= 32) {
            say_upload(destination, dkey, n, source);
        }
        source += n;
        destination += n;
        known += known != 0 ? n : 0u;
        size -= n;
    }
}

void khdays_origin_copy(u32 source, u32 destination, u32 size)
{
    MAP_BEGIN();
    ++span_copies;
    copied(source, destination, 0u, size);
    MAP_END();
}

void khdays_origin_copy_bank(u32 source, int bank, u32 offset, u32 size)
{
    MAP_BEGIN();
    ++span_copies;
    copied(source, 0x06800000u + khdays_vram_bank_offset[bank] + offset, VRAM_KEY + (u32)bank * BANK_STRIDE + offset, size);
    MAP_END();
}

void khdays_origin_clear(u32 destination, u32 size)
{
    if (!khdays_origin_on()) {
        return;
    }
    MAP_BEGIN();
    ++span_copies;
    while (size != 0) {
        u32 room = 0, n;
        const u32 key = key_of(destination, &room);
        if (key == 0) {
            break;
        }
        n = size < room ? size : room;
        clear(key, key + n);
        destination += n;
        size -= n;
    }
    MAP_END();
}

static int origin_of_key(u32 key, const char **file, u32 *file_offset, u32 *run)
{
    const int i = first_after(key);
    if (i >= nspans || SPAN(i)->start > key) {
        return 0;
    }
    const Span *s = SPAN(i);
    *file = name_at(s->file);
    *file_offset = s->offset + (key - s->start);
    *run = s->end - key;
    return 1;
}

int khdays_origin_of_bank(int bank, u32 offset, const char **file, u32 *file_offset, u32 *run)
{
    return origin_of_key(VRAM_KEY + (u32)bank * BANK_STRIDE + offset, file, file_offset, run);
}

int khdays_origin_of_ram(u32 address, const char **file, u32 *file_offset, u32 *run)
{
    u32 room;
    const u32 key = key_of(address, &room);
    /* main RAM, the headers' heaps or the game's heaps: any key but a bank's */
    return key != 0 && !vram_key(key) && origin_of_key(key, file, file_offset, run);
}
