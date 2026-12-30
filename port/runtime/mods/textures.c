/* The 3D's textures by name, and the textures drawn instead (textures.h): a polygon's texture and
 * palette slots, their bank, the bank's origin (origin.c) and the names there (names.cpp); looked up
 * once per slot place, format and palette, and again only after its bank changed. */
#include "../core/stall_parts.h"
#include "textures.h"
#include "../core/phases.h"
#include "../../gfx/character_shadow.h"
#include "../../gfx/mips.h" /* khdays_bc_words: a .kbc's blocks' words */
#include "kbc_adapt.h"
#include "kept_bytes.h"
#include "texlru.h"
#include "reloadq.h"
#include "replacement_vet.h"
#include "hd_title_animations.h"
#include "names.h"
#include "../core/origin.h"
#include "../core/rom.h"
#include "../core/vram.h"
#include "../display/texture_banks.h"
#include "../../gpu/texdecode.h"
#include "../../host/app/host.h"
#include "../../host/render/png_io.h"

#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#ifdef KHDAYS_SWITCH
/* The Switch has no console for stderr: present_deko3d.cpp's log_present is the one
 * line-at-a-time channel to the SD, used here to hear of (and get past) a junk block. */
void log_present(const char *format, ...);
#endif

static int env_read;
static int trace;
static int env_hd;
static char env_dump_dir[MAX_PATH];

/* The directory the dump writes to now ("" when it is off): KHDAYS_DUMP_GRAPHICS=DIR,
 * or saves/dump/graphics with the video settings' "Dump graphics". */
static const char *dump_dir(void)
{
    if (env_dump_dir[0] != '\0')
        return env_dump_dir;
    return (khdays_host_graphics_flags() & KHDAYS_HOST_DUMP_GRAPHICS) ? "saves/dump/graphics" : "";
}

int khdays_textures_wanted(void)
{
    if (!env_read) {
        const char *dir = getenv("KHDAYS_DUMP_GRAPHICS");
        const char *t = getenv("KHDAYS_TRACE_TEXTURES");
        if (dir != NULL && *dir != '\0') {
            snprintf(env_dump_dir, sizeof(env_dump_dir), "%s", dir);
        }
        const char *hd = getenv("KHDAYS_HD_GRAPHICS");
        trace = t != NULL && *t != '\0' && *t != '0';
        env_hd = hd != NULL && *hd != '\0' && *hd != '0';
        env_read = 1;
    }
    /* the HD graphics need the names too, so with a window this is on by default */
    return env_dump_dir[0] != '\0' || trace || env_hd || khdays_host_graphics_flags() != 0;
}

/* Whether the replacements are drawn: the settings' "HD graphics", or
 * KHDAYS_HD_GRAPHICS=1 (for runs without a window). */
static int hd_on(void)
{
    return env_hd || (khdays_host_graphics_flags() & KHDAYS_HOST_HD_GRAPHICS) != 0;
}

const char *khdays_textures_dump_dir(void)
{
    khdays_textures_wanted(); /* reads the environment */
    return dump_dir();
}

int khdays_textures_hd(void)
{
    khdays_textures_wanted(); /* reads the environment */
    return hd_on();
}

/* --- What a polygon's texture is -------------------------------------------- */

/* Where byte `address` of `area` is: the bank and the offset into it; -1
 * when no bank is mapped there. */
static int bank_of(int area, u32 address, u32 *offset)
{
    const KhdaysVramPages *pages = khdays_vram_pages();
    const u8 *at;
    if (address / KHDAYS_VRAM_PAGE >= KHDAYS_AREA_MAX_PAGES) {
        return -1;
    }
    at = pages->page[area][address / KHDAYS_VRAM_PAGE];
    if (at == NULL) {
        return -1;
    }
    at += address % KHDAYS_VRAM_PAGE;
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        const u8 *base = khdays_vram_bank(bank);
        if (at >= base && at < base + khdays_vram_bank_size[bank]) {
            *offset = (u32)(at - base);
            return bank;
        }
    }
    return -1;
}

/* The texture's name, from its TEXIMAGE_PARAM and PLTT_BASE; 0 if unknown.
 * `banks` gets the banks it was looked up in. */
static int name_of(u32 param, u32 pltt, char *name, int size, int banks[2])
{
    const int format = (int)((param >> 26) & 7);
    const char *file, *pltt_file = NULL;
    u32 offset, file_offset, run, pltt_offset = 0;
    const int bank = bank_of(KHDAYS_AREA_TEX, (param & 0xffff) * 8u, &offset);
    banks[0] = bank;
    banks[1] = -1;
    if (bank < 0 || !khdays_origin_of_bank(bank, offset, &file, &file_offset, &run)) {
        return 0;
    }
    if (format != 7) {
        u32 pal_offset;
        const int pal_bank = bank_of(KHDAYS_AREA_TEXPAL, pltt * (format == 2 ? 8u : 16u), &pal_offset);
        banks[1] = pal_bank;
        if (pal_bank >= 0 && !khdays_origin_of_bank(pal_bank, pal_offset, &pltt_file, &pltt_offset, &run)) {
            pltt_file = NULL;
        }
    }
    return khdays_names_texture(file, file_offset, format, pltt_file, pltt_offset, name, size);
}

/* --- Seen once ------------------------------------------------------------------ */

typedef struct Seen {
    u32 param, pltt; /* the texture's place, size and format; its palette's place */
    int named;       /* 1: named, 0: no name found */
    int banks[2];    /* the banks it was looked up in (-1: none) */
    u32 changes[2];  /* and their change counts then */
    int hd;          /* whether replacements were looked for */
    int replacement; /* the texture drawn instead, or -1 */
    u32 pal_hash;    /* its palette's bytes when resolved (0: none): a fade rewrites them without a name */
    u32 tex_hash;    /* cutblack3: its texels' bytes (a sample) when it last earned a replacement (0: none) */
    int good;        /* the replacement last found by name (-1: none yet) */
    u32 waiting;     /* hd_load_late: its file is being read by a reader, asked at list walk `waiting` (0: no) */
    char good_name[112]; /* and the name that found it */
    char last_name[112]; /* the name resolved last (the log's "before") */
    int title;       /* nonzero if the texture belongs to a title that keeps Days' model (see hd_title_animations.h) */
    int title_on;    /* whether the title setting was on when the texture was looked up */
} Seen;

/* cutblack2: a hash of the texture's palette bytes now (0: no palette or none to read). A cutscene's fade
 * darkens the palette VRAM and writes it back by the CPU: nothing names those bytes (origin.c) while it is
 * dark or after it is restored, yet they are the very bytes the replacement was named by before. */
static u32 pal_hash(u32 param, u32 pltt)
{
    static const u16 bytes[8] = {0, 64, 8, 32, 512, 0, 16, 0};
    const u32 format = (param >> 26) & 7;
    const KhdaysVramPages *pages = khdays_vram_pages();
    const u32 address = pltt * (format == 2 ? 8u : 16u), n = bytes[format];
    const u8 *at;
    u32 h = 2166136261u;
    if (n == 0 || pages == NULL || address / KHDAYS_VRAM_PAGE >= KHDAYS_AREA_MAX_PAGES) {
        return 0;
    }
    at = pages->page[KHDAYS_AREA_TEXPAL][address / KHDAYS_VRAM_PAGE];
    if (at == NULL || address % KHDAYS_VRAM_PAGE + n > KHDAYS_VRAM_PAGE) {
        return 0;
    }
    at += address % KHDAYS_VRAM_PAGE;
    for (u32 i = 0; i < n; ++i) {
        h = (h ^ at[i]) * 16777619u;
    }
    return h | 1u; /* never 0 */
}

/* cutblack3: a hash of a sample of the texture's own texel bytes (never 0). A fade rewrites only the palette:
 * the texels stay the file's, so a slot whose texels hash the same as when it earned its replacement is the
 * same texture, whatever its palette is called now. Up to 1024 bytes spread over the whole texture. */
static u32 tex_hash(u32 param)
{
    static const u8 bits[8] = {0, 8, 2, 4, 8, 2, 8, 16};
    const u32 format = (param >> 26) & 7;
    const u32 w = 8u << ((param >> 20) & 7), h = 8u << ((param >> 23) & 7);
    const u32 size = w * h * bits[format] / 8u, address = (param & 0xffffu) * 8u;
    const KhdaysVramPages *pages = khdays_vram_pages();
    u32 hash = 2166136261u;
    if (size == 0 || pages == NULL) {
        return 0;
    }
    const u32 step = size > 1024u ? size / 1024u : 1u;
    const u8 first = khdays_tex8(pages, address);
    int varied = 0;
    for (u32 i = 0; i < size; i += step) {
        const u8 b = khdays_tex8(pages, address + i);
        varied |= b != first;
        hash = (hash ^ b) * 16777619u;
    }
    /* one byte throughout (unmapped or cleared VRAM, a flat texture): no identity to match by */
    return varied ? ((hash ^ (param & 0x3ff00000u)) | 1u) : 0u;
}

/* cutblack4: the replacements found by name, by their texels' content (tex_hash, which folds in the size and
 * format). A cutscene's cut leaves world textures with no name at all (the fade's CPU palette, VRAM mapped to the
 * CPU and back, textures copied again from RAM: hardware run55), after the fade too; a slot with no name whose
 * texels are those of a texture that earned a replacement by name is that texture. Open addressing, 8192 slots;
 * a hash seen with two different replacements is marked unusable (-2). */
#define CONTENT_SLOTS 8192u
static struct {
    u32 hash;
    int replacement;
} content[CONTENT_SLOTS];

static void content_put(u32 hash, int replacement)
{
    if (hash == 0u || replacement < 0) {
        return;
    }
    for (u32 i = 0, at = hash % CONTENT_SLOTS; i < 64u; ++i, at = (at + 1u) % CONTENT_SLOTS) {
        if (content[at].hash == 0u) {
            content[at].hash = hash;
            content[at].replacement = replacement;
            return;
        }
        if (content[at].hash == hash) {
            if (content[at].replacement != replacement) {
                content[at].replacement = -2; /* two textures share it: never guess */
            }
            return;
        }
    }
}

static int content_get(u32 hash)
{
    if (hash == 0u) {
        return -1;
    }
    for (u32 i = 0, at = hash % CONTENT_SLOTS; i < 64u; ++i, at = (at + 1u) % CONTENT_SLOTS) {
        if (content[at].hash == 0u) {
            return -1;
        }
        if (content[at].hash == hash) {
            return content[at].replacement >= 0 ? content[at].replacement : -1;
        }
    }
    return -1;
}

/* Whether what `s` was looked up in has changed since (`hd`: hd_on() now). */
static int stale(const Seen *s, int hd)
{
    for (int k = 0; k < 2; ++k) {
        if (s->banks[k] >= 0 && khdays_origin_bank_changes(s->banks[k]) != s->changes[k])
            return 1;
    }
    return s->hd != hd || (s->title != 0 && s->title_on != khdays_hd_title_animations_active());
}

static Seen *seen;
static int nseen, cap_seen;
/* Bumped each time a Seen entry's replacement is re-resolved in place (khdays_textures_shown, after its
 * banks changed), which does not change nseen: mark()'s answer memo must drop its stale answers then. */
static int seen_epoch;

/* A hash table to find `seen` by texture and palette: open addressing, each
 * slot holding an index + 1 (0 is empty). It doubles, and is filled again,
 * before it is half full, so it holds as many textures as are seen. */
static int *table;
static unsigned table_size; /* a power of two */

static unsigned slot_of(u32 param, u32 pltt)
{
    return (param * 2654435761u ^ pltt * 40503u) & (table_size - 1);
}

static Seen *seen_find(u32 param, u32 pltt)
{
    if (table == NULL)
        return NULL;
    for (unsigned i = slot_of(param, pltt), n = 0; n < table_size; i = (i + 1) & (table_size - 1), ++n) {
        const int k = table[i];
        if (k == 0)
            return NULL;
        if (seen[k - 1].param == param && seen[k - 1].pltt == pltt)
            return &seen[k - 1];
    }
    return NULL;
}

/* Puts `seen` entry `k` (its index + 1) into the table. */
static void table_put(int k)
{
    unsigned i = slot_of(seen[k - 1].param, seen[k - 1].pltt);
    while (table[i] != 0)
        i = (i + 1) & (table_size - 1);
    table[i] = k;
}

/* Doubles the table and puts every entry in again. 0 if there is no memory. */
static int table_grow(void)
{
    const unsigned size = table_size ? table_size * 2 : 1024;
    int *grown = (int *)calloc(size, sizeof(int));
    if (grown == NULL)
        return 0;
    free(table);
    table = grown;
    table_size = size;
    for (int k = 1; k <= nseen; ++k)
        table_put(k);
    return 1;
}

/* A new `seen` entry for this texture and palette (its other fields are the
 * caller's to fill), or NULL if there is no memory. */
static Seen *seen_add(u32 param, u32 pltt)
{
    if (nseen == cap_seen) {
        const int n = cap_seen ? cap_seen * 2 : 256;
        Seen *grown = (Seen *)realloc(seen, sizeof(Seen) * (size_t)n);
        if (grown == NULL)
            return NULL;
        seen = grown;
        cap_seen = n;
    }
    if ((unsigned)(nseen + 1) * 2 > table_size && !table_grow())
        return NULL;
    seen[nseen].param = param;
    seen[nseen].pltt = pltt;
    ++nseen;
    table_put(nseen);
    return &seen[nseen - 1];
}

/* --- The replacements ------------------------------------------------------------- */

/* The replacements, as many as the mods have. They are kept in blocks that
 * never move, so the renderer's thread can read an entry while another one is
 * added: block k holds BLOCK << k entries, so the blocks hold more entries
 * than an int can count. Only the game's thread adds entries. */
#define BLOCK 256
typedef struct Replacement {
    volatile LONG idle; /* (khdays_textures_set_idle) */
    volatile LONG let_go; /* the renderer has not drawn it for long and has no copy (khdays_textures_let_go) */
    KhdaysTextureReplacement texture;
    char *name;
    volatile LONG version; /* for one that changes, its version; else 0 */
    int dirty_from, dirty_to; /* its rows changed since khdays_textures_take_rows, [from, to); under `lock` */
    SRWLOCK lock;          /* for one that changes, guards its texels; for a `lockable` one, its texels' life */
    /* hd_tex_ram_mb: a texture read from a file (a mod's PNG or .kbc) can have its CPU texels freed once the GPU
     * has them and be read again from `src` when wanted. `lockable` is set when the entry is made (never later):
     * every reader (khdays_textures_read_begin) then holds `lock` shared, the free and the reload hold it
     * exclusive. state: 0 texels in memory, 1 freed (reloadable), 2 freed and the file would not read again. */
    char *src;
    int src_kind, src_alpha, src_least;
    volatile LONG lockable;
    volatile LONG state;
    volatile LONG waiting; /* asked of the reload worker, not yet seen ready by the caller (reloadq's `since`) */
    uint64_t sum; /* a .kbc's: its blocks' hash as they were read (0: none), khdays_textures_mend's */
} Replacement;
/* Read without the lock while the reload worker writes it: whoever sees 0 sees the texels stored before it too (the
 * Switch's processor may otherwise answer the two reads out of order, and a model would go a frame without). */
#define STATE(e) __atomic_load_n(&(e)->state, __ATOMIC_ACQUIRE)
#define STATE_SET(e, v) __atomic_store_n(&(e)->state, (v), __ATOMIC_RELEASE)
#define SRC_PNG 1
#define SRC_KBC 2       /* a .kbc as it is */
#define SRC_KBC_ADAPT 3 /* a .kbc through kbc_adapt (take_kbc's choice) */
typedef struct TexSource {
    const char *path;
    int kind, alpha, least;
    uint64_t sum;
} TexSource;
static Replacement *volatile blocks[32];
static volatile LONG nreplacements;
/* The bytes of texels the replacements keep (kept_bytes.h), by what they are: only add_alone (under `adding`) writes them;
 * the 5-minute "mem: consumers:" line reads them (a torn read of a 64-bit counter there is a line, not a decision). */
static volatile uint64_t kept_total, kept_on_demand, kept_changing;
static volatile LONG kept_registered;

void khdays_textures_kept(unsigned long long *total, unsigned long long *on_demand, unsigned long long *changing,
                          unsigned *registered)
{
    *total = kept_total;
    *on_demand = kept_on_demand;
    *changing = kept_changing;
    *registered = (unsigned)kept_registered;
}

/* Which block holds entry `id`. */
static unsigned long block_of(int id)
{
    unsigned long k;
    _BitScanReverse(&k, (unsigned long)id / BLOCK + 1);
    return k;
}

/* Entry `id` (which must exist). */
static Replacement *entry(int id)
{
    const unsigned long k = block_of(id);
    return &blocks[k][(unsigned)id - BLOCK * ((1u << k) - 1u)];
}

/* The Switch build's boot log asks for these (present_deko3d.cpp): whether the blocks are
 * still the zeroes BSS left them when the display comes up, before the game's own code runs. */
const void *khdays_textures_blocks_probe(int k)
{
    return k >= 0 && k < 32 ? (const void *)blocks[k] : NULL;
}

/* Entry `n` (the next one, not counted yet) with `name`, its block made if
 * needed. NULL if there is no memory. A block that is not a pointer is junk a
 * boot stage left there: the SD log hears of it, with every block, that the
 * hunt for the writer has its clue; a fresh block takes the junk one's place. */
static Replacement *new_entry(int n, const char *name)
{
    const unsigned long k = block_of(n);
    Replacement *e, *block = blocks[k];
    if (block != NULL && (size_t)block < 0x10000u) {
#ifdef KHDAYS_SWITCH
        char slots[32 * 12 + 1];
        size_t at = 0;
        for (int i = 0; i < 32; ++i) {
            at += (size_t)snprintf(slots + at, sizeof(slots) - at, " %llx",
                                   (unsigned long long)(size_t)blocks[i]);
        }
        log_present("textures: block %lu holds %p, not a pointer (entry %d, blocks:%s)",
                    k, (void *)block, n, slots);
#endif
        block = NULL; /* nothing to free: never a heap pointer */
    }
    if (block == NULL) {
        Replacement *fresh = (Replacement *)calloc((size_t)BLOCK << k, sizeof(Replacement));
        if (fresh == NULL)
            return NULL;
        blocks[k] = fresh;
        block = fresh;
#ifdef KHDAYS_SWITCH
        log_present("textures: block %lu made at %p", k, (void *)fresh);
#endif
    }
    e = entry(n);
    e->name = _strdup(name);
    return e->name != NULL ? e : NULL;
}

static unsigned name_hash(const char *name)
{
    unsigned h = 2166136261u;
    while (*name != '\0')
        h = (h ^ (unsigned char)*name++) * 16777619u;
    return h;
}

/* The replacements by name: open addressing, each slot an id + 1 (0 empty), doubled before half full. `indexed` of
 * them are in it: those added since are put in as one is looked for (names are never taken back). */
static int *by_name;
static unsigned by_name_size;
static int indexed;
static SRWLOCK by_name_lock = SRWLOCK_INIT;

static void index_entry(int id)
{
    if (*entry(id)->name == '\0')
        return; /* an id kept for a tile sheet, blank yet: name_kept_id puts it in */
    unsigned i = name_hash(entry(id)->name) & (by_name_size - 1);
    while (by_name[i] != 0)
        i = (i + 1) & (by_name_size - 1);
    by_name[i] = id + 1;
}

/* (`by_name_lock` held) */
static int find_indexed(const char *name, int n)
{
    if (2u * (unsigned)n >= by_name_size) {
        unsigned size = by_name_size ? by_name_size : 1024u;
        int *grown;
        while (2u * (unsigned)n >= size)
            size *= 2u;
        grown = (int *)calloc(size, sizeof(int));
        if (grown == NULL) { /* (no memory: one by one) */
            for (int i = 0; i < n; ++i) {
                if (strcmp(entry(i)->name, name) == 0)
                    return i;
            }
            return -1;
        }
        free(by_name);
        by_name = grown;
        by_name_size = size;
        indexed = 0;
    }
    while (indexed < n)
        index_entry(indexed++);
    for (unsigned i = name_hash(name) & (by_name_size - 1); by_name[i] != 0; i = (i + 1) & (by_name_size - 1)) {
        const int id = by_name[i] - 1; /* one name's ids stand in the order they were added */
        if (strcmp(entry(id)->name, name) == 0)
            return id < n ? id : -1; /* (another thread may have indexed past this one's count) */
    }
    return -1;
}

/* The index of the first replacement named `name` of the `n` there are, or -1. */
static int find_entry(const char *name, int n)
{
    int id;
    AcquireSRWLockExclusive(&by_name_lock);
    id = find_indexed(name, n);
    ReleaseSRWLockExclusive(&by_name_lock);
    return id;
}

int khdays_textures_replacements(void)
{
    return (int)InterlockedCompareExchange(&nreplacements, 0, 0);
}

const char *khdays_textures_name(int id)
{
    return id >= 0 && id < (int)InterlockedCompareExchange(&nreplacements, 0, 0) ? entry(id)->name : NULL;
}

int khdays_textures_known(const char *name)
{
    const int id = find_entry(name, (int)InterlockedCompareExchange(&nreplacements, 0, 0));
    return id >= 0 && (entry(id)->texture.rgba != NULL || entry(id)->state == 1) ? id : -1;
}

const KhdaysTextureReplacement *khdays_textures_replacement(int id)
{
    return id >= 0 && id < (int)InterlockedCompareExchange(&nreplacements, 0, 0) ? &entry(id)->texture : NULL;
}

/* The .kbc a mod has beside `name`'s PNG (scripts/bc_encode.py's container: "KBC1", width, height,
 * format, flags, then the block words): read into one kept buffer, `info` given the format bit
 * (KHDAYS_REPLACEMENT_BC1/BC3) and `flags` the file's own (bit 0: every alpha is 0 or 255). NULL when
 * the file cannot be read, `error` saying why. */
/* A .kbc's 20-byte header read: its size, format bit and flags, and how many block words follow. 0 when
 * it is not one the renderer takes, `error` saying why. */
static int kbc_head(const uint8_t *head, uint32_t *w, uint32_t *h, uint32_t *info, uint32_t *flags, uint32_t *words,
                    const char **error)
{
    uint32_t fmt;
    if (memcmp(head, "KBC1", 4) != 0) {
        *error = "not a KBC1 file";
        return 0;
    }
    *w = (uint32_t)head[4] | (uint32_t)head[5] << 8 | (uint32_t)head[6] << 16 | (uint32_t)head[7] << 24;
    *h = (uint32_t)head[8] | (uint32_t)head[9] << 8 | (uint32_t)head[10] << 16 | (uint32_t)head[11] << 24;
    fmt = (uint32_t)head[12] | (uint32_t)head[13] << 8 | (uint32_t)head[14] << 16 | (uint32_t)head[15] << 24;
    *flags = (uint32_t)head[16] | (uint32_t)head[17] << 8 | (uint32_t)head[18] << 16 | (uint32_t)head[19] << 24;
    if (*w == 0 || *w > 16384 || *h == 0 || *h > 16384 || (fmt != 1 && fmt != 3)) {
        *error = "bad size or format";
        return 0;
    }
    *words = khdays_bc_words(*w, *h, fmt == 1 ? 2u : 4u); /* every level's blocks (gfx/mips.h) */
    *info = fmt == 1 ? KHDAYS_REPLACEMENT_BC1 : KHDAYS_REPLACEMENT_BC3;
    return 1;
}

static uint32_t *kbc_read(const char *path, int *width, int *height, uint32_t *info, uint32_t *flags,
                          const char **error)
{
    FILE *f = fopen(path, "rb");
    uint8_t head[20];
    uint32_t w, h, words, *out;
    *error = "no file";
    if (f == NULL) {
        return NULL;
    }
    /* the blocks in one read, straight to their place: through the Switch's 1 KB stream buffer a 61 KB file was sixty
     * trips to the card, 10 to 20 ms (26 Dec: 894 ms for the 80 of a world's first room) */
    setvbuf(f, NULL, _IONBF, 0);
    if (fread(head, 1, sizeof(head), f) != sizeof(head)) {
        fclose(f);
        *error = "not a KBC1 file";
        return NULL;
    }
    if (!kbc_head(head, &w, &h, info, flags, &words, error)) {
        fclose(f);
        return NULL;
    }
    out = (uint32_t *)malloc((size_t)words * 4u);
    if (out == NULL) {
        fclose(f);
        *error = "no memory";
        return NULL;
    }
    if (fread(out, 4, words, f) != words) {
        free(out);
        fclose(f);
        *error = "short blocks";
        return NULL;
    }
    fclose(f);
    *width = (int)w;
    *height = (int)h;
    return out;
}

/* The same from a .kbc file's bytes in memory (room_cache's .kmc), copied into one kept buffer. */
static uint32_t *kbc_copy(const uint8_t *kbc, size_t size, int *width, int *height, uint32_t *info, uint32_t *flags,
                          const char **error)
{
    uint32_t w, h, words, *out;
    if (size < 20) {
        *error = "not a KBC1 file";
        return NULL;
    }
    if (!kbc_head(kbc, &w, &h, info, flags, &words, error)) {
        return NULL;
    }
    if ((size - 20) / 4u < words) {
        *error = "short blocks";
        return NULL;
    }
    out = (uint32_t *)malloc((size_t)words * 4u);
    if (out == NULL) {
        *error = "no memory";
        return NULL;
    }
    memcpy(out, kbc + 20, (size_t)words * 4u);
    *width = (int)w;
    *height = (int)h;
    return out;
}

/* --- hd_tex_ram_mb: the CPU texels of the textures read from a file, freed once the GPU has them -----------------
 * Who reads a replacement's texels (`rgba`) and when: the GPU upload (hd_deko3d.c place_wanted/fill on the render
 * thread, between read_begin/_end; the PC's gpu_hd.c likewise), native3d_deko3d.c's opaque scan (render thread),
 * this file's vet (game thread, as a list is shown), the animated faces / UI images / tile sheets (changing or
 * add_info ones: never freed here). Only an entry made by add_src with a file (`src`) and ON_DEMAND is `lockable`;
 * it is freed only after the GPU has it (khdays_textures_gpu_has) and while no reader holds its lock. */
static SRWLOCK lru_lock = SRWLOCK_INIT; /* guards `lru`; taken before an entry's lock only with TryAcquire */
static KhdaysTexLru lru;
static uint64_t cpu_cap_bytes; /* 0: no cap; the render thread sets it, the readers' threads look: __atomic only */
#define CPU_CAP() __atomic_load_n(&cpu_cap_bytes, __ATOMIC_RELAXED)

/* A BC3 picture's alphas (every level's) read the same by the shaders and the texture unit: kbc_adapt.h */
static void kbc_agree(uint32_t *words, int w, int h, uint32_t info)
{
    if ((info & KHDAYS_REPLACEMENT_BC1) == 0) {
        khdays_kbc_bc3_agree(words, khdays_bc_words((uint32_t)w, (uint32_t)h, 4u) / 4u);
    }
}

/* take_kbc's treatment of the blocks read (kbc_adapt.h): `words` as they are, or the adapted copy (the originals
 * freed); NULL (words freed, `why` said) when the material would not draw the same. Also the reload's, so a
 * reloaded texture is the one first registered. */
static uint32_t *kbc_adapt(uint32_t *words, int w, int h, uint32_t *info, uint32_t flags, int alpha, int least,
                           int more, const char **why)
{
    const int choice =
        khdays_kbc_choice((*info & KHDAYS_REPLACEMENT_BC1) != 0, (flags & 1u) != 0, alpha, least, more, why);
    if (choice == KHDAYS_KBC_REFUSE) {
        free(words); /* an opaque material's BC3 draws its own alpha; a cut-out's soft one would all draw */
        return NULL;
    }
    if (choice == KHDAYS_KBC_TO_BC1) {
        /* hd_bc_more: the colour blocks alone, as BC1 (kbc_adapt.h), every level's */
        const uint32_t n = khdays_bc_words((uint32_t)w, (uint32_t)h, 2u);
        uint32_t *bc1 = (uint32_t *)malloc((size_t)n * 4u);
        if (bc1 == NULL) {
            free(words);
            *why = "no memory for the BC1 copy";
            return NULL;
        }
        khdays_kbc_bc3_to_bc1(words, bc1, n / 2u);
        free(words);
        words = bc1;
        *info = KHDAYS_REPLACEMENT_BC1;
    } else if (choice == KHDAYS_KBC_CUT_BASE) {
        /* hd_bc_more: the base level's alphas cut at the material's cutoff, the smaller ones' made of it (kbc_adapt.h) */
        uint8_t *plane = (uint8_t *)malloc((size_t)w * (size_t)h);
        if (plane == NULL) {
            free(words);
            *why = "no memory for the cut";
            return NULL;
        }
        khdays_kbc_bc3_cut_base(words, (uint32_t)((w + 3) / 4) * (uint32_t)((h + 3) / 4), (uint32_t)least);
        khdays_kbc_bc3_cut_smaller(words, (uint32_t)w, (uint32_t)h, plane);
        free(plane);
    } else {
        kbc_agree(words, w, h, *info);
    }
    return words;
}

static void free_texels(const Replacement *e, void *texels)
{
    if (e->src_kind == SRC_PNG) {
        khdays_png_free((uint8_t *)texels);
    } else {
        free(texels);
    }
}

/* The blocks' hash, 64 bits a step */
static uint64_t blocks_sum(const uint32_t *words, int w, int h, uint32_t info)
{
    const uint32_t n = khdays_bc_words((uint32_t)w, (uint32_t)h, (info & KHDAYS_REPLACEMENT_BC1) != 0 ? 2u : 4u);
    uint64_t sum = 0x9e3779b97f4a7c15ull ^ n;
    for (uint32_t i = 0; i + 1u < n; i += 2u) {
        uint64_t v;
        memcpy(&v, words + i, 8);
        sum = (sum ^ v) * 0x100000001b3ull;
        sum ^= sum >> 29;
    }
    return sum | 1ull;
}

/* Entry `id` (state 1, its lock held exclusive): its file read again exactly as the first time. 0 and state 2 when
 * the file is gone or is not the same texture (never different texels under the same size). */
static uint32_t *read_again(const Replacement *e, const char **why)
{
    uint32_t *words = NULL, info = 0, flags = 0;
    int w = 0, h = 0;
    const char *error = "no memory";
    if (e->src_kind == SRC_PNG) {
        words = (uint32_t *)khdays_png_read(e->src, &w, &h, &error);
    } else {
        words = kbc_read(e->src, &w, &h, &info, &flags, &error);
        if (words != NULL && e->src_kind == SRC_KBC_ADAPT) {
            words = kbc_adapt(words, w, h, &info, flags, e->src_alpha, e->src_least,
                              (khdays_host_graphics_flags() & KHDAYS_HOST_HD_BC_MORE) != 0, &error);
        } else if (words != NULL) {
            kbc_agree(words, w, h, info);
        }
    }
    if (words != NULL && (w != e->texture.width || h != e->texture.height ||
                          (e->src_kind != SRC_PNG && (info | KHDAYS_REPLACEMENT_ON_DEMAND) != e->texture.info))) {
        free_texels(e, words);
        words = NULL;
        error = "it is not the texture first read";
    }
    *why = error;
    return words;
}

/* Entry `id`'s texels in memory again (state 1, its lock held exclusive) */
static void texels_back(int id, Replacement *e, const uint32_t *words)
{
    const uint64_t bytes = khdays_replacement_bytes(e->texture.width, e->texture.height, e->texture.info);
    InterlockedExchangePointer((void *volatile *)&e->texture.rgba, (void *)words);
    STATE_SET(e, 0);
    InterlockedAdd64((volatile LONG64 *)&kept_total, (LONG64)bytes);
    InterlockedAdd64((volatile LONG64 *)&kept_on_demand, (LONG64)bytes);
    AcquireSRWLockExclusive(&lru_lock);
    khdays_texlru_reloaded(&lru, (uint32_t)id);
    ReleaseSRWLockExclusive(&lru_lock);
}

static int reload_locked(int id, Replacement *e)
{
    const char *error;
    uint32_t *words = read_again(e, &error);
    if (words == NULL) {
        STATE_SET(e, 2);
        fprintf(stderr, "textures: %s cannot be read again (%s): it is not drawn\n", e->src, error);
#ifdef KHDAYS_SWITCH
        log_present("textures: %s cannot be read again (%s): it is not drawn", e->src, error);
#endif
        return 0;
    }
    texels_back(id, e, words);
    return 1;
}

/* A .kbc's blocks checked against what its file held, just before they go to the card (the render thread, no lock held):
 * something wrote over the first 224 bytes of the Twilight Town portal's smog_d (22 Dec: white and purple blocks on
 * it). 1: they differed; their first bytes are logged (whose they are names the writer) and the file's are in their
 * place. The old memory is left alone, never freed: something else still writes there. */
int khdays_textures_mend(int id)
{
    static int said;
    Replacement *e;
    int differed = 0;
    if (id < 0 || id >= (int)InterlockedCompareExchange(&nreplacements, 0, 0)) {
        return 0;
    }
    e = entry(id);
    if (!e->lockable || e->sum == 0u) {
        return 0;
    }
    AcquireSRWLockExclusive(&e->lock);
    if (e->state == 0 && e->texture.rgba != NULL &&
        blocks_sum(e->texture.rgba, e->texture.width, e->texture.height, e->texture.info) != e->sum) {
        const uint32_t *was = e->texture.rgba;
        const uint32_t n = khdays_bc_words((uint32_t)e->texture.width, (uint32_t)e->texture.height,
                                           (e->texture.info & KHDAYS_REPLACEMENT_BC1) != 0 ? 2u : 4u);
        const char *error;
        uint32_t *words = read_again(e, &error);
        uint32_t from = 0, to = n;
        differed = 1;
        if (words != NULL) {
            while (from < n && words[from] == was[from]) {
                ++from;
            }
            while (to > from && words[to - 1u] == was[to - 1u]) {
                --to;
            }
        }
        if (said < 16) {
            char hex[65 * 9];
            size_t at = 0;
            ++said;
            hex[0] = 0;
            for (uint32_t i = from; i < to && i < from + 64u; ++i) {
                at += (size_t)snprintf(hex + at, sizeof(hex) - at, " %08x", was[i]);
            }
            fprintf(stderr, "textures: %s was written over in memory\n", e->name);
#ifdef KHDAYS_SWITCH
            log_present("textures: MENDED: %s (%dx%d, at %p) was written over in memory, bytes %u to %u of %u; %s:%s",
                        e->name, e->texture.width, e->texture.height, (const void *)was, from * 4u, to * 4u, n * 4u,
                        words != NULL ? "read again" : error, hex);
#endif
        }
        if (words != NULL) {
            InterlockedExchangePointer((void *volatile *)&e->texture.rgba, words);
        }
    }
    ReleaseSRWLockExclusive(&e->lock);
    return differed;
}

static void trim(void);
/* Entry `id`'s texels in memory if they can be: read again when freed. Not called with `id`'s lock held. */
static unsigned long long reloads_worker, reloads_sync; /* whole run: reads again by the worker / on the asking thread */
static int make_resident(int id, int on_worker)
{
    Replacement *e = entry(id);
    int ok;
    if (!e->lockable || STATE(e) == 0) {
        return e->texture.rgba != NULL;
    }
    AcquireSRWLockExclusive(&e->lock);
    if (e->state == 1) {
        ok = reload_locked(id, e);
        ReleaseSRWLockExclusive(&e->lock);
        if (ok) {
            InterlockedAdd64((volatile LONG64 *)(on_worker ? &reloads_worker : &reloads_sync), 1);
            trim(); /* the reload may have passed the cap: another one goes */
        }
        return ok;
    }
    ok = e->state == 0;
    ReleaseSRWLockExclusive(&e->lock);
    return ok;
}

/* Frees `id`'s texels (the lru lock held): only when nobody holds its lock -- a reader or a reload makes it wait. */
static int evict_locked(uint32_t id)
{
    Replacement *e = entry((int)id);
    void *old;
    uint64_t bytes;
    if (!e->lockable || !TryAcquireSRWLockExclusive(&e->lock)) {
        return 0;
    }
    if (e->state != 0 || e->texture.rgba == NULL) {
        ReleaseSRWLockExclusive(&e->lock);
        return 0;
    }
    old = (void *)e->texture.rgba;
    InterlockedExchangePointer((void *volatile *)&e->texture.rgba, NULL);
    STATE_SET(e, 1);
    free_texels(e, old);
    bytes = khdays_replacement_bytes(e->texture.width, e->texture.height, e->texture.info);
    InterlockedAdd64((volatile LONG64 *)&kept_total, -(LONG64)bytes);
    InterlockedAdd64((volatile LONG64 *)&kept_on_demand, -(LONG64)bytes);
    khdays_texlru_evicted(&lru, id);
    ReleaseSRWLockExclusive(&e->lock);
    return 1;
}

/* Frees the least recently needed texels the GPU holds until the bytes kept are under `cap` (0: none). */
static void trim_to(uint64_t cap)
{
    int busy = 0;
    if (cap == 0u) {
        return;
    }
    AcquireSRWLockExclusive(&lru_lock);
    while (busy < 64) {
        const int64_t v = khdays_texlru_victim(&lru, cap);
        if (v < 0) {
            break;
        }
        if (!evict_locked((uint32_t)v)) {
            khdays_texlru_touch(&lru, (uint32_t)v); /* held right now: it is not the least recently needed */
            ++busy;
        }
    }
    ReleaseSRWLockExclusive(&lru_lock);
}

static void trim(void)
{
    trim_to(CPU_CAP());
}

unsigned long long khdays_textures_make_room(unsigned long long bytes)
{
    unsigned long long before, after, n;
    khdays_textures_lru_stats(&n, &n, &n, &before);
    if (before != 0u) {
        trim_to(before > bytes ? before - bytes : 1u);
    }
    khdays_textures_lru_stats(&n, &n, &n, &after);
    return before > after ? before - after : 0u;
}

static volatile LONG memory_low; /* little memory left: the cap is halved (khdays_texlru_low) */
void khdays_textures_memory_free(unsigned long long bytes)
{
    InterlockedExchange(&memory_low, khdays_texlru_low((int)memory_low, bytes)); /* taken by the next set, once a frame */
}

void khdays_textures_set_cpu_cap_mb(unsigned mb)
{
    const uint64_t cap = ((uint64_t)mb * 1048576ull) >> (memory_low != 0 ? 1 : 0);
    if (cap != CPU_CAP()) {
        __atomic_store_n(&cpu_cap_bytes, cap, __ATOMIC_RELAXED);
        trim();
    }
}

void khdays_textures_gpu_has(int id)
{
    if (id >= 0 && id < (int)InterlockedCompareExchange(&nreplacements, 0, 0) && entry(id)->lockable) {
        AcquireSRWLockExclusive(&lru_lock);
        khdays_texlru_release_ok(&lru, (uint32_t)id);
        ReleaseSRWLockExclusive(&lru_lock);
        trim();
    }
}

void khdays_textures_gpu_lost(int id)
{
    if (id >= 0 && id < (int)InterlockedCompareExchange(&nreplacements, 0, 0) && entry(id)->lockable) {
        AcquireSRWLockExclusive(&lru_lock);
        khdays_texlru_card_lost(&lru, (uint32_t)id);
        ReleaseSRWLockExclusive(&lru_lock);
    }
}

int khdays_textures_evicted(int id)
{
    return id >= 0 && id < (int)InterlockedCompareExchange(&nreplacements, 0, 0) && STATE(entry(id)) == 1;
}

int khdays_textures_reload(int id)
{
    return id >= 0 && id < (int)InterlockedCompareExchange(&nreplacements, 0, 0) && make_resident(id, 0);
}

/* --- the reload worker (core 2): freed texels read again off the render thread ---------------------------------------
 * Lock order (outermost first): entry lock -> lru_lock (reload_locked, blocking); lru_lock -> entry lock only by
 * TryAcquire (evict_locked, so it never waits); rq_lock is a leaf: nothing else is taken while it is held, and the
 * worker takes it only with no entry or lru lock held (pop, then reload, then done). No cycle. */
#ifdef KHDAYS_SWITCH
/* switch_sys.c. The readers go on core 2: beside the game's tasks and the HUD's worker (0x3a) on core 3, a reader (0x3b,
 * the lowest an application has) had no turn while they ran and the window's thread waited for the picture it held: 29
 * Dec, 1.8 s for some 20 pictures, 1.2 s of them the tasks'. Core 2 is 1-2 % busy in play, and what must be on time
 * there, the sound and the two helpers, runs before a reader. */
int khdays_switch_sys_pin(int core, const char *who);
int khdays_switch_sys_pin_shared(int fallback, const char *who);
#define READERS_CORE 2
static SRWLOCK rq_lock = SRWLOCK_INIT;
static pthread_cond_t rq_cond = PTHREAD_COND_INITIALIZER;
static KhdaysReloadQ rq;
static pthread_t rq_thread;
static int rq_state; /* rq_lock: 0 not started, 1 running, -1 stopped or never made (read on the asking thread) */
static volatile uint64_t rq_frame; /* the render thread's frame number (khdays_textures_set_frame) */

static void *reload_main(void *arg)
{
    (void)arg;
    khdays_switch_sys_pin(READERS_CORE, "the textures' reload");
    AcquireSRWLockExclusive(&rq_lock);
    for (;;) {
        int64_t id;
        while (rq_state == 1 && rq.count == 0u) {
            pthread_cond_wait(&rq_cond, &rq_lock);
        }
        if (rq_state != 1) {
            break;
        }
        id = khdays_reloadq_pop(&rq);
        ReleaseSRWLockExclusive(&rq_lock);
        make_resident((int)id, 1); /* the entry's lock exclusive, exactly as a read_begin's reload */
        AcquireSRWLockExclusive(&rq_lock);
        khdays_reloadq_done(&rq, (uint32_t)id);
    }
    ReleaseSRWLockExclusive(&rq_lock);
    return NULL;
}

/* 1 when the worker runs (started on first need). */
static int reload_worker(void)
{
    int on;
    AcquireSRWLockExclusive(&rq_lock);
    if (rq_state == 0) {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 512 * 1024); /* stb's decode is iterative */
        rq_state = pthread_create(&rq_thread, &attr, reload_main, NULL) == 0 ? 1 : -1;
        pthread_attr_destroy(&attr);
    }
    on = rq_state == 1;
    ReleaseSRWLockExclusive(&rq_lock);
    return on;
}

void khdays_textures_set_frame(uint64_t frame)
{
    rq_frame = frame;
}

static void loads_stop(void);
void khdays_textures_reload_stop(void)
{
    int joined;
    loads_stop();
    AcquireSRWLockExclusive(&rq_lock);
    joined = rq_state == 1;
    rq_state = -1;
    pthread_cond_broadcast(&rq_cond);
    ReleaseSRWLockExclusive(&rq_lock);
    if (joined) {
        pthread_join(rq_thread, NULL);
    }
}

/* The caller found `id` ready (or lost): the frames it waited are counted once. */
static void reload_seen(int id)
{
    AcquireSRWLockExclusive(&rq_lock);
    khdays_reloadq_seen(&rq, (uint32_t)id, rq_frame);
    ReleaseSRWLockExclusive(&rq_lock);
}

static int reload_ask(int id)
{
    int r;
    AcquireSRWLockExclusive(&rq_lock);
    r = khdays_reloadq_push(&rq, (uint32_t)id, rq_frame);
    ReleaseSRWLockExclusive(&rq_lock);
    if (r == 1) {
        pthread_cond_signal(&rq_cond);
    }
    return r;
}

void khdays_textures_reload_stats(unsigned long long *worker, unsigned long long *sync, unsigned long long *waits,
                                  unsigned long long *wait_sum, unsigned long long *wait_max)
{
    *worker = reloads_worker;
    *sync = reloads_sync;
    AcquireSRWLockExclusive(&rq_lock);
    *waits = rq.waits_n;
    *wait_sum = rq.waits_sum;
    *wait_max = rq.waits_max;
    ReleaseSRWLockExclusive(&rq_lock);
}
#else
void khdays_textures_set_frame(uint64_t frame) { (void)frame; }
static void loads_stop(void);
void khdays_textures_reload_stop(void) { loads_stop(); }
static int reload_worker(void) { return 0; }
static void reload_seen(int id) { (void)id; }
static int reload_ask(int id) { (void)id; return -1; }
void khdays_textures_reload_stats(unsigned long long *worker, unsigned long long *sync, unsigned long long *waits,
                                  unsigned long long *wait_sum, unsigned long long *wait_max)
{
    *worker = reloads_worker;
    *sync = reloads_sync;
    *waits = *wait_sum = *wait_max = 0u;
}
#endif

int khdays_textures_reload_ask(int id)
{
    if (id < 0 || id >= (int)InterlockedCompareExchange(&nreplacements, 0, 0) || !entry(id)->lockable ||
        STATE(entry(id)) != 1 || !reload_worker()) {
        return -1;
    }
    const int asked = reload_ask(id);
    if (asked >= 0) {
        InterlockedExchange(&entry(id)->waiting, 1); /* seen ready by try_resident: the frames waited stay counted */
    }
    return asked;
}

int khdays_textures_try_resident(int id)
{
    Replacement *e;
    if (id < 0 || id >= (int)InterlockedCompareExchange(&nreplacements, 0, 0)) {
        return -1;
    }
    e = entry(id);
    if (e->lockable && STATE(e) == 1) {
        if (!reload_worker()) {
            return make_resident(id, 0) ? 1 : -1; /* no worker (the PC, or it did not start): as before */
        }
        if (reload_ask(id) >= 0) {
            InterlockedExchange(&e->waiting, 1);
        }
        if (STATE(e) == 0) { /* the worker was quick */
            InterlockedExchange(&e->waiting, 0);
            reload_seen(id);
            return 1;
        }
        return 0;
    }
    if (e->waiting) {
        InterlockedExchange(&e->waiting, 0);
        reload_seen(id);
    }
    return STATE(e) == 0 && e->texture.rgba != NULL ? 1 : -1;
}

void khdays_textures_lru_stats(unsigned long long *evicted_n, unsigned long long *evicted_bytes,
                               unsigned long long *reloaded_n, unsigned long long *resident_bytes)
{
    AcquireSRWLockExclusive(&lru_lock);
    *evicted_n = lru.evicted_n;
    *evicted_bytes = lru.evicted_bytes;
    *reloaded_n = lru.reloaded_n;
    *resident_bytes = lru.resident_bytes;
    ReleaseSRWLockExclusive(&lru_lock);
}

/* One adder at a time (a model built on a worker adds its textures while the game's thread may too):
 * defined below with add_alone; every registration goes through it, so the entry count only ever
 * grows (a stale count would leave entries above it unseen and unplaced). */
static int add(const char *name, int width, int height, const uint32_t *texels, uint32_t info, int changing);
static int add_src(const char *name, int width, int height, const uint32_t *texels, uint32_t info, int changing,
                   const TexSource *src, int *taken);

/* The .kbc (hd_bc, KHDAYS_HOST_HD_BC) a mod has for `name`'s texture: graphics/<name>.kbc as the
 * PNG's own name, else the "<file>/tex/<texture>" one (as the PNG lookup below), registered at the
 * next index. -1 when there is none or it cannot be read: the PNG is tried then. */
static int blocks_for(const char *name, u32 param)
{
    char relative[200], path[MAX_PATH];
    const char *error;
    int width, height, ow, oh, id, taken = 0;
    uint32_t info, flags, *words;
    snprintf(relative, sizeof(relative), "graphics/%s.kbc", name);
    if (!khdays_mods_find(relative, path, sizeof(path))) {
        const char *at = strrchr(name, '@');
        if (at == NULL || strstr(name, "/tex/") == NULL) {
            return -1;
        }
        snprintf(relative, sizeof(relative), "graphics/%.*s.kbc", (int)(at - name), name);
        if (!khdays_mods_find(relative, path, sizeof(path))) {
            return -1;
        }
    }
    words = kbc_read(path, &width, &height, &info, &flags, &error);
    if (words == NULL) {
        fprintf(stderr, "textures: %s cannot be read (%s): the PNG is tried\n", path, error);
        return -1;
    }
    kbc_agree(words, width, height, info);
    khdays_tex_size(param, &ow, &oh);
    if (param != 0 && (width % ow != 0 || height % oh != 0 || width / ow != height / oh)) { /* 0: read ahead */
        fprintf(stderr, "textures: %s is %dx%d, not a whole multiple of the original's %dx%d: stretched\n", path,
                width, height, ow, oh);
    }
    {
        TexSource from;
        from.path = path;
        from.kind = SRC_KBC;
        from.sum = blocks_sum(words, width, height, info);
        from.alpha = from.least = 0;
        id = add_src(name, width, height, words, info | KHDAYS_REPLACEMENT_ON_DEMAND, 0, &from, &taken);
    }
    if (id < 0) {
        free(words); /* add_alone said why */
        return -1;
    }
    if (!taken) {
        free(words); /* the name was registered while this one was read */
    } else if (trace) {
        fprintf(stderr, "textures: %s drawn instead from %s (%dx%d, %s)\n", name, path, width, height,
                (info & KHDAYS_REPLACEMENT_BC1) != 0 ? "BC1" : "BC3");
    }
    return id;
}

/* The replacement a mod has for `name` (mods/<Mod>/graphics/<name>.png),
 * read once. -1 if there is none, or it cannot be read. */
static int replacement_for_body(const char *name, u32 param);
static int replacement_for(const char *name, u32 param)
{
    const unsigned long long at = khdays_stall_part_now(); /* STALLPARTS */
    const int id = replacement_for_body(name, param);
    khdays_stall_part_add(KHDAYS_STALL_MOD, at);
    return id;
}
static int replacement_for_body(const char *name, u32 param)
{
    char relative[200], path[MAX_PATH];
    const char *error = NULL;
    int width, height, ow, oh, n = (int)InterlockedCompareExchange(&nreplacements, 0, 0);
    u8 *pixels;
    int id, taken = 0;
    const int known = find_entry(name, n);
    if (known >= 0)
        return known;
    if ((khdays_host_graphics_flags() & KHDAYS_HOST_HD_BC) != 0) {
        const int bc = blocks_for(name, param);
        if (bc >= 0)
            return bc;
    }
    snprintf(relative, sizeof(relative), "graphics/%s.png", name);
    if (!khdays_mods_find(relative, path, sizeof(path))) {
        /* one for the texture whatever its palette: <file>/tex/<texture>.png */
        const char *at = strrchr(name, '@');
        if (at == NULL || strstr(name, "/tex/") == NULL) {
            return -1;
        }
        snprintf(relative, sizeof(relative), "graphics/%.*s.png", (int)(at - name), name);
        if (!khdays_mods_find(relative, path, sizeof(path))) {
            return -1;
        }
    }
    {
        const unsigned long long decode_at = khdays_phase_start(); /* KHDAYS_PROFILE (phases.h) */
        pixels = khdays_png_read(path, &width, &height, &error);
        khdays_phase_end(KHDAYS_PHASE_HD_DECODE, decode_at);
    }
    if (pixels == NULL) {
        fprintf(stderr, "textures: %s cannot be read (%s): the game's own is drawn\n", path, error);
        return -1;
    }
    khdays_tex_size(param, &ow, &oh);
    if (param != 0 && (width % ow != 0 || height % oh != 0 || width / ow != height / oh)) { /* 0: read ahead */
        fprintf(stderr, "textures: %s is %dx%d, not a whole multiple of the original's %dx%d: stretched\n", path, width,
                height, ow, oh);
    }
    {
        TexSource from;
        from.path = path;
        from.kind = SRC_PNG;
        from.sum = 0u;
        from.alpha = from.least = 0;
        id = add_src(name, width, height, (const uint32_t *)pixels, KHDAYS_REPLACEMENT_ON_DEMAND, 0, &from, &taken);
    }
    if (id < 0) {
        khdays_png_free(pixels); /* add_alone said why */
        return -1;
    }
    if (!taken) {
        khdays_png_free(pixels); /* the name was registered while this one was read */
    } else if (trace) {
        fprintf(stderr, "textures: %s drawn instead from %s (%dx%d)\n", name, path, width, height);
    }
    return id;
}

/* --- hd_load_late: a texture's FIRST read off the game's thread ----------------------------------------------------
 * A mod's texture shown for the first time was found, read from the card and decoded inside the frame that showed it: a
 * new room's or character's took up to 412 ms (21 Dec). Its name is given to a worker (core 2) instead, the game's own
 * texture drawn until the file is in memory; what is asked for while the screen is all black or white (a fade) is waited
 * for by the first list after it, read by both threads, so what a fade uncovers has its HD textures (25 Dec: the black
 * screen's own frames waited, 441 ms at worst). The worker only reads and registers (replacement_for_body: the mods'
 * lookup, the PNG reader and add_src are each safe beside the game's thread); the list walk alone touches `seen`.
 * ld_lock is a leaf: nothing is taken or read from the card while it is held. */
static volatile int load_late, load_unseen;
void khdays_textures_set_load_late(int on)
{
    load_late = on != 0;
}
void khdays_textures_screen_unseen(int unseen)
{
    load_unseen = unseen != 0;
}
static int black_owed; /* the list walk's: a black screen's list asked for textures not read yet */
static unsigned late_asked, late_waited, late_lists_max; /* since the last log line */
#if defined(KHDAYS_SWITCH) || defined(TEXTURES_LATE_TEST)
#include <pthread.h>
#include <strings.h> /* strncasecmp */
#define LOADS 256
enum { LOAD_FREE, LOAD_QUEUED, LOAD_READING, LOAD_DONE };
typedef struct Load {
    char name[160];
    u32 param;
    unsigned order; /* asked in this order, read in it */
    int state, id;
} Load;
static Load loads[LOADS];
static unsigned load_order;
static pthread_mutex_t ld_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ld_cond = PTHREAD_COND_INITIALIZER, ld_done = PTHREAD_COND_INITIALIZER;
static pthread_t ld_thread, ld_second; /* the second reads asks only: a file's names are the first's to walk */
static int ld_have_second; /* ld_lock */
/* A third reads asks only while the screen is black or its uncovering waits for them (30 Dec: 12 pictures left to the
 * game's thread as a fade ended, 312 ms). In play it sleeps: the two on core 2 do. */
static pthread_t ld_third;
static int ld_have_third, ld_finishing; /* ld_lock */
static int ld_state; /* ld_lock: 0 not started, 1 running, -1 stopped or never made */
/* hd_ahead: a loaded file's names, walked by the worker between a list's own asks. What the mods' folder for the file
 * holds is looked at, not every texture with every palette: 1221zc asked for thousands of names no mod has, some
 * 0.5 ms each, and a list's own texture waited 176 lists behind them. */
typedef struct Ahead {
    struct Ahead *next;
    char file[128];            /* its textures and palettes are listed on the first step ( : given) */
    int again;                 /* the entry looked at next for texels to read again, -1 all looked at */
    char *textures, *palettes; /* a line each */
    char *names;               /* the folder's, a line each, from the first step on */
    const char *at;            /* the one looked at next */
} Ahead;
static Ahead *ahead_first, *ahead_last; /* ld_lock */
static unsigned ahead_read; /* ld_lock: textures read ahead since the last log line */
static unsigned again_read; /* ld_lock: of those freed since, read again ahead */

static void ahead_free(Ahead *a)
{
    free(a->textures);
    free(a->palettes);
    free(a->names);
    free(a);
}

typedef struct Lines {
    char *text;
    size_t len, room;
} Lines;
static void lines_add(void *ctx, const char *name)
{
    Lines *l = (Lines *)ctx;
    const size_t n = strlen(name);
    if (l->len + n + 2 > l->room) {
        const size_t room = (l->room + n + 2) * 2;
        char *grown = (char *)realloc(l->text, room);
        if (grown == NULL) {
            return;
        }
        l->text = grown;
        l->room = room;
    }
    memcpy(l->text + l->len, name, n);
    l->text[l->len + n] = '\n';
    l->len += n + 1;
    l->text[l->len] = '\0';
}

/* The line of `lines` whose end (after its last '/', where `leaf`) is `n` bytes the same as `name`, case aside. */
static const char *line_named(const char *lines, const char *name, int n, int leaf, int *len)
{
    while (*lines != '\0') {
        const int whole = (int)strcspn(lines, "\n");
        const char *from = lines;
        for (int k = 0; leaf && k < whole; ++k) {
            from = lines[k] == '/' ? lines + k + 1 : from;
        }
        if (whole - (int)(from - lines) == n && strncasecmp(from, name, (size_t)n) == 0) {
            *len = whole;
            return lines;
        }
        lines += whole + (lines[whole] == '\n');
    }
    return NULL;
}

/* Texels freed since the last time `a`'s file was loaded, its textures' and its models' ("<file>/..."), read again before
 * they are drawn; those the GPU still has are left. 1 one read, 0 none left (or a quarter of the cap already waits for its
 * first draw). Until 29 Dec only the names never read were looked at, so a room or a character met again was read by the
 * window's thread, inside the frame that drew it. */
static int again_step(Ahead *a)
{
    const int count = (int)InterlockedCompareExchange(&nreplacements, 0, 0);
    int n = (int)strcspn(a->textures, "\n");
    const char *tex = strstr(a->textures, "/tex/");
    if (tex == NULL || tex >= a->textures + n || CPU_CAP() == 0u) {
        return 0;
    }
    n = (int)(tex - a->textures) + 1; /* the '/' too: "wd_tt#2/" is not "wd_tt#28/" */
    for (; a->again < count; ++a->again) {
        const int id = a->again;
        const char *name;
        unsigned long long unseen;
        int card;
        if (STATE(entry(id)) != 1) {
            continue;
        }
        name = entry(id)->name;
        if (name == NULL || strncasecmp(name, a->textures, (size_t)n) != 0) {
            continue;
        }
        AcquireSRWLockExclusive(&lru_lock);
        card = lru.s[id].card;
        unseen = khdays_texlru_unseen(&lru);
        ReleaseSRWLockExclusive(&lru_lock);
        if (card) {
            continue;
        }
        if (unseen > CPU_CAP() / 4u) {
            return 0;
        }
        ++a->again;
        make_resident(id, 1);
        return 1;
    }
    return 0;
}

/* One name of `a`'s folder: 2 its texture read, 3 one read again, 1 not one to read, 0 `a` is done. No lock held. */
static int ahead_step(Ahead *a)
{
    char name[160];
    const char *file, *at, *texture, *palette;
    int n, tn, pn;
    if (a->file[0] != '\0') {
        Lines t = {NULL, 0, 0}, p = {NULL, 0, 0};
        khdays_names_file_textures(a->file, lines_add, &t);
        khdays_names_file_palettes(a->file, lines_add, &p);
        a->textures = t.text;
        a->palettes = p.text;
        a->file[0] = '\0';
        return t.text != NULL && p.text != NULL;
    }
    if (a->again >= 0) {
        if (again_step(a)) {
            return 3;
        }
        a->again = -1;
    }
    if (a->names == NULL) {
        Lines l = {NULL, 0, 0};
        char folder[200];
        int whole = (int)strcspn(a->textures, "\n");
        while (whole > 0 && a->textures[whole - 1] != '/') {
            --whole;
        }
        if (whole == 0 || snprintf(folder, sizeof(folder), "graphics/%.*s", whole - 1, a->textures) >= (int)sizeof(folder) ||
            khdays_mods_folder_names(folder, lines_add, &l) <= 0 || l.text == NULL) {
            free(l.text);
            return 0; /* no mod has any (or the index is not made yet: their first draw reads them) */
        }
        a->names = l.text;
        a->at = a->names;
    }
    if (*a->at == '\0') {
        return 0;
    }
    file = a->at;
    n = (int)strcspn(file, "\n");
    a->at += n + (file[n] == '\n');
    if (n < 5 || (strncmp(file + n - 4, ".kbc", 4) != 0 && strncmp(file + n - 4, ".png", 4) != 0) || file[0] == '.') {
        return 1;
    }
    at = (const char *)memchr(file, '@', (size_t)n);
    if (at == NULL) {
        return 1; /* one for every palette: its name is known at the draw */
    }
    texture = line_named(a->textures, file, (int)(at - file), 1, &tn);
    palette = texture != NULL ? line_named(a->palettes, at + 1, n - 5 - (int)(at - file), 0, &pn) : NULL;
    if (palette == NULL || snprintf(name, sizeof(name), "%.*s@%.*s", tn, texture, pn, palette) >= (int)sizeof(name) ||
        find_entry(name, (int)InterlockedCompareExchange(&nreplacements, 0, 0)) >= 0) {
        return 1;
    }
    if (CPU_CAP() != 0u) {
        /* A quarter of the cap for what no draw has asked for yet; the room is made of what the card has already. (Until
         * 26 Dec: nothing with three quarters of the cap in use, so nothing at all once a session had filled it, some
         * three rooms: 184 to 281 ms at each fade's end.) */
        unsigned long long unseen;
        AcquireSRWLockExclusive(&lru_lock);
        unseen = khdays_texlru_unseen(&lru);
        ReleaseSRWLockExclusive(&lru_lock);
        if (unseen > CPU_CAP() / 4u) {
            return 0;
        }
    }
    return replacement_for_body(name, 0) >= 0 ? 2 : 1;
}

/* One ask read, by the worker or a list that waits. ld_lock held, let go meanwhile. */
static void load_read(Load *l)
{
    char name[160];
    const u32 param = l->param;
    int id;
    l->state = LOAD_READING; /* a slot being read is nobody else's to reuse */
    memcpy(name, l->name, sizeof(name));
    pthread_mutex_unlock(&ld_lock);
    id = replacement_for_body(name, param);
    pthread_mutex_lock(&ld_lock);
    l->id = id;
    l->state = LOAD_DONE;
    pthread_cond_broadcast(&ld_done);
}

static void *loads_main(void *arg)
{
    const int first = arg == NULL, third = arg == &ld_third;
#ifdef KHDAYS_SWITCH
    if (third)
        khdays_switch_sys_pin_shared(3, "the textures' reader for black screens");
    else
        khdays_switch_sys_pin(READERS_CORE, first ? "the textures' first load" : "the textures' second reader");
#endif
    pthread_mutex_lock(&ld_lock);
    while (ld_state == 1) {
        Load *next = NULL;
        if (third && !load_unseen && !ld_finishing) {
            pthread_cond_wait(&ld_cond, &ld_lock);
            continue;
        }
        for (int k = 0; k < LOADS; ++k) {
            if (loads[k].state == LOAD_QUEUED && (next == NULL || (int)(loads[k].order - next->order) < 0)) {
                next = &loads[k];
            }
        }
        if (next == NULL && first && ahead_first != NULL) {
            Ahead *a = ahead_first; /* only the first worker takes it off; others add behind it */
            int more;
            pthread_mutex_unlock(&ld_lock);
            more = ahead_step(a);
            pthread_mutex_lock(&ld_lock);
            ahead_read += more == 2;
            again_read += more == 3;
            if (!more) {
                ahead_first = a->next;
                if (ahead_first == NULL) {
                    ahead_last = NULL;
                }
                ahead_free(a);
            }
            continue;
        }
        if (next == NULL) {
            pthread_cond_wait(&ld_cond, &ld_lock);
            continue;
        }
        load_read(next);
    }
    pthread_mutex_unlock(&ld_lock);
    return NULL;
}

/* Whether a texture is being read or waits to be (the ROM's preload leaves the card to it: rom.cpp). */
int khdays_textures_loading(void)
{
    int is;
    pthread_mutex_lock(&ld_lock);
    is = ld_state == 1 && ahead_first != NULL;
    for (int k = 0; k < LOADS && ld_state == 1 && !is; ++k) {
        is = loads[k].state == LOAD_QUEUED || loads[k].state == LOAD_READING;
    }
    pthread_mutex_unlock(&ld_lock);
    return is;
}

static void loads_stop(void)
{
    int joined, second, third;
    pthread_mutex_lock(&ld_lock);
    joined = ld_state == 1;
    second = ld_have_second;
    ld_have_second = 0;
    third = ld_have_third;
    ld_have_third = 0;
    ld_state = -1;
    pthread_cond_broadcast(&ld_cond);
    pthread_mutex_unlock(&ld_lock);
    if (joined) {
        pthread_join(ld_thread, NULL);
    }
    if (second) {
        pthread_join(ld_second, NULL);
    }
    if (third) {
        pthread_join(ld_third, NULL);
    }
    while (ahead_first != NULL) { /* the worker is gone */
        Ahead *a = ahead_first;
        ahead_first = a->next;
        ahead_free(a);
    }
    ahead_last = NULL;
}

static void loads_start(void) /* ld_lock held */
{
    pthread_attr_t attr;
    if (ld_state != 0) {
        return;
    }
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 512 * 1024);
    ld_state = 1;
    if (pthread_create(&ld_thread, &attr, loads_main, NULL) != 0) {
        ld_state = -1;
    } else { /* without it the first reads them all */
        ld_have_second = pthread_create(&ld_second, &attr, loads_main, &ld_second) == 0;
        ld_have_third = pthread_create(&ld_third, &attr, loads_main, &ld_third) == 0;
    }
    pthread_attr_destroy(&attr);
}

static void ahead_add(Ahead *a, int whole)
{
    pthread_mutex_lock(&ld_lock);
    loads_start();
    if (ld_state != 1 || !whole) {
        pthread_mutex_unlock(&ld_lock);
        ahead_free(a);
        return;
    }
    if (ahead_last != NULL) {
        ahead_last->next = a;
    } else {
        ahead_first = a;
    }
    ahead_last = a;
    pthread_cond_broadcast(&ld_cond); /* the first worker's, whichever wakes */
    pthread_mutex_unlock(&ld_lock);
}

void khdays_textures_ahead(const char *textures, const char *palettes)
{
    Ahead *a = textures[0] != '\0' && palettes[0] != '\0' ? (Ahead *)calloc(1, sizeof(*a)) : NULL;
    if (a != NULL) {
        a->textures = _strdup(textures);
        a->palettes = _strdup(palettes);
        ahead_add(a, a->textures != NULL && a->palettes != NULL);
    }
}

void khdays_textures_ahead_file(const char *file)
{
    Ahead *a = strlen(file) < sizeof(((Ahead *)0)->file) ? (Ahead *)calloc(1, sizeof(*a)) : NULL;
    if (a != NULL) {
        snprintf(a->file, sizeof(a->file), "%s", file);
        ahead_add(a, 1);
    }
}

/* What the worker still owes the lists of a black screen, read before it is uncovered: this thread takes what is
 * queued beside the worker, and waits for the one being read. */
#ifdef KHDAYS_SWITCH
void khdays_switch_load_boost_enter(const char *reason); /* switch_sys.c: settings.ini load_boost */
void khdays_switch_load_boost_leave(void);
#define FADE_BOOST_FROM 4u /* reads still owed: fewer are over before the boost helps */
#endif
static void loads_finish(void)
{
    unsigned here = 0, waits = 0;
#ifdef KHDAYS_SWITCH
    /* The console's own load boost while the black screen waits, as a room's or a model's wait has (30 Dec: 1.4 s of such
     * waits in one session, up to 419 ms, none boosted: the wait is inside the VBlank's work, which game_stall does not
     * count). The window's thread polls it; ld_lock is a leaf, so it is asked for outside it. */
    unsigned owed = 0;
    pthread_mutex_lock(&ld_lock);
    for (int k = 0; k < LOADS && ld_state == 1; ++k) {
        owed += loads[k].state == LOAD_QUEUED || loads[k].state == LOAD_READING;
    }
    pthread_mutex_unlock(&ld_lock);
    if (owed >= FADE_BOOST_FROM) {
        khdays_switch_load_boost_enter("fade_textures");
    }
#endif
    pthread_mutex_lock(&ld_lock);
    ld_finishing = 1;
    pthread_cond_broadcast(&ld_cond);
    while (ld_state == 1) {
        Load *next = NULL;
        int reading = 0;
        for (int k = 0; k < LOADS; ++k) {
            reading |= loads[k].state == LOAD_READING;
            if (loads[k].state == LOAD_QUEUED && (next == NULL || (int)(loads[k].order - next->order) < 0)) {
                next = &loads[k];
            }
        }
        if (next != NULL) {
            load_read(next);
            ++here;
        } else if (reading) {
            pthread_cond_wait(&ld_done, &ld_lock);
            ++waits;
        } else {
            break;
        }
    }
    ld_finishing = 0;
    pthread_mutex_unlock(&ld_lock);
#ifdef KHDAYS_SWITCH
    if (owed >= FADE_BOOST_FROM) {
        khdays_switch_load_boost_leave();
    }
    if (here + waits > 4u) { /* the time is the "slow 3D list" line's after it */
        log_present("textures: the screen uncovered with textures still to read: %u read by the game's thread, beside the "
                    "worker's", here);
    }
#endif
}

/* `name`'s replacement from the worker: 1 with *id its answer (-1: no mod has one), 0 not yet, -1 no worker. */
static int load_ask(const char *name, u32 param, int *id)
{
    Load *mine = NULL, *room = NULL;
    int answer = 0;
    *id = find_entry(name, (int)InterlockedCompareExchange(&nreplacements, 0, 0));
    if (*id >= 0) {
        return 1;
    }
    pthread_mutex_lock(&ld_lock);
    loads_start();
    if (ld_state != 1) {
        pthread_mutex_unlock(&ld_lock);
        return -1;
    }
    for (int k = 0; k < LOADS && mine == NULL; ++k) {
        Load *l = &loads[k];
        if (l->state != LOAD_FREE && l->param == param && strcmp(l->name, name) == 0) {
            mine = l;
        } else if (l->state == LOAD_FREE ||
                   (l->state == LOAD_DONE && (room == NULL || room->state == LOAD_DONE) &&
                    (room == NULL || (int)(l->order - room->order) < 0))) {
            if (room == NULL || room->state != LOAD_FREE) {
                room = l; /* a free one, else the oldest answer nobody took */
            }
        }
    }
    if (mine != NULL) {
        if (mine->state == LOAD_DONE) {
            *id = mine->id;
            mine->state = LOAD_FREE;
            answer = 1;
        }
    } else if (room != NULL) { /* none: every one is queued, asked again at the next list */
        snprintf(room->name, sizeof(room->name), "%s", name);
        room->param = param;
        room->order = ++load_order;
        room->state = LOAD_QUEUED;
        ++late_asked;
        pthread_cond_broadcast(&ld_cond); /* a signal could wake the third alone, which sleeps on in play */
    }
    pthread_mutex_unlock(&ld_lock);
    return answer;
}
#else
static void loads_stop(void) {}
static void loads_finish(void) {}
int khdays_textures_loading(void)
{
    return 0;
}
void khdays_textures_ahead_file(const char *file)
{
    (void)file;
}
void khdays_textures_ahead(const char *textures, const char *palettes)
{
    (void)textures;
    (void)palettes;
}
static int load_ask(const char *name, u32 param, int *id)
{
    (void)name;
    (void)param;
    (void)id;
    return -1;
}
#endif

int khdays_textures_mod_replacement(const char *name, uint32_t param)
{
    return replacement_for(name, param);
}

int khdays_textures_add(const char *name, int width, int height, const uint8_t *rgba)
{
    return khdays_textures_add_info(name, width, height, (const uint32_t *)rgba, KHDAYS_REPLACEMENT_ON_DEMAND);
}

/* A new entry, counted once whole: one that changes has its version and lock
 * before any other thread sees it (the card keeps no smaller sizes of those,
 * host/render/gpu_hd.c). */
static int add_alone(const char *name, int width, int height, const uint32_t *texels, uint32_t info, int changing,
                     const TexSource *src, int *taken);
/* One adder at a time (a model built on a worker adds its textures while the game's thread may too); the readers
 * need no lock: an entry is whole before the count takes it in. */
static int add_src(const char *name, int width, int height, const uint32_t *texels, uint32_t info, int changing,
                   const TexSource *src, int *taken)
{
    static SRWLOCK adding = SRWLOCK_INIT;
    int id;
    if (taken != NULL) {
        *taken = 0;
    }
    AcquireSRWLockExclusive(&adding);
    id = add_alone(name, width, height, texels, info, changing, src, taken);
    ReleaseSRWLockExclusive(&adding);
    if (id >= 0 && src != NULL) {
        trim(); /* the texels just kept may take the bytes over the cap */
    }
    return id;
}
static int add(const char *name, int width, int height, const uint32_t *texels, uint32_t info, int changing)
{
    return add_src(name, width, height, texels, info, changing, NULL, NULL);
}
static int low_taken; /* the kept ids given out; under `adding` */
/* The first ids, kept for the pictures the 2D's words name (textures.h KHDAYS_WORD_IDS): blank entries. */
static int keep_low_ids(void)
{
    for (int id = 0; id < KHDAYS_WORD_IDS_KEPT; ++id) {
        if (new_entry(id, "") == NULL) {
            return 0;
        }
    }
    InterlockedExchange(&nreplacements, KHDAYS_WORD_IDS_KEPT);
    return 1;
}
/* Kept id `id` takes `name`, in the names' index too. (The blank name is not freed: another thread may be reading it.) */
static void name_kept_id(int id, char *name)
{
    AcquireSRWLockExclusive(&by_name_lock);
    InterlockedExchangePointer((void *volatile *)&entry(id)->name, name);
    if (id < indexed) {
        index_entry(id);
    }
    ReleaseSRWLockExclusive(&by_name_lock);
}
/* The same texture read again by a model built again, its own texels freed since: they take these, or the reader would
 * go to the card for them one by one at the first draw. 1: taken. */
static int adopt(int id, int width, int height, const uint32_t *texels, uint32_t info, int changing, const TexSource *src)
{
    Replacement *e = entry(id);
    int took = 0;
    if (src == NULL || changing || texels == NULL || !e->lockable || STATE(e) != 1) {
        return 0;
    }
    AcquireSRWLockExclusive(&e->lock);
    if (e->state == 1 && e->src_kind == src->kind && e->src_alpha == src->alpha && e->src_least == src->least &&
        e->sum == src->sum && strcmp(e->src, src->path) == 0 && e->texture.width == width &&
        e->texture.height == height && e->texture.info == info) {
        AcquireSRWLockExclusive(&lru_lock);
        took = !lru.s[id].card; /* the GPU has it: nobody reads these */
        ReleaseSRWLockExclusive(&lru_lock);
    }
    if (took) {
        texels_back(id, e, texels);
    }
    ReleaseSRWLockExclusive(&e->lock);
    return took;
}
static int add_alone(const char *name, int width, int height, const uint32_t *texels, uint32_t info, int changing,
                     const TexSource *src, int *taken)
{
    const int kept = InterlockedCompareExchange(&nreplacements, 0, 0) != 0 || keep_low_ids();
    const int count = (int)InterlockedCompareExchange(&nreplacements, 0, 0);
    const int known = find_entry(name, count);
    const int low = kept && (info & (KHDAYS_REPLACEMENT_TILES | KHDAYS_REPLACEMENT_BITMAP)) != 0 &&
                    low_taken < KHDAYS_WORD_IDS_KEPT;
    const int n = low ? low_taken : count; /* its id */
    char *own_name = NULL;
    Replacement *e;
#ifdef KHDAYS_SWITCH
    static int logged;
    if (logged < 4) {
        ++logged;
        log_present("textures: entry %d '%s' (blocks0 %p)", n, name, (void *)blocks[0]);
    }
#endif
    if (known >= 0 && adopt(known, width, height, texels, info, changing, src)) {
        if (taken != NULL) {
            *taken = 1;
        }
        return known;
    }
    if (known >= 0)
        return entry(known)->texture.rgba != NULL || entry(known)->state == 1 ? known : -1;
    e = low ? entry(n) : kept ? new_entry(n, name) : NULL;
    if (low) {
        own_name = _strdup(name);
    }
    if (e == NULL || (low && own_name == NULL)) {
        fprintf(stderr, "textures: no memory for %s: it is not drawn\n", name);
        return -1;
    }
    e->texture.width = width;
    e->texture.height = height;
    e->texture.info = info;
    {
        const uint64_t bytes = khdays_replacement_bytes(width, height, info);
        InterlockedAdd64((volatile LONG64 *)&kept_total, (LONG64)bytes);
        kept_registered++;
        if (changing)
            InterlockedAdd64((volatile LONG64 *)&kept_changing, (LONG64)bytes);
        else if (info & KHDAYS_REPLACEMENT_ON_DEMAND)
            InterlockedAdd64((volatile LONG64 *)&kept_on_demand, (LONG64)bytes);
        if (src != NULL && !changing && (info & KHDAYS_REPLACEMENT_ON_DEMAND) != 0u) {
            /* before the count takes the entry in: no reader ever sees it without its lock */
            e->src = _strdup(src->path);
            if (e->src != NULL) {
                AcquireSRWLockExclusive(&lru_lock);
                if (khdays_texlru_add(&lru, (uint32_t)n, bytes)) {
                    InitializeSRWLock(&e->lock);
                    e->src_kind = src->kind;
                    e->src_alpha = src->alpha;
                    e->src_least = src->least;
                    e->sum = src->sum;
                    e->state = 0;
                    e->lockable = 1;
                } else {
                    free(e->src);
                    e->src = NULL;
                }
                ReleaseSRWLockExclusive(&lru_lock);
            }
        }
    }
    if (changing) {
        InitializeSRWLock(&e->lock);
        e->version = 1;
    }
    if (taken != NULL) {
        *taken = 1;
    }
    /* the texels last: a kept id is already counted, and a reader takes one with none for blank */
    InterlockedExchangePointer((void *volatile *)&e->texture.rgba, (void *)texels);
    if (low) {
        name_kept_id(n, own_name);
        ++low_taken;
    } else {
        InterlockedExchange(&nreplacements, n + 1);
    }
    return n;
}

void khdays_textures_set_idle(int id, int idle)
{
    if (id >= 0 && id < (int)InterlockedCompareExchange(&nreplacements, 0, 0)) {
        InterlockedExchange(&entry(id)->idle, idle != 0);
        if (!idle) {
            InterlockedExchange(&entry(id)->let_go, 0);
        }
    }
}

int khdays_textures_idle(int id)
{
    return id >= 0 && id < (int)InterlockedCompareExchange(&nreplacements, 0, 0) &&
           InterlockedCompareExchange(&entry(id)->idle, 0, 0) != 0;
}

/* The texels of the UI's pictures no part has a use for, given back. The UI makes a picture for each new size and keeps it
 * for the next of that size; most never come again: 378 held 155 MB after two hours, some 40 in use (30 Dec), until the
 * memory was full. The renderer says which it let go; this thread, the only one that takes one up again, frees them, so
 * none is freed while it is taken up. The largest is kept: what change_begin falls back on when there is no memory. */
static volatile LONG let_go_count; /* told since the last look */
static void *spare;
static size_t spare_bytes;
static unsigned long long released_bytes;
static unsigned released_count, remade_count;

void khdays_textures_let_go(int id)
{
    if (khdays_textures_idle(id) && entry(id)->version != 0 &&
        __atomic_load_n(&entry(id)->texture.rgba, __ATOMIC_RELAXED) != NULL && InterlockedExchange(&entry(id)->let_go, 1) == 0) {
        InterlockedIncrement(&let_go_count);
    }
}

void khdays_textures_release_idle(void)
{
    const int count = (int)InterlockedCompareExchange(&nreplacements, 0, 0);
    unsigned n = 0;
    if (InterlockedExchange(&let_go_count, 0) == 0) {
        return;
    }
    for (int id = 0; id < count; ++id) {
        Replacement *e = entry(id);
        const size_t bytes = (size_t)e->texture.width * (size_t)e->texture.height * sizeof(uint32_t);
        void *old;
        if (InterlockedCompareExchange(&e->let_go, 0, 0) == 0) {
            continue;
        }
        if (!khdays_textures_idle(id) || e->version == 0 || !TryAcquireSRWLockExclusive(&e->lock)) {
            InterlockedExchange(&e->let_go, 0); /* the renderer says it again when it still is */
            continue;
        }
        old = InterlockedExchangePointer((void *volatile *)&e->texture.rgba, NULL);
        e->dirty_from = e->dirty_to = 0;
        InterlockedExchange(&e->let_go, 0);
        ReleaseSRWLockExclusive(&e->lock);
        if (old == NULL) {
            continue;
        }
        InterlockedAdd64((volatile LONG64 *)&kept_total, -(LONG64)bytes);
        InterlockedAdd64((volatile LONG64 *)&kept_changing, -(LONG64)bytes);
        released_bytes += bytes;
        ++released_count;
        ++n;
        if (bytes > spare_bytes) {
            void *smaller = spare;
            spare = old;
            spare_bytes = bytes;
            old = smaller;
        }
        free(old);
    }
#ifdef KHDAYS_SWITCH
    if (n != 0) {
        static unsigned lines;
        if (lines < 60u) {
            ++lines;
            log_present("textures: %u pictures the UI is done with freed; so far %u, %.1f MB, and %u made again", n,
                        released_count, (double)released_bytes / 1048576.0, remade_count);
        }
    }
#endif
}

unsigned khdays_textures_released(void)
{
    return released_count;
}

/* A freed picture's texels again, all 0, its lock held: it is about to be written. */
static void texels_again(Replacement *e)
{
    const size_t bytes = (size_t)e->texture.width * (size_t)e->texture.height * sizeof(uint32_t);
    void *texels = calloc(1, bytes);
    if (texels == NULL && khdays_textures_make_room(32ULL * 1048576ULL) != 0u) {
        texels = calloc(1, bytes);
    }
    if (texels == NULL && spare_bytes >= bytes) {
        texels = spare;
        spare = NULL;
        spare_bytes = 0;
        memset(texels, 0, bytes);
    }
    if (texels == NULL) {
        return;
    }
    ++remade_count;
    InterlockedAdd64((volatile LONG64 *)&kept_total, (LONG64)bytes);
    InterlockedAdd64((volatile LONG64 *)&kept_changing, (LONG64)bytes);
    InterlockedExchangePointer((void *volatile *)&e->texture.rgba, texels);
}

int khdays_textures_add_info(const char *name, int width, int height, const uint32_t *texels, uint32_t info)
{
    return add(name, width, height, texels, info, 0);
}

/* The .kbc beside a mod's model's PNG (the same name, the extension swapped), taken instead of the
 * PNG's texels while hd_bc is on (KHDAYS_HOST_HD_BC): registered as BC1/BC3 blocks (KHDAYS_REPLACEMENT_*,
 * ON_DEMAND). `alpha` is how the material takes the PNG's alpha (model_load.cpp's add_meshes): 0 kept as
 * it is, 1 all opaque, 2 each texel drawn or not at `least` (0-255); the blocks draw the same only where
 * that treatment is the PNG's own alpha, so: kept takes either format (the blocks carry the PNG's alpha),
 * forced opaque takes BC1 alone (bc_encode.py writes it only for a PNG with no alpha, and never a clear
 * texel), and a cut-out takes BC1 or a BC3 whose alphas are already 0 or 255 (flags bit 0) at a least of
 * 1 or more. `width`/`height` are the PNG beside it -- 0,0 when it was never opened (room_preload's
 * defer: the .kbc's own size stands, checked where the PNG is read after all). -1 when there is no .kbc
 * to read, its size is a different PNG's (where one was given), or the treatment would change what is
 * drawn: the caller registers the PNG's texels instead. */
/* add_kbc's checks and registration of the blocks read (`words`, kept or freed here). */
static int take_kbc(const char *name, const char *path, const char *file, uint32_t *words, int w, int h,
                    uint32_t info, uint32_t flags, int width, int height, int alpha, int least, const char **why)
{
    int id;
    const int more = (khdays_host_graphics_flags() & KHDAYS_HOST_HD_BC_MORE) != 0;
    if ((width != 0 || height != 0) && (w != width || h != height)) {
        fprintf(stderr, "textures: %s is %dx%d, its PNG %dx%d: the PNG is drawn (staged again)\n", path, w, h, width,
                height);
        free(words);
        *why = "the .kbc's size is not its PNG's (stage again)";
        return -1;
    }
    words = kbc_adapt(words, w, h, &info, flags, alpha, least, more, why);
    if (words == NULL) {
        return -1;
    }
    {
        TexSource from;
        int taken;
        from.path = file;
        from.kind = SRC_KBC_ADAPT;
        from.alpha = alpha;
        from.least = least;
        from.sum = blocks_sum(words, w, h, info);
        id = add_src(name, w, h, words, info | KHDAYS_REPLACEMENT_ON_DEMAND, 0, file != NULL ? &from : NULL, &taken);
        if (id < 0) {
            free(words); /* add_alone said why */
            *why = "the texture table refused it";
            return -1;
        }
        if (!taken) {
            free(words); /* the name was already registered */
        }
    }
    return id;
}

/* `png_path` with its extension swapped for .kbc into `path` (MAX_PATH); NULL, or why it cannot be. */
static const char *kbc_beside(const char *png_path, char *path)
{
    const char *dot = strrchr(png_path, '.'), *slash = strrchr(png_path, '/');
    size_t base;
    if (dot == NULL || (slash != NULL && dot < slash)) {
        return "no file extension to swap for .kbc";
    }
    base = (size_t)(dot - png_path);
    if (base + 5 > MAX_PATH) {
        return "path too long";
    }
    memcpy(path, png_path, base);
    memcpy(path + base, ".kbc", 5);
    return NULL;
}

int khdays_textures_add_kbc_why(const char *name, const char *png_path, int width, int height, int alpha, int least,
                                const char **why)
{
    char path[MAX_PATH];
    const char *error, *ignored;
    uint32_t info, flags, *words;
    int w, h;
    if (why == NULL) {
        why = &ignored;
    }
    *why = "hd_bc off";
    if ((khdays_host_graphics_flags() & KHDAYS_HOST_HD_BC) == 0) {
        return -1;
    }
    error = kbc_beside(png_path, path);
    if (error != NULL) {
        *why = error;
        return -1;
    }
    words = kbc_read(path, &w, &h, &info, &flags, &error);
    if (words == NULL) {
        *why = strcmp(error, "no file") == 0 ? "no .kbc beside it (not staged)" : error;
        return -1;
    }
    return take_kbc(name, path, path, words, w, h, info, flags, width, height, alpha, least, why);
}

int khdays_textures_add_kbc(const char *name, const char *png_path, int width, int height, int alpha, int least)
{
    return khdays_textures_add_kbc_why(name, png_path, width, height, alpha, least, NULL);
}

int khdays_textures_add_kbc_bytes_why(const char *name, const char *png_path, const uint8_t *kbc, size_t size,
                                      int width, int height, int alpha, int least, const char **why)
{
    char path[MAX_PATH];
    const char *error, *ignored;
    uint32_t info, flags, *words;
    int w, h;
    if (why == NULL) {
        why = &ignored;
    }
    *why = "hd_bc off";
    if ((khdays_host_graphics_flags() & KHDAYS_HOST_HD_BC) == 0) {
        return -1;
    }
    words = kbc_copy(kbc, size, &w, &h, &info, &flags, &error);
    if (words == NULL) {
        *why = error;
        return -1;
    }
    /* its own file named, so its texels can be freed once the GPU has them (hd_tex_ram_mb) and read again: with no
     * file every room walked into kept its pictures for the whole session (25 Dec: 220 MB in ten minutes) */
    return take_kbc(name, name, png_path != NULL && kbc_beside(png_path, path) == NULL ? path : NULL, words, w, h, info,
                    flags, width, height, alpha, least, why);
}

int khdays_textures_add_kbc_bytes(const char *name, const uint8_t *kbc, size_t size, int width, int height, int alpha,
                                  int least)
{
    return khdays_textures_add_kbc_bytes_why(name, NULL, kbc, size, width, height, alpha, least, NULL);
}

int khdays_textures_add_changing(const char *name, int width, int height, uint32_t info)
{
    uint32_t *texels;
    int id = khdays_textures_known(name);
    if (id >= 0) {
        return id; /* its model built again: what add would answer, without a second picture made to be thrown away */
    }
    texels = (uint32_t *)calloc((size_t)width * (size_t)height, sizeof(uint32_t));
    if (texels == NULL) {
        return -1;
    }
    id = add(name, width, height, texels, info, 1);
    if (id < 0 || entry(id)->texture.rgba != texels) {
        free(texels);
    }
    return id;
}

uint32_t *khdays_textures_change_begin(int id)
{
    Replacement *e = entry(id);
    AcquireSRWLockExclusive(&e->lock);
    if (e->texture.rgba == NULL && e->version != 0) {
        texels_again(e); /* (khdays_textures_release_idle) */
    }
    return (uint32_t *)e->texture.rgba;
}

void khdays_textures_change_end(int id)
{
    khdays_textures_change_end_rows(id, 0, entry(id)->texture.height);
}

void khdays_textures_change_end_rows(int id, int from, int to)
{
    Replacement *e = entry(id);
    if (from < to) {
        if (e->dirty_from >= e->dirty_to) {
            e->dirty_from = from;
            e->dirty_to = to;
        } else { /* two changes between two uploads: the rows of both */
            e->dirty_from = from < e->dirty_from ? from : e->dirty_from;
            e->dirty_to = to > e->dirty_to ? to : e->dirty_to;
        }
    }
    InterlockedIncrement(&e->version);
    ReleaseSRWLockExclusive(&e->lock);
}

void khdays_textures_take_rows(int id, int *from, int *to)
{
    Replacement *e = entry(id);
    *from = e->dirty_from;
    *to = e->dirty_to;
    e->dirty_from = e->dirty_to = 0;
}

uint32_t khdays_textures_version(int id)
{
    return id >= 0 && id < (int)InterlockedCompareExchange(&nreplacements, 0, 0) ? (uint32_t)entry(id)->version : 0u;
}

void khdays_textures_read_begin(int id)
{
    Replacement *e = entry(id);
    if (e->lockable) {
        /* freed texels are read again first; the shared lock then keeps them (a free needs it exclusive), and
         * one freed between the reload and the lock is read again */
        for (;;) {
            make_resident(id, 0); /* the caller cannot wait here (see textures.h): read on this thread */
            AcquireSRWLockExclusive(&lru_lock);
            khdays_texlru_touch(&lru, (uint32_t)id);
            ReleaseSRWLockExclusive(&lru_lock);
            AcquireSRWLockShared(&e->lock);
            if (e->state != 1) {
                break; /* in memory, or lost (state 2: rgba is NULL, the reader checks) */
            }
            ReleaseSRWLockShared(&e->lock);
        }
    } else if (e->version != 0) {
        AcquireSRWLockShared(&e->lock);
    }
}

void khdays_textures_read_end(int id)
{
    Replacement *e = entry(id);
    if (e->lockable || e->version != 0) {
        ReleaseSRWLockShared(&e->lock);
    }
}

/* A reader that does not wait for a reload (the cutblack2 vet): 1 with the texels held (khdays_textures_read_end),
 * 0 with nothing held when they are freed or lost. */
static int try_read(int id)
{
    Replacement *e = entry(id);
    if (!e->lockable) {
        if (e->version != 0) {
            AcquireSRWLockShared(&e->lock);
        }
        if (e->texture.rgba == NULL) {
            if (e->version != 0) {
                ReleaseSRWLockShared(&e->lock);
            }
            return 0;
        }
        return 1;
    }
    AcquireSRWLockShared(&e->lock);
    if (e->state != 0 || e->texture.rgba == NULL) {
        ReleaseSRWLockShared(&e->lock);
        return 0;
    }
    return 1;
}

/* --- The dump ------------------------------------------------------------------- */

static char (*dumped)[160];
static int ndumped, cap_dumped;

static int dumped_already(const char *name)
{
    for (int i = 0; i < ndumped; ++i) {
        if (strcmp(dumped[i], name) == 0)
            return 1;
    }
    if (ndumped == cap_dumped) {
        const int n = cap_dumped ? cap_dumped * 2 : 256;
        char(*grown)[160] = (char(*)[160])realloc(dumped, sizeof(dumped[0]) * (size_t)n);
        if (grown == NULL)
            return 1;
        dumped = grown;
        cap_dumped = n;
    }
    snprintf(dumped[ndumped++], sizeof(dumped[0]), "%s", name);
    return 0;
}

/* Creates every directory on the way to `path`. */
static void make_directories(const char *path)
{
    char part[MAX_PATH];
    for (int i = 0; path[i] != '\0' && i < MAX_PATH - 1; ++i) {
        if ((path[i] == '/' || path[i] == '\\') && i > 0) {
            memcpy(part, path, (size_t)i);
            part[i] = '\0';
            CreateDirectoryA(part, NULL);
        }
    }
}

/* Decodes a texture as the port draws it, from `pages`: the DS's 5-bit
 * colours and alpha 0-31, widened to 8 bits. 0 if there is no memory. */
static int decode_rgba(const KhdaysVramPages *pages, u32 param, u32 pltt, u8 *rgba)
{
    int width, height;
    u32 *texels;
    khdays_tex_size(param, &width, &height);
    texels = (u32 *)malloc(sizeof(u32) * (size_t)width * (size_t)height);
    if (texels == NULL) {
        return 0;
    }
    khdays_tex_decode(pages, param, pltt, texels);
    for (int i = 0; i < width * height; ++i) {
        const u32 v = texels[i];
        const u32 r = v & 31, g = (v >> 5) & 31, b = (v >> 10) & 31, a = (v >> 16) & 31;
        rgba[4 * i] = (u8)(r << 3 | r >> 2);
        rgba[4 * i + 1] = (u8)(g << 3 | g >> 2);
        rgba[4 * i + 2] = (u8)(b << 3 | b >> 2);
        rgba[4 * i + 3] = (u8)(a * 255 / 31);
    }
    free(texels);
    return 1;
}

static uint32_t *decode_pages_body(const KhdaysVramPages *pages, uint32_t param, uint32_t pltt);
uint32_t *khdays_textures_decode_pages(const KhdaysVramPages *pages, uint32_t param, uint32_t pltt)
{
    const unsigned long long at = khdays_stall_part_now(); /* STALLPARTS */
    uint32_t *rgba = decode_pages_body(pages, param, pltt);
    khdays_stall_part_add(KHDAYS_STALL_DSTEX, at);
    return rgba;
}
static uint32_t *decode_pages_body(const KhdaysVramPages *pages, uint32_t param, uint32_t pltt)
{
    int width, height;
    u8 *rgba;
    khdays_tex_size(param, &width, &height);
    rgba = (u8 *)malloc((size_t)width * (size_t)height * 4);
    if (rgba != NULL && !decode_rgba(pages, param, pltt, rgba)) {
        free(rgba);
        rgba = NULL;
    }
    return (uint32_t *)rgba;
}

int khdays_textures_write_png(const char *path, const uint8_t *rgba, int width, int height)
{
    const char *error;
    make_directories(path);
    error = khdays_png_write(path, rgba, width, height);
    if (error != NULL) {
        fprintf(stderr, "textures: cannot write %s: %s\n", path, error);
        return 0;
    }
    return 1;
}

int khdays_textures_write_indexed_png(const char *path, const uint8_t *indices, int width, int height,
                                      const uint8_t *palette, int colours)
{
    const char *error;
    make_directories(path);
    error = khdays_png_write_indexed(path, indices, width, height, palette, colours, 1);
    if (error != NULL) {
        fprintf(stderr, "textures: cannot write %s: %s\n", path, error);
        return 0;
    }
    return 1;
}

void khdays_textures_decode(uint32_t param, const uint8_t *texels, uint32_t texel_bytes, const uint8_t *index4x4,
                            uint32_t index_bytes, const uint8_t *palette, uint32_t palette_bytes, uint8_t *rgba)
{
    /* the texture alone at the start of slot 0 (a 4x4 one's indices at slot
     * 1's, where the hardware looks for them), its palette at 0 */
    static u8 tex[KHDAYS_AREA_MAX_PAGES * KHDAYS_VRAM_PAGE], pal[6 * KHDAYS_VRAM_PAGE];
    KhdaysVramPages pages;
    memset(&pages, 0, sizeof(pages));
    memset(tex, 0, sizeof(tex));
    memset(pal, 0, sizeof(pal));
    memcpy(tex, texels, texel_bytes < 0x20000u ? texel_bytes : 0x20000u);
    if (index4x4 != NULL) {
        memcpy(tex + 0x20000, index4x4, index_bytes < 0x10000u ? index_bytes : 0x10000u);
    }
    if (palette != NULL) {
        memcpy(pal, palette, palette_bytes < sizeof(pal) ? palette_bytes : sizeof(pal));
    }
    for (int i = 0; i < KHDAYS_AREA_MAX_PAGES; ++i) {
        pages.page[KHDAYS_AREA_TEX][i] = tex + (size_t)i * KHDAYS_VRAM_PAGE;
    }
    for (int i = 0; i < 6; ++i) {
        pages.page[KHDAYS_AREA_TEXPAL][i] = pal + (size_t)i * KHDAYS_VRAM_PAGE;
    }
    decode_rgba(&pages, param & ~0xffffu, 0, rgba);
}

static void dump(const char *name, u32 param, u32 pltt)
{
    char path[MAX_PATH];
    int width, height;
    u8 *rgba;
    if (dumped_already(name)) {
        return;
    }
    khdays_tex_size(param, &width, &height);
    rgba = (u8 *)malloc((size_t)width * (size_t)height * 4);
    if (rgba == NULL || !decode_rgba(khdays_vram_pages(), param, pltt, rgba)) {
        free(rgba);
        return;
    }
    snprintf(path, sizeof(path), "%s/%s.png", dump_dir(), name);
    khdays_textures_write_png(path, rgba, width, height);
    free(rgba);
}

/* --- Each list ------------------------------------------------------------------ */

/* cutblack2: the replacement `id` found for `name`, kept unless it is plainly blank (all black, all clear)
 * where the game's own texture in the slot is not (replacement_vet.h): -1 then, the DS texture is drawn.
 * Counted and the first few named in the log (the Switch's present log) for the next session. */
static unsigned pal_epoch;
unsigned khdays_textures_palette_epoch(void)
{
    return pal_epoch;
}
static unsigned pal_restored, pal_changed, re_resolved, lists_seen, re_logged;
static unsigned vet_checked, vet_refused_dark, vet_refused_clear;
static int vet(int id, const char *name, u32 param, u32 pltt)
{
    const Replacement *r = entry(id);
    const KhdaysVramPages *pages = khdays_vram_pages();
    int width, height, verdict;
    u32 *ds;
    if (r == NULL || r->texture.rgba == NULL || (r->texture.info & KHDAYS_REPLACEMENT_ON_DEMAND) == 0u || pages == NULL) {
        return id;
    }
    /* a replacement that is not blank is never refused, and an on-demand one's texels stay its file's: found once, then
     * neither read again (hd_tex_ram_mb: from the card), scanned nor the game's texture decoded */
    static u8 *looked; /* per replacement: 0 not looked at, 1 not blank, 2 + khdays_vet_blank's answer */
    static int looked_room;
    if (id >= looked_room) {
        const int room = id + 256;
        u8 *grown = (u8 *)realloc(looked, (size_t)room);
        if (grown == NULL) {
            return id;
        }
        memset(grown + looked_room, 0, (size_t)(room - looked_room));
        looked = grown;
        looked_room = room;
    }
    if (looked[id] == 0) {
        if (!try_read(id)) { /* hd_tex_ram_mb: its texels are freed (the GPU has them): looked at when they are back */
            return id;
        }
        const int blank = khdays_vet_blank((r->texture.info & KHDAYS_REPLACEMENT_BC1) != 0 ? 1
                                           : (r->texture.info & KHDAYS_REPLACEMENT_BC3) != 0 ? 3 : 0,
                                           r->texture.rgba, (u32)r->texture.width, (u32)r->texture.height);
        const int there = r->texture.rgba != NULL;
        khdays_textures_read_end(id);
        if (!there) {
            return id;
        }
        looked[id] = blank == KHDAYS_VET_OK ? 1u : (u8)(2 + blank);
    }
    if (looked[id] == 1u) {
        return id;
    }
    khdays_tex_size(param, &width, &height);
    if (width <= 0 || height <= 0 || (size_t)width * (size_t)height > 1024u * 1024u) {
        return id;
    }
    ds = (u32 *)malloc(sizeof(u32) * (size_t)width * (size_t)height);
    if (ds == NULL) {
        return id;
    }
    khdays_tex_decode(pages, param, pltt, ds);
    verdict = khdays_vet_replacement(looked[id] - 2, ds, (u32)(width * height));
    free(ds);
    ++vet_checked;
#ifdef TEXTURES_CUTBLACK2_SABOTAGE
    verdict = KHDAYS_VET_OK;
#endif
    if (verdict == KHDAYS_VET_OK) {
        return id;
    }
    if (verdict == KHDAYS_VET_DARK) {
        ++vet_refused_dark;
    } else {
        ++vet_refused_clear;
    }
#ifdef KHDAYS_SWITCH
    if (vet_refused_dark + vet_refused_clear <= 24u) {
        log_present("textures: refused %s (%dx%d, %s): %s where the game's own texture (%dx%d, param %08x) is lit; "
                    "the game's is drawn (%u checked, %u black, %u clear so far)",
                    name, r->texture.width, r->texture.height,
                    (r->texture.info & KHDAYS_REPLACEMENT_BC1) != 0 ? "BC1" : (r->texture.info & KHDAYS_REPLACEMENT_BC3) != 0 ? "BC3" : "RGBA8",
                    verdict == KHDAYS_VET_DARK ? "all black" : "all clear", width, height, (unsigned)param,
                    vet_checked, vet_refused_dark, vet_refused_clear);
    }
#else
    (void)name;
#endif
    return -1;
}

static void textures_shown(const KhdaysG3dList *list)
{
    /* each (texture, palette) once a list: a list's polygons come mostly of a few materials, and nothing
     * this looks at changes while the game's thread walks it (thousands of polygons, ~4 ms a frame) */
    enum { MEMO = 64, MEMO_MASK = MEMO - 1 };
    static struct {
        u32 param, pltt, walk;
    } memo[MEMO];
    static u32 walk;
    if (!khdays_textures_wanted()) {
        return;
    }
    const int hd = hd_on();
#ifdef KHDAYS_SWITCH
    /* cutblack2's line each 300 lists (~10 s): what the fade-and-restore guard and the blank guard did */
    if (++lists_seen % 300u == 0u) {
        log_present("textures: in 300 lists: %u slots re-resolved (%u by a palette's bytes changing, a fade), %u got their "
                    "replacement back when the palette's bytes did, %u replacements checked, refused %u black + %u clear "
                    "(so far)",
                    re_resolved, pal_changed, pal_restored, vet_checked, vet_refused_dark, vet_refused_clear);
#if defined(KHDAYS_SWITCH) || defined(TEXTURES_LATE_TEST)
        pthread_mutex_lock(&ld_lock);
        const unsigned ahead_n = ahead_read, again_n = again_read;
        ahead_read = again_read = 0u;
        pthread_mutex_unlock(&ld_lock);
        if (ahead_n != 0u) {
            log_present("textures: hd_ahead: %u read as their file loaded, before a draw, in 300 lists", ahead_n);
        }
        if (again_n != 0u) {
            log_present("textures: hd_ahead: %u freed ones read again as their file loaded, before a draw, in 300 lists", again_n);
        }
#endif
        if (late_asked != 0u || late_waited != 0u) {
            log_present("textures: hd_load_late: %u first looked for by the readers in 300 lists, %u answered; the longest drawn "
                        "as the game's own meanwhile: %u lists", late_asked, late_waited, late_lists_max);
            late_asked = late_waited = late_lists_max = 0u;
        }
        re_resolved = pal_changed = pal_restored = re_logged = 0;
    }
#endif
    if (++walk == 0) {
        memset(memo, 0, sizeof(memo));
        walk = 1;
    }
    for (int i = 0; i < list->npolys; ++i) {
        const KhdaysG3dPolygon *p = &list->polys[i];
        /* the place, size, format and colour-0 bit, but not how it repeats or flips */
        const u32 param = p->tex & 0x3ff0ffffu;
        const u32 format = (param >> 26) & 7;
        const u32 pltt = format == 7 || format == 0 ? 0 : p->pltt;
        char name[160];
        Seen *s;
        if (format == 0 || (p->flags & KHDAYS_G3D_MOD) || p->replacement <= -2) {
            continue; /* untextured, a mod model's own texture, or a texture bank's (texture_banks.h) */
        }
        const u32 slot = (param * 2654435761u ^ pltt * 40503u) & (u32)MEMO_MASK;
        if (memo[slot].walk == walk && memo[slot].param == param && memo[slot].pltt == pltt) {
            continue;
        }
        memo[slot].param = param;
        memo[slot].pltt = pltt;
        memo[slot].walk = walk;
        s = seen_find(param, pltt);
        const u32 palette = format == 7 || format == 0 ? 0u : pal_hash(param, pltt);
        /* cutblack4: a nameless slot with no replacement is looked at again every 30 lists (walk), so one left
         * nameless while its VRAM was unreadable finds its texture by content once readable, even when nothing
         * else changes after the cut */
        const int retry = s != NULL && s->hd && !s->named && s->replacement < 0 && walk % 30u == 0u;
        const int waited = s != NULL && s->waiting != 0u; /* its file was not read yet at the last list */
        if (s != NULL && !stale(s, hd) && s->pal_hash == palette && !retry && !waited) {
            continue;
        }
        const int reused = s != NULL; /* an entry re-resolved in place, not a new one */
        if (reused && !waited) {
            ++re_resolved;
            pal_changed += s->pal_hash != palette;
            pal_epoch += s->pal_hash != palette;
        }
        if (s == NULL) {
            if ((s = seen_add(param, pltt)) == NULL) {
                return;
            }
            s->good = -1;
            s->tex_hash = 0;
            s->waiting = 0;
            s->good_name[0] = s->last_name[0] = '\0';
        }
        const int before = s->replacement; /* -1 for a slot new to the table */
        s->named = name_of(param, pltt, name, sizeof(name), s->banks);
        s->hd = hd;
        s->replacement = -1;
        /* a title that keeps Days's model has blank pictures in the mod, right only while the effect is drawn */
        s->title = s->named ? khdays_hd_title_animations_texture(name) : 0;
        s->title_on = khdays_hd_title_animations_active();
        const int title_kept = s->title == 0 || (s->title == 1 && s->title_on);
        if (s->named && s->hd && title_kept) {
            int id = -1;
            const int late = load_late ? load_ask(name, param, &id) : -1;
            if (late == 0) {
                black_owed |= load_unseen;
                s->waiting = s->waiting != 0u ? s->waiting : walk; /* the game's own texture until it is read */
            } else {
                s->replacement = late == 1 ? id : replacement_for(name, param);
                if (s->waiting != 0u) {
                    const unsigned lists = walk - s->waiting;
                    ++late_waited;
                    late_lists_max = lists > late_lists_max ? lists : late_lists_max;
                    s->waiting = 0u;
                }
            }
        } else {
            s->waiting = 0u;
        }
        if (s->replacement >= 0) {
            s->replacement = vet(s->replacement, name, param, pltt);
        }
        /* a palette fade (cutblack2): the game darkens the palette bytes and writes them back by the CPU, which
         * nothing names (origin.c), so the slot's name loses its "@<palette>" part and finds no replacement. The
         * HD art has its own colours and the fade is not its to apply: while the texture's own name is the
         * same (its texels still those of the file) and the palette is only unnamed, the replacement stays. A
         * palette with a NAME of another origin is a real change and takes whatever that name finds. */
        {
            const char *at = strchr(name, '@');
            const size_t tex_len = at != NULL ? (size_t)(at - name) : strlen(name);
            const int pal_unnamed = s->named && at == NULL;
            if (s->replacement >= 0) {
                s->good = s->replacement;
                s->tex_hash = tex_hash(param);
                content_put(s->tex_hash, s->replacement);
                snprintf(s->good_name, sizeof(s->good_name), "%s", name);
            }
#ifndef TEXTURES_CUTBLACK2_SABOTAGE
            else if (s->good >= 0 && s->hd && title_kept && pal_unnamed && strncmp(s->good_name, name, tex_len) == 0 &&
                     (s->good_name[tex_len] == '@' || s->good_name[tex_len] == '\0')) {
                s->replacement = s->good;
                ++pal_restored;
            }
            /* cutblack4 (hardware run55): a cut leaves the world's textures with no name at all, at the fade and
             * after it ("(no name)", palette changed or the same); a nameless slot whose texels are a texture
             * that earned a replacement by name takes it (content_get: never a hash two textures share) */
            else if (s->hd && !s->named) {
                const int by_content = content_get(tex_hash(param));
                if (by_content >= 0) {
                    s->replacement = by_content;
                    ++pal_restored;
                }
            }
#endif
            if (reused && !waited && re_logged < 8u) {
                ++re_logged;
#ifdef KHDAYS_SWITCH
                log_present("textures: slot re-resolved: '%s' -> '%s', replacement %d -> %d (palette bytes %s)",
                            s->last_name, s->named ? name : "(no name)", before, s->replacement,
                            s->pal_hash != palette ? "changed" : "same");
#endif
            }
            snprintf(s->last_name, sizeof(s->last_name), "%s", s->named ? name : "");
        }
        s->pal_hash = palette;
        if (reused) {
            ++seen_epoch; /* mark()'s memo holds answers from before this rewrite of VRAM: drop them */
        }
        if (trace) {
            if (s->named) {
                fprintf(stderr, "textures: %s (param %08x pltt %04x)\n", name, param, pltt);
            } else {
                const char *file = "no file";
                u32 offset, file_offset = 0, run;
                const int bank = bank_of(KHDAYS_AREA_TEX, (param & 0xffff) * 8u, &offset);
                if (bank >= 0)
                    khdays_origin_of_bank(bank, offset, &file, &file_offset, &run);
                fprintf(stderr, "textures: no name for param %08x pltt %04x (bank %d, %s+0x%x)\n", param, pltt, bank,
                        file, file_offset);
            }
        }
        for (int k = 0; k < 2; ++k) {
            s->changes[k] = s->banks[k] >= 0 ? khdays_origin_bank_changes(s->banks[k]) : 0;
        }
        if (s->named && dump_dir()[0] != '\0') {
            dump(name, param, pltt);
        }
    }
}

void khdays_textures_shown(const KhdaysG3dList *list)
{
    const unsigned long long at = khdays_stall_part_now(); /* STALLPARTS */
    textures_shown(list);
    if (black_owed && !load_unseen) { /* the screen is uncovered with this list */
        black_owed = 0;
        loads_finish();
        textures_shown(list); /* takes what was read */
    }
    khdays_stall_part_add(KHDAYS_STALL_SHOWN, at);
}

static void mark(KhdaysG3dPolygon *polys, int32_t n)
{
    /* the same (texture, palette) as one a moment ago answers again: a list's polygons
     * come mostly of a few materials, and each answer is kept until the seen table
     * grows, when it could change (seen_find's own hash probe is what this saves) */
    enum { MEMO = 64, MEMO_MASK = MEMO - 1 };
    static struct {
        u32 param, pltt;
        int replacement;
    } memo[MEMO];
    static int memo_seen = -1, memo_epoch = -1;
#ifndef TEXTURES_STALE_SABOTAGE
    if (memo_seen != nseen || memo_epoch != seen_epoch) {
#else
    if (memo_seen != nseen) { /* sabotage: keep the stale answers the test must catch */
#endif
        memset(memo, 0xff, sizeof(memo));
        memo_seen = nseen;
        memo_epoch = seen_epoch;
    }
    for (int i = 0; i < n; ++i) {
        KhdaysG3dPolygon *p = &polys[i];
        const u32 param = p->tex & 0x3ff0ffffu;
        const u32 format = (param >> 26) & 7;
        const Seen *s;
        if ((p->flags & KHDAYS_G3D_MOD) && !(p->flags & KHDAYS_G3D_SHADOW_NATIVE) &&
            (p->flags & (KHDAYS_G3D_SHADOW_RECEIVER | KHDAYS_G3D_SHADOW_SPRITE)) !=
                (KHDAYS_G3D_SHADOW_RECEIVER | KHDAYS_G3D_SHADOW_SPRITE)) {
            continue; /* a mod model's polygon: its texture is already chosen */
        }
        if (p->replacement <= -2) { /* from a texture bank past the DS's VRAM */
            p->replacement = khdays_texture_banks_replacement(KHDAYS_G3D_BANK_OF(p->replacement), p->tex, p->pltt);
            continue;
        }
        if (format == 0) {
            p->replacement = -1; /* no texture to name */
            continue;
        }
        const u32 pltt = format == 7 ? 0u : p->pltt;
        const u32 slot = (param * 2654435761u ^ pltt * 40503u) & (u32)MEMO_MASK;
        if (memo[slot].param == param && memo[slot].pltt == pltt) {
            p->replacement = memo[slot].replacement;
            continue;
        }
        s = nseen == 0 ? NULL : seen_find(param, pltt);
        p->replacement = s != NULL ? s->replacement : -1;
        memo[slot].param = param;
        memo[slot].pltt = pltt;
        memo[slot].replacement = p->replacement;
    }
}

void khdays_textures_mark(KhdaysG3dList *list)
{
    mark(list->polys, list->npolys);
    mark(list->pre, list->npre); /* the polygons before clipping, for the host's pictures between lists */
}
