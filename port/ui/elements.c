/* The port's elements (see elements.h). */
#include "elements.h"
#include "layout.h"
#include "parts.h"
#include "../host/app/host.h"
#include "../runtime/core/io.h"
#include "../runtime/mods/textures.h"
#include "../runtime/core/vram.h"
#include "../runtime/core/window.h"
#include "../runtime/core/phases.h"
#include "../runtime/core/stall_parts.h"
#include "../runtime/core/session_log.h"
#include "../runtime/core/waits.h" /* cpu_trim's window's ms (khdays_waits_ms) */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- Images ------------------------------------------------------------------------ */

/* Each image is a changing replacement (runtime/mods/textures.h) that the
 * graphics card holds. One that is given back is kept for the next image of
 * its size. */
/* The window draws an element from its replacement's texels as they are then, its place from the frame, and
 * may still be drawing an earlier frame: texels written in place would show at that frame's place. So an image
 * a frame's elements were given with is written into another replacement, a copy of it; the frame's own stays
 * until IMAGE_KEPT more writes. One a part asked for by number (khdays_ui_image_replacement) keeps the one. */
#define IMAGE_KEPT 2

typedef struct Image {
    int replacement;
    int kept[IMAGE_KEPT]; /* the replacements it was written into before, the latest first (-1: none yet) */
    int given;            /* an element of a frame names `replacement` */
    int fixed;            /* (khdays_ui_image_replacement) */
    int width, height;
    int used;
    uint32_t version; /* counts its changes (khdays_ui_image_end) */
    /* for an element drawn on the other screen: its texels in direct colour,
     * from its own engine's palettes (made again when it or they changed) */
    int direct; /* that image, -1: none yet */
    uint32_t direct_version, direct_palettes;
    const void *maker; /* HUDWHY: the code that got it last (a return address) */
} Image;

/* HUDWHY: the picture `i` got by the code at `maker`: logged when it changes hands, with this function's own address
 * so the build's map names the maker (address - anchor + nm's khdays_ui_image_get) */
static void image_maker(int i, int w, int h, const void *maker);

static Image *images;
/* BLOCKY: whether KES_BLOCKY reaches the records (the Switch's gpu2d_blocky sets it per compose turn) */
volatile int khdays_ui_blocky = 1;
static int image_count, image_room;

int khdays_ui_image_get(int width, int height)
{
    char name[64];
    int id;
    if (width <= 0 || height <= 0) {
        return -1;
    }
    for (int i = 0; i < image_count; ++i) {
        if (!images[i].used && images[i].width == width && images[i].height == height) {
            uint32_t *texels;
            images[i].fixed = 0; /* another part's now */
            texels = khdays_ui_image_begin(i);
            memset(texels, 0, (size_t)width * (size_t)height * sizeof(uint32_t));
            khdays_ui_image_end(i);
            images[i].used = 1;
            image_maker(i, width, height, __builtin_return_address(0));
            return i;
        }
    }
    if (image_count == image_room) {
        const int room = image_room ? image_room * 2 : 32;
        Image *grown = (Image *)realloc(images, (size_t)room * sizeof(Image));
        if (grown == NULL) {
            return -1;
        }
        images = grown;
        image_room = room;
    }
    snprintf(name, sizeof(name), "ui:image:%d", image_count);
    id = khdays_textures_add_changing(name, width, height, 0);
    if (id < 0) {
        return -1;
    }
    images[image_count].replacement = id;
    for (int k = 0; k < IMAGE_KEPT; ++k) {
        images[image_count].kept[k] = -1;
    }
    images[image_count].given = images[image_count].fixed = 0;
    images[image_count].width = width;
    images[image_count].height = height;
    images[image_count].used = 1;
    images[image_count].version = 0;
    images[image_count].direct = -1;
    images[image_count].maker = NULL;
    image_maker(image_count, width, height, __builtin_return_address(0));
    return image_count++;
}

static void image_maker(int i, int w, int h, const void *maker)
{
    if (images[i].maker != maker) {
        images[i].maker = maker;
        khdays_log("ui image %d %dx%d got by %p (anchor khdays_ui_image_get %p)", i, w, h, maker,
                   (const void *)&khdays_ui_image_get);
    }
}

void khdays_ui_image_put(int image)
{
    if (image >= 0 && image < image_count) {
        images[image].used = 0;
        khdays_textures_set_idle(images[image].replacement, 1);
    }
}

uint32_t *khdays_ui_image_begin(int image)
{
    Image *im;
    if (image < 0 || image >= image_count) {
        return NULL;
    }
    im = &images[image];
    if (im->given && !im->fixed) {
        /* a frame has it as it is (Image): written into the replacement left alone longest, a copy first */
        int next = im->kept[IMAGE_KEPT - 1];
        if (next < 0) {
            static int made;
            char name[64];
            snprintf(name, sizeof(name), "ui:image:%d:%d", image, ++made);
            next = khdays_textures_add_changing(name, im->width, im->height, 0);
        }
        if (next >= 0) { /* (none to be had: written where it is) */
            const KhdaysTextureReplacement *from = khdays_textures_replacement(im->replacement);
            uint32_t *texels = khdays_textures_change_begin(next);
            if (from != NULL && from->rgba != NULL) {
                memcpy(texels, from->rgba, (size_t)im->width * (size_t)im->height * sizeof(uint32_t));
            }
            for (int k = IMAGE_KEPT - 1; k > 0; --k) {
                im->kept[k] = im->kept[k - 1];
            }
            im->kept[0] = im->replacement;
            im->replacement = next;
            khdays_textures_set_idle(im->kept[0], 1); /* only frames already made name it */
            khdays_textures_set_idle(next, 0);
            im->given = 0;
            return texels;
        }
    }
    khdays_textures_set_idle(im->replacement, 0);
    return khdays_textures_change_begin(im->replacement);
}

void khdays_ui_image_end(int image)
{
    if (image >= 0 && image < image_count) {
        khdays_textures_change_end(images[image].replacement);
        ++images[image].version;
    }
}

int khdays_ui_scale(void)
{
    const int n = khdays_host_frame_scale();
    return n < 1 ? 1 : n;
}

const uint32_t *khdays_ui_texels(uint32_t image)
{
    const KhdaysTextureReplacement *r = khdays_textures_replacement((int)image);
    return r != NULL ? r->rgba : NULL;
}

int khdays_ui_image_replacement(int image)
{
    if (image < 0 || image >= image_count) {
        return -1;
    }
    images[image].fixed = 1; /* the part may keep the number: the image stays in this one */
    return images[image].replacement;
}

/* --- This frame's elements ------------------------------------------------------- */

static void (*emitters[KHDAYS_UI_PARTS])(void);

typedef struct Entry {
    KhdaysUiElement e;
    KhdaysUiElement box;
    int part, order, seq;
    int source;           /* the engine it belongs to */
    float dx, dy, dw, dh; /* its DS place */
    uint32_t dslot;       /* its slot as given */
    int placed;           /* a layout line placed it */
    int leader;           /* the first element of its id the layout placed, which it moves with; -1: none */
    int follows;          /* explicit earlier anchor, even without a matching layout line */
} Entry;

static Entry *entries;
static int entry_count, entry_room;

/* per screen: the records of the parts that are on, and those of every part
 * that is not off; and each record's element id */
static uint32_t *records[2][2];
static const char **record_ids[2][2];
static uint32_t record_count[2][2], record_room[2][2];

/* what the parts stand for, left out of the game's drawing: per list (0 the
 * parts that are on, 1 every part that is not off) and per screen, one bit
 * per cell of the text layers' maps and one per sprite (gfx/elements.h) */
static uint8_t left_cells[2][2][KE_LEFT_CELL_WORDS * 4];
static uint8_t left_obj[2][2][KE_LEFT_OBJ_WORDS * 4];
static int left_any_cells[2][2], left_any_obj[2][2];
/* of those, per screen, the cells also left out of the display capture (khdays_ui_left_out_cell_captured), and
 * the layers they are in (bits) */
static uint8_t captured_cells[2][KE_LEFT_CELL_WORDS * 4];
static int captured_any[2];
static unsigned captured_layers[2];

/* --- the unchanged-part fast path ---------------------------------------------------
 * A part whose own inputs have not moved since it last emitted (its probe says so)
 * is not asked again: its elements and its left-out bits are replayed as they were.
 * The parts mark their own state changes with khdays_ui_part_mark, beside the
 * khdays_ui_changed calls that already tell the display they moved. */
static unsigned part_versions[KHDAYS_UI_PARTS];
static int (*probes[KHDAYS_UI_PARTS])(void);
static int alike_on = -1;

/* --- cpu_trim: the window's keeps, said once per 300 frames (compose2d_deko3d.c's cpu_trim line) --- */
static unsigned long long trim_collects, trim_replayed, trim_emits, trim_emit_ticks;
static int trim_tutorial, trim_movie;

void khdays_ui_situation(int tutorial, int movie)
{
    /* the situation the collects run in (display.c's ui_frame): a tutorial's or a movie's frames
     * keep today's behaviour, no cut may keep anything there (the file_cache lesson) */
    trim_tutorial = tutorial;
    trim_movie = movie;
}

int khdays_ui_situation_plain(void)
{
    return !trim_tutorial && !trim_movie;
}

void khdays_ui_replay_stats_log(const char *label)
{
    void log_present(const char *format, ...); /* host/switch's present thread's */
    const unsigned long long collects = trim_collects, replayed = trim_replayed, emits = trim_emits;
    const double ms = khdays_waits_ms(trim_emit_ticks);
    trim_collects = trim_replayed = trim_emits = trim_emit_ticks = 0;
#ifdef KHDAYS_SWITCH
    log_present("cpu_trim: ui: %llu of %llu part collects replayed in the window that just ran; "
                "the %llu emits took %.2f ms, so the replays kept about %.2f ms [%s]",
                replayed, collects, emits, ms, emits != 0 ? (double)replayed * ms / (double)emits : 0.0, label);
#else
    (void)label;
#endif
}

void khdays_ui_part_mark(int part)
{
    if (part >= 0 && part < KHDAYS_UI_PARTS) {
        ++part_versions[part];
#ifdef KHDAYS_SWITCH
        /* KHDAYS_PROFILE: which caller keeps bumping this part's version. A part marked every
         * frame can never replay, and the mark sites are too many to read; the return address
         * names the culprit in one run. */
        if (part == KHDAYS_UI_HUD && getenv("KHDAYS_PROFILE") != NULL) {
            extern void log_present(const char *format, ...);
            const void *caller = __builtin_return_address(0);
            static const void *seen[12];
            static int seen_count;
            int known = 0;
            for (int i = 0; i < seen_count; ++i) {
                if (seen[i] == caller) {
                    known = 1;
                    break;
                }
            }
            if (!known && seen_count < 12) {
                seen[seen_count++] = caller;
                log_present("part_mark: HUD marked from %p (version now %u)", caller, part_versions[part]);
            }
        }
#endif
    }
}

unsigned khdays_ui_part_version(int part)
{
    return part >= 0 && part < KHDAYS_UI_PARTS ? part_versions[part] : 0;
}

void khdays_ui_register_probe(int part, int (*probe)(void))
{
    if (part >= 0 && part < KHDAYS_UI_PARTS) {
        probes[part] = probe;
    }
}

static int alike_enabled(void)
{
    if (alike_on < 0) {
        const char *v = getenv("KHDAYS_UI_ALIKE");
        alike_on = v == NULL || strcmp(v, "0") != 0;
    }
    return alike_on;
}

/* what one part emitted, and the left-out bits it set, to replay while its probe
 * says nothing moved: the entries with `follows` relative to the slice, and the
 * bits the part added to the cleared bitmaps of this collect */
typedef struct PartSaved {
    int valid, mode;
    int count, count_room;
    Entry *slice;
    uint8_t cells[2][2][KE_LEFT_CELL_WORDS * 4];
    uint8_t obj[2][2][KE_LEFT_OBJ_WORDS * 4];
    uint8_t captured[2][KE_LEFT_CELL_WORDS * 4];
    unsigned captured_layers[2];
    int any_cells[2][2], any_obj[2][2], any_captured[2];
} PartSaved;

static PartSaved saved[KHDAYS_UI_PARTS];
/* the bitmaps as they were when the part being asked began */
static uint8_t before_cells[2][2][KE_LEFT_CELL_WORDS * 4];
static uint8_t before_obj[2][2][KE_LEFT_OBJ_WORDS * 4];
static uint8_t before_captured[2][KE_LEFT_CELL_WORDS * 4];
static unsigned before_captured_layers[2];

static void replay_part(const PartSaved *s)
{
    const int at = entry_count;
    if (s->count > 0) {
        while (entry_count + s->count > entry_room) {
            const int room = entry_room ? entry_room * 2 : 64;
            Entry *grown = (Entry *)realloc(entries, (size_t)room * sizeof(Entry));
            if (grown == NULL) {
                return; /* no room: this part draws nothing this frame */
            }
            entries = grown;
            entry_room = room;
        }
        memcpy(&entries[at], s->slice, (size_t)s->count * sizeof(Entry));
        for (int i = 0; i < s->count; ++i) {
            Entry *n = &entries[at + i];
            n->seq = at + i;
            n->follows = s->slice[i].follows < 0 ? -1 : s->slice[i].follows + at;
        }
        entry_count = at + s->count;
    }
    for (int list = 0; list < 2; ++list) {
        for (int e = 0; e < 2; ++e) {
            if (s->any_cells[list][e]) {
                for (int b = 0; b < (int)sizeof(s->cells[list][e]); ++b) {
                    left_cells[list][e][b] |= s->cells[list][e][b];
                }
                left_any_cells[list][e] = 1;
            }
            if (s->any_obj[list][e]) {
                for (int b = 0; b < (int)sizeof(s->obj[list][e]); ++b) {
                    left_obj[list][e][b] |= s->obj[list][e][b];
                }
                left_any_obj[list][e] = 1;
            }
        }
    }
    for (int e = 0; e < 2; ++e) {
        if (s->any_captured[e]) {
            for (int b = 0; b < (int)sizeof(s->captured[e]); ++b) {
                captured_cells[e][b] |= s->captured[e][b];
            }
            captured_any[e] = 1;
            captured_layers[e] |= s->captured_layers[e];
        }
    }
}

static void save_part(int part, int first)
{
    PartSaved *s = &saved[part];
    const int count = entry_count - first;
    if (count > 0) {
        if (count > s->count_room) {
            Entry *grown = (Entry *)realloc(s->slice, (size_t)count * sizeof(Entry));
            if (grown == NULL) {
                return; /* without room to save it, the part is asked again */
            }
            s->slice = grown;
            s->count_room = count;
        }
        memcpy(s->slice, &entries[first], (size_t)count * sizeof(Entry));
        for (int i = 0; i < count; ++i) {
            if (s->slice[i].follows >= 0) {
                s->slice[i].follows -= first; /* the slice's own entries */
            }
        }
    }
    s->count = count;
    s->mode = khdays_ui_mode(part);
    s->valid = 1;
    for (int list = 0; list < 2; ++list) {
        for (int e = 0; e < 2; ++e) {
            int any = 0;
            for (int b = 0; b < (int)sizeof(s->cells[list][e]); ++b) {
                const uint8_t d = left_cells[list][e][b] & ~before_cells[list][e][b];
                s->cells[list][e][b] = d;
                any |= d != 0;
            }
            s->any_cells[list][e] = any;
            any = 0;
            for (int b = 0; b < (int)sizeof(s->obj[list][e]); ++b) {
                const uint8_t d = left_obj[list][e][b] & ~before_obj[list][e][b];
                s->obj[list][e][b] = d;
                any |= d != 0;
            }
            s->any_obj[list][e] = any;
        }
    }
    for (int e = 0; e < 2; ++e) {
        int any = 0;
        for (int b = 0; b < (int)sizeof(s->captured[e]); ++b) {
            const uint8_t d = captured_cells[e][b] & ~before_captured[e][b];
            s->captured[e][b] = d;
            any |= d != 0;
        }
        s->any_captured[e] = any;
        s->captured_layers[e] = captured_layers[e] & ~before_captured_layers[e];
    }
}

/* the ids of the entries placed already, to find an element's placed twin (a piece's
 * other layers) without walking them all: open addressing over (source, id), first
 * placed wins as the walk found it */
static uint32_t *placed_hash;
static int *placed_at;
static uint8_t *placed_used;
static int placed_room; /* a power of two */

static uint32_t id_hash(int source, const char *text)
{
    uint32_t h = 2166136261u ^ (uint32_t)source * 0x9e3779b9u;
    while (*text != '\0') {
        h = (h ^ (uint8_t)*text++) * 16777619u;
    }
    return h != 0 ? h : 1u;
}

static void placed_clear(int count)
{
    int room = 64;
    while (room < count * 2) {
        room <<= 1;
    }
    if (room > placed_room) {
        /* fresh buffers (the table is cleared anyway), the old kept unless all grow */
        uint32_t *hash = (uint32_t *)malloc((size_t)room * sizeof(*hash));
        int *at = hash != NULL ? (int *)malloc((size_t)room * sizeof(*at)) : NULL;
        uint8_t *used = at != NULL ? (uint8_t *)malloc((size_t)room) : NULL;
        if (used != NULL) {
            free(placed_hash);
            free(placed_at);
            free(placed_used);
            placed_hash = hash;
            placed_at = at;
            placed_used = used;
            placed_room = room;
        } else {
            free(hash);
            free(at);
            free(used);
        }
    }
    if (placed_used != NULL) {
        memset(placed_used, 0, (size_t)placed_room);
    }
}

static int placed_find(int source, const char *id)
{
    const uint32_t h = id_hash(source, id);
    for (int step = 0; step < placed_room; ++step) {
        const int k = (int)((h + (uint32_t)step) & (uint32_t)(placed_room - 1));
        if (!placed_used[k]) {
            return -1;
        }
        if (placed_hash[k] == h) {
            const Entry *t = &entries[placed_at[k]];
            if (t->source == source && t->e.id != NULL && strcmp(t->e.id, id) == 0) {
                return placed_at[k];
            }
        }
    }
    return -1;
}

static void placed_insert(int source, const char *id, int at)
{
    const uint32_t h = id_hash(source, id);
    for (int step = 0; step < placed_room; ++step) {
        const int k = (int)((h + (uint32_t)step) & (uint32_t)(placed_room - 1));
        if (!placed_used[k]) {
            placed_used[k] = 1;
            placed_hash[k] = h;
            placed_at[k] = at;
            return;
        }
        if (placed_hash[k] == h && entries[placed_at[k]].source == source &&
            entries[placed_at[k]].e.id != NULL && strcmp(entries[placed_at[k]].e.id, id) == 0) {
            return; /* the first placed with this id is the twin the walk found */
        }
    }
}

void khdays_ui_register(int part, void (*emit)(void))
{
    if (part >= 0 && part < KHDAYS_UI_PARTS) {
        emitters[part] = emit;
    }
}

static int changed; /* a part's own state changed since the display last asked (the game's thread) */

void khdays_ui_changed(void)
{
    changed = 1;
}

int khdays_ui_take_changed(void)
{
    const int was = changed;
    changed = 0;
    return was;
}

void khdays_ui_emit_extended(int part, const KhdaysUiElement *element, const KhdaysUiElement *box)
{
    if (part < 0 || part >= KHDAYS_UI_PARTS || element->screen < 0 || element->screen > 1 || element->image < 0 ||
        element->image >= image_count) {
        return;
    }
    if (entry_count == entry_room) {
        const int room = entry_room ? entry_room * 2 : 64;
        Entry *grown = (Entry *)realloc(entries, (size_t)room * sizeof(Entry));
        if (grown == NULL) {
            return;
        }
        entries = grown;
        entry_room = room;
    }
    entries[entry_count].e = *element;
    entries[entry_count].box = *box;
    entries[entry_count].part = part;
    entries[entry_count].order = 0;
    entries[entry_count].seq = entry_count;
    entries[entry_count].follows = -1;
    ++entry_count;
}

void khdays_ui_emit_following(int part, const KhdaysUiElement *element, const KhdaysUiElement *anchor)
{
    const int at = entry_count;
    khdays_ui_emit(part, element);
    if (entry_count == at || !anchor->id)
        return;
    for (int i = 0; i < at; ++i) {
        if (entries[i].part == part && entries[i].e.screen == anchor->screen && entries[i].e.id &&
            strcmp(entries[i].e.id, anchor->id) == 0 && entries[i].e.image == anchor->image &&
            entries[i].e.x == anchor->x && entries[i].e.y == anchor->y) {
            entries[at].follows = i;
            break;
        }
    }
}

void khdays_ui_emit(int part, const KhdaysUiElement *element)
{
    khdays_ui_emit_extended(part, element, element);
}

void khdays_ui_left_out_cell(int part, int screen, int layer, int cx, int cy)
{
    const int mode = khdays_ui_mode(part);
    uint32_t bit;
    if (mode == KHDAYS_UI_OFF || screen < 0 || screen > 1 || layer < 0 || layer > 3 || cx < 0 || cx > 63 || cy < 0 ||
        cy > 63) {
        return;
    }
    bit = (uint32_t)layer * KE_CELLS + (uint32_t)cy * 64u + (uint32_t)cx;
    for (int list = mode == KHDAYS_UI_ON ? 0 : 1; list < 2; ++list) {
        left_cells[list][screen][bit >> 3] |= (uint8_t)(1u << (bit & 7u));
        left_any_cells[list][screen] = 1;
    }
}

void khdays_ui_left_out_cell_captured(int part, int screen, int layer, int cx, int cy)
{
    uint32_t bit;
    khdays_ui_left_out_cell(part, screen, layer, cx, cy);
    if (khdays_ui_mode(part) != KHDAYS_UI_ON || screen < 0 || screen > 1 || layer < 0 || layer > 3 || cx < 0 ||
        cx > 63 || cy < 0 || cy > 63) {
        return;
    }
    bit = (uint32_t)layer * KE_CELLS + (uint32_t)cy * 64u + (uint32_t)cx;
    captured_cells[screen][bit >> 3] |= (uint8_t)(1u << (bit & 7u));
    captured_any[screen] = 1;
    captured_layers[screen] |= 1u << layer;
}

const uint8_t *khdays_ui_captured_cell_bits(int screen)
{
    return captured_any[screen & 1] ? captured_cells[screen & 1] : NULL;
}

int khdays_ui_cell_taken(int screen, int layer, int cx, int cy)
{
    uint32_t bit;
    if (screen < 0 || screen > 1 || layer < 0 || layer > 3 || cx < 0 || cx > 63 || cy < 0 || cy > 63) {
        return 0;
    }
    bit = (uint32_t)layer * KE_CELLS + (uint32_t)cy * 64u + (uint32_t)cx;
    return (left_cells[1][screen][bit >> 3] >> (bit & 7u)) & 1u;
}

void khdays_ui_left_out_obj(int part, int screen, int index)
{
    const int mode = khdays_ui_mode(part);
    if (mode == KHDAYS_UI_OFF || screen < 0 || screen > 1 || index < 0 || index >= 128) {
        return;
    }
    for (int list = mode == KHDAYS_UI_ON ? 0 : 1; list < 2; ++list) {
        left_obj[list][screen][index >> 3] |= (uint8_t)(1u << (index & 7));
        left_any_obj[list][screen] = 1;
    }
}

static uint32_t float_bits(float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof(u));
    return u;
}

/* topmost first: a higher order first, then the one given later */
static int above(const void *a, const void *b)
{
    const Entry *x = (const Entry *)a, *y = (const Entry *)b;
    if (x->order != y->order) {
        return x->order > y->order ? -1 : 1;
    }
    return x->seq > y->seq ? -1 : x->seq < y->seq ? 1 : 0;
}

static void add_record(int screen, int list, const Entry *n)
{
    Image *image = &images[n->e.image];
    uint32_t *r;
    if (record_count[screen][list] == record_room[screen][list]) {
        const uint32_t room = record_room[screen][list] ? record_room[screen][list] * 2 : 32;
        uint32_t *grown = (uint32_t *)realloc(records[screen][list], (size_t)room * KE_WORDS * sizeof(uint32_t));
        const char **grown_ids;
        if (grown == NULL) {
            return;
        }
        records[screen][list] = grown;
        grown_ids = (const char **)realloc((void *)record_ids[screen][list], (size_t)room * sizeof(*grown_ids));
        if (grown_ids == NULL) {
            return;
        }
        record_ids[screen][list] = grown_ids;
        record_room[screen][list] = room;
    }
    record_ids[screen][list][record_count[screen][list]] = n->e.id;
    r = records[screen][list] + (size_t)record_count[screen][list]++ * KE_WORDS;
    /* BLOCKY holds for the size the image was made for (the UI scale's blocks); drawn at another size, or with
     * the lever off (khdays_ui_blocky: the Switch's gpu2d_blocky), it is taken off */
    r[KE_SLOT] = (n->e.slot & KES_BLOCKY) != 0u &&
                         (!khdays_ui_blocky || (float)image->width != n->e.w * (float)khdays_ui_scale() ||
                          (float)image->height != n->e.h * (float)khdays_ui_scale())
                     ? n->e.slot & ~KES_BLOCKY
                     : n->e.slot;
    r[KE_X] = float_bits(n->e.x);
    r[KE_Y] = float_bits(n->e.y);
    r[KE_W] = float_bits(n->e.w);
    r[KE_H] = float_bits(n->e.h);
    r[KE_IMAGE] = (uint32_t)image->replacement;
    image->given = 1;
    r[KE_IW] = (uint32_t)image->width;
    r[KE_IH] = (uint32_t)image->height;
}

/* --- An element drawn on the other screen ----------------------------------------- */

static uint32_t palettes_seen[2];

/* The engine's palettes this frame, as one number (an FNV-1a hash of its
 * standard palettes and its BG extended ones). */
static uint32_t palettes_of(int engine)
{
    const uint8_t *pal = (const uint8_t *)KHDAYS_W(0x05000000u + (uint32_t)engine * 0x400u);
    const KhdaysVramPages *pages = khdays_vram_pages();
    uint32_t h = 2166136261u;
    for (int i = 0; i < 0x400; ++i) {
        h = (h ^ pal[i]) * 16777619u;
    }
    for (int k = 0; k < 2; ++k) {
        const uint8_t *ext = pages->page[engine ? KHDAYS_AREA_BBGEXT : KHDAYS_AREA_ABGEXT][k];
        for (int i = 0; ext != NULL && i < (int)KHDAYS_VRAM_PAGE; ++i) {
            h = (h ^ ext[i]) * 16777619u;
        }
    }
    return h;
}

static uint32_t rgb_of(uint32_t bgr555)
{
    uint32_t out = 0xff000000u;
    for (int n = 0; n < 3; ++n) {
        const uint32_t c = (bgr555 >> (5 * n)) & 31u;
        out |= ((c << 3) | (c >> 2)) << (8 * n); /* as the composition widens a DS colour (compose.h kd_fine) */
    }
    return out;
}

/* The colour engine `engine` gives an indexed texel in slot `slot` (as
 * compose.h kd_element_layer and kd_element_sprites do). */
static uint32_t colour_of(int engine, uint32_t slot, uint32_t t)
{
    const uint8_t *pal = (const uint8_t *)KHDAYS_W(0x05000000u + (uint32_t)engine * 0x400u);
    if ((t & KET_OPAQUE) == 0u) {
        return 0u;
    }
    if (slot & KES_SPRITES) {
        const uint32_t i = 0x200u + (t & 0xffu) * 2u;
        return rgb_of((uint32_t)(pal[i] | pal[i + 1] << 8) & 0x7fffu);
    }
    if (t & KET_EXTENDED) {
        const uint32_t io = engine ? 0x1000u : 0u;
        const uint32_t dispcnt = IO32(io), bg = slot & KES_NUMBER_MASK;
        const uint32_t cnt = IO16(io + 0x08u + 2u * bg);
        if (dispcnt & (1u << 30)) {
            const uint32_t ext = (bg < 2u && (cnt & 0x2000u)) ? bg + 2u : bg; /* gfx/describe.c ext_slot */
            const uint32_t a = ext * 0x2000u + ((t >> KET_EXT_PAL_SHIFT) & 15u) * 512u + (t & 0xffu) * 2u;
            const uint8_t *page =
                khdays_vram_pages()->page[engine ? KHDAYS_AREA_BBGEXT : KHDAYS_AREA_ABGEXT][a / KHDAYS_VRAM_PAGE];
            return page != NULL
                       ? rgb_of((uint32_t)(page[a % KHDAYS_VRAM_PAGE] | page[a % KHDAYS_VRAM_PAGE + 1] << 8) & 0x7fffu)
                       : rgb_of(0);
        }
    }
    return rgb_of((uint32_t)(pal[(t & 0xffu) * 2u] | pal[(t & 0xffu) * 2u + 1u] << 8) & 0x7fffu);
}

uint32_t khdays_ui_palette_colour(int engine, uint32_t slot, uint32_t indexed)
{
    return colour_of(engine, slot, indexed);
}

uint32_t khdays_ui_palette_hash(int engine)
{
    /* Extended palette selectors can change colors without changing palette bytes. */
    const uint32_t io = engine ? 0x1000u : 0u;
    const uint32_t selectors =
        ((IO32(io) >> 30) & 1u) | ((IO16(io + 0x08u) & 0x2000u) >> 12) | ((IO16(io + 0x0au) & 0x2000u) >> 11);
    return (palettes_of(engine) ^ selectors) * 16777619u;
}

/* The image element `n` draws on the other screen: its own, in direct colour. */
uint32_t khdays_ui_element_rgba(const KhdaysUiElement *element, int x, int y)
{
    if (element == NULL || element->image < 0 || element->image >= image_count)
        return 0;
    const Image *im = &images[element->image];
    const KhdaysTextureReplacement *r = khdays_textures_replacement(im->replacement);
    if (r == NULL || r->rgba == NULL || x < 0 || y < 0 || x >= im->width || y >= im->height)
        return 0;
    const uint32_t t = r->rgba[(size_t)y * (size_t)im->width + (size_t)x];
    return (element->slot & KES_DIRECT) ? t : colour_of(element->screen, element->slot, t);
}

static int direct_image(const Entry *n)
{
    Image *im = &images[n->e.image];
    if (im->direct < 0) {
        const int direct = khdays_ui_image_get(im->width, im->height);
        im = &images[n->e.image]; /* the array may have moved: writing through the old `im` would hit freed memory */
        im->direct = direct;
        im->direct_version = im->version - 1u;
        if (direct < 0) {
            return -1;
        }
    }
    if (im->direct_version != im->version || im->direct_palettes != palettes_seen[n->source]) {
        const KhdaysTextureReplacement *r = khdays_textures_replacement(im->replacement);
        uint32_t *out = khdays_ui_image_begin(im->direct);
        if (r == NULL || r->rgba == NULL || out == NULL) {
            return -1;
        }
        uint32_t palette[256];
        for (unsigned i = 0; i < 256; ++i)
            palette[i] = colour_of(n->source, n->e.slot, KET_OPAQUE | i);
        for (size_t i = 0; i < (size_t)im->width * (size_t)im->height; ++i) {
            const uint32_t t = r->rgba[i];
            out[i] = !(t & KET_OPAQUE)    ? 0u
                     : (t & KET_EXTENDED) ? colour_of(n->source, n->e.slot, t)
                                          : palette[t & 255u];
        }
        khdays_ui_image_end(im->direct);
        im->direct_version = im->version;
        im->direct_palettes = palettes_seen[n->source];
    }
    return im->direct;
}

int khdays_ui_element_direct(const KhdaysUiElement *element)
{
    if (element->slot & KES_DIRECT)
        return khdays_ui_image_replacement(element->image);
    Entry n;
    memset(&n, 0, sizeof(n));
    n.e = *element;
    n.source = element->screen;
    palettes_seen[n.source] = palettes_of(n.source);
    return khdays_ui_image_replacement(direct_image(&n));
}

/* Widescreen: each element's group, as the game's pieces are made (gpu2d.h KhdaysGpu2dWide) -- the
 * elements of engine A no layout line places whose 8x8 cells touch one another's -- and the group's
 * DS columns. -1: in none (another engine's, or a line places it). */
static int *group_of;
static float (*group_x)[2];
static int group_room;

static int group_root(int i)
{
    while (group_of[i] != i) {
        group_of[i] = group_of[group_of[i]];
        i = group_of[i];
    }
    return i;
}

static int cells_touch(const KhdaysUiElement *a, const KhdaysUiElement *b)
{
    const int ax0 = (int)floorf(a->x / 8.0f), ax1 = (int)floorf((a->x + a->w - 1.0f) / 8.0f);
    const int ay0 = (int)floorf(a->y / 8.0f), ay1 = (int)floorf((a->y + a->h - 1.0f) / 8.0f);
    const int bx0 = (int)floorf(b->x / 8.0f), bx1 = (int)floorf((b->x + b->w - 1.0f) / 8.0f);
    const int by0 = (int)floorf(b->y / 8.0f), by1 = (int)floorf((b->y + b->h - 1.0f) / 8.0f);
    const int x_over = ax0 <= bx1 && bx0 <= ax1, y_over = ay0 <= by1 && by0 <= ay1;
    const int x_next = ax0 <= bx1 + 1 && bx0 <= ax1 + 1, y_next = ay0 <= by1 + 1 && by0 <= ay1 + 1;
    return (x_over && y_next) || (y_over && x_next); /* sharing a cell, or side by side */
}

/* Gives every element its group (group_of, group_x); 0 when there was no room for them. */
static int find_groups(void)
{
    if (group_room < entry_count) {
        int *g = (int *)realloc(group_of, (size_t)entry_count * sizeof(*group_of));
        float(*gx)[2] = g != NULL ? (float(*)[2])realloc(group_x, (size_t)entry_count * sizeof(*group_x)) : NULL;
        if (g != NULL) {
            group_of = g;
        }
        if (gx == NULL) {
            return 0;
        }
        group_x = gx;
        group_room = entry_count;
    }
    for (int i = 0; i < entry_count; ++i) {
        const Entry *n = &entries[i];
        const int alone = n->follows >= 0 || n->e.screen != 0 || n->e.w <= 0.0f || n->e.h <= 0.0f ||
                          khdays_ui_mode(n->part) != KHDAYS_UI_ON || khdays_ui_layout_names(n->e.id);
        group_of[i] = alone ? -1 : i;
    }
    for (int i = 0; i < entry_count; ++i) {
        for (int k = i + 1; k < entry_count && group_of[i] >= 0; ++k) {
            if (group_of[k] >= 0 && cells_touch(&entries[i].box, &entries[k].box)) {
                const int a = group_root(i), b = group_root(k);
                if (a != b) {
                    group_of[b] = a;
                }
            }
        }
    }
    for (int i = 0; i < entry_count; ++i) {
        group_x[i][0] = 1.0e9f;
        group_x[i][1] = -1.0e9f;
    }
    for (int i = 0; i < entry_count; ++i) {
        if (group_of[i] >= 0) {
            const int r = group_root(i);
            const float x0 = entries[i].box.x, x1 = entries[i].box.x + entries[i].box.w;
            group_x[r][0] = x0 < group_x[r][0] ? x0 : group_x[r][0];
            group_x[r][1] = x1 > group_x[r][1] ? x1 : group_x[r][1];
        }
    }
    return 1;
}

/* KHDAYS_PROFILE: each part's elements' time since the last report */
static unsigned long long part_ticks[KHDAYS_UI_PARTS];

void khdays_ui_collect_report(char *out, int size)
{
    int n = 0;
    out[0] = '\0';
    for (int k = 0; k < 3; ++k) {
        int top = -1;
        for (int part = 0; part < KHDAYS_UI_PARTS; ++part) {
            if (part_ticks[part] != 0 && (top < 0 || part_ticks[part] > part_ticks[top])) {
                top = part;
            }
        }
        if (top < 0) {
            break;
        }
        if (n < size) {
            const char *name = khdays_ui_part_name(top);
            n += snprintf(out + n, (size_t)(size - n), "%s%s %.2f ms", k ? ", " : "", name ? name : "?",
                          khdays_phase_ms(part_ticks[top]));
        }
        part_ticks[top] = 0;
    }
    memset(part_ticks, 0, sizeof(part_ticks));
}

static void collect(int wide_margin, int upper, KhdaysSteps *steps)
{
    static const char *const names[KHDAYS_UI_PARTS] = {
        [KHDAYS_UI_HUD] = "HUD", [KHDAYS_UI_TEXT] = "text", [KHDAYS_UI_PAUSE] = "pause"};
    int grouped;
    static const char **ids;
    static int id_room;
    entry_count = 0;
    memset(record_count, 0, sizeof(record_count));
    for (int list = 0; list < 2; ++list) {
        for (int s = 0; s < 2; ++s) {
            if (left_any_cells[list][s])
                memset(left_cells[list][s], 0, sizeof(left_cells[list][s]));
        }
    }
    for (int s = 0; s < 2; ++s) {
        if (captured_any[s])
            memset(captured_cells[s], 0, sizeof(captured_cells[s]));
    }
    memset(left_obj, 0, sizeof(left_obj));
    memset(left_any_cells, 0, sizeof(left_any_cells));
    memset(left_any_obj, 0, sizeof(left_any_obj));
    memset(captured_any, 0, sizeof(captured_any));
    memset(captured_layers, 0, sizeof(captured_layers));
    khdays_steps_step(steps, "start");
    for (int part = 0; part < KHDAYS_UI_PARTS; ++part) {
        if (emitters[part] != NULL && khdays_ui_mode(part) != KHDAYS_UI_OFF) {
            const unsigned long long at = khdays_phase_start();
            ++trim_collects; /* cpu_trim's window's counts */
            if (alike_enabled() && probes[part] != NULL && saved[part].valid &&
                saved[part].mode == khdays_ui_mode(part) && probes[part]() == 0) {
                /* its inputs have not moved since it last emitted: what it drew then
                 * stands again, its elements and its left-out bits as they were */
                replay_part(&saved[part]);
                ++trim_replayed;
            } else {
                memcpy(before_cells, left_cells, sizeof(before_cells));
                memcpy(before_obj, left_obj, sizeof(before_obj));
                memcpy(before_captured, captured_cells, sizeof(before_captured));
                memcpy(before_captured_layers, captured_layers, sizeof(before_captured_layers));
                const int first = entry_count;
                const unsigned long long emit_at = khdays_waits_ticks();
                emitters[part]();
                save_part(part, first);
                ++trim_emits;
                trim_emit_ticks += khdays_waits_ticks() - emit_at;
            }
            if (at != 0) {
                part_ticks[part] += khdays_phase_start() - at;
            }
            khdays_steps_step(steps, names[part] != NULL ? names[part] : "a part");
        } else if (saved[part].valid) {
            saved[part].valid = 0; /* off, or nothing emits for it: what it saved is stale */
        }
    }
    /* the layout's sections apply while an element of their id is there */
    if (id_room < entry_count) {
        const char **grown = (const char **)realloc((void *)ids, (size_t)entry_count * sizeof(*ids));
        if (grown != NULL) {
            ids = grown;
            id_room = entry_count;
        }
    }
    for (int i = 0; i < entry_count && i < id_room; ++i) {
        ids[i] = entries[i].e.id;
    }
    khdays_ui_layout_frame(ids, entry_count < id_room ? entry_count : id_room);
    /* Only find groups when there are elements that could be grouped:
     * not placed, no layout name, on screen 0, with positive size. */
    int any_groupable = 0;
    if (wide_margin > 0) {
        for (int i = 0; i < entry_count; ++i) {
            const Entry *n = &entries[i];
            if (n->follows < 0 && n->e.screen == 0 && n->e.w > 0.0f && n->e.h > 0.0f &&
                khdays_ui_mode(n->part) == KHDAYS_UI_ON && !khdays_ui_layout_names(n->e.id)) {
                any_groupable = 1;
                break;
            }
        }
    }
    grouped = any_groupable && find_groups();
    placed_clear(entry_count);
    for (int i = 0; i < entry_count; ++i) {
        Entry *n = &entries[i];
        n->seq = i;
        n->source = n->e.screen;
        n->dx = n->e.x, n->dy = n->e.y, n->dw = n->e.w, n->dh = n->e.h;
        n->dslot = n->e.slot;
        n->placed = 0;
        n->leader = n->follows;
        if (n->leader >= 0)
            continue;
        if (khdays_ui_mode(n->part) == KHDAYS_UI_ON) {
            /* if one with its id is placed already (a piece's other layers), it goes the same way */
            const int found = n->e.id != NULL ? placed_find(n->source, n->e.id) : -1;
            if (found >= 0) {
                n->leader = found;
            }
            if (n->leader < 0) {
                /* where the layout puts it (the check compares at the DS's place) */
                const float *group = grouped && group_of[i] >= 0 ? group_x[group_root(i)] : NULL;
                float x = n->box.x, y = n->box.y, w = n->box.w, h = n->box.h;
                n->placed = khdays_ui_layout_place(n->e.id, &n->e.screen, upper, wide_margin, group, &x, &y, &w, &h,
                                                   &n->e.slot, &n->order);
                if (n->placed && n->e.id != NULL) {
                    placed_insert(n->source, n->e.id, i);
                }
                const float sx = n->box.w > 0 ? w / n->box.w : 1, sy = n->box.h > 0 ? h / n->box.h : 1;
                n->e.x = x + (n->e.x - n->box.x) * sx;
                n->e.y = y + (n->e.y - n->box.y) * sy;
                n->e.w *= sx;
                n->e.h *= sy;
            }
        }
    }
    /* an element no line places, lying in one a line places (the text in a
     * HUD piece), moves with it: with the smallest one of its own engine that
     * holds the middle of what the screen shows of it (a canvas can be wider
     * than the screen) */
    /* Pre-filter: collect indices of entries that can be parents (placed, positive size).
     * The list is kept between frames (grown as needed): the collect runs every VBlank, and a
     * malloc/free pair per frame was a measurable part of its time. */
    {
        static int *parent_candidates;
        static int parent_room; /* how many entries the buffer holds, once allocated */
        int candidate_count = 0;
        int room = parent_room;
        if (entry_count > room) {
            int *grown = (int *)realloc(parent_candidates, (size_t)entry_count * sizeof(int));
            if (grown != NULL) {
                parent_candidates = grown;
                parent_room = room = entry_count;
            } else {
                /* Out of memory: no candidates this pass, so unplaced elements keep their design
                 * coordinates (what the original malloc-failure path did). parent_room keeps the
                 * buffer's real size so a later pass can use it, and growing is retried then. */
                room = 0;
            }
        }
        for (int k = 0; k < entry_count && candidate_count < room; ++k) {
            const Entry *q = &entries[k];
            if (q->placed && q->dw > 0.0f && q->dh > 0.0f) {
                parent_candidates[candidate_count++] = k;
            }
        }
        for (int i = 0; i < entry_count; ++i) {
            Entry *n = &entries[i];
            const Entry *parent = NULL;
            float mx, my;
            if (n->placed || khdays_ui_mode(n->part) != KHDAYS_UI_ON) {
                continue;
            }
            if (n->leader >= 0) {
                parent = &entries[n->leader];
                goto follow;
            }
            mx = ((n->dx > 0.0f ? n->dx : 0.0f) + (n->dx + n->dw < 256.0f ? n->dx + n->dw : 256.0f)) / 2.0f;
            my = ((n->dy > 0.0f ? n->dy : 0.0f) + (n->dy + n->dh < 192.0f ? n->dy + n->dh : 192.0f)) / 2.0f;
            for (int ci = 0; ci < candidate_count; ++ci) {
                const int k = parent_candidates[ci];
                const Entry *q = &entries[k];
                if (k == i || q->source != n->source || mx < q->dx || my < q->dy || mx >= q->dx + q->dw ||
                    my >= q->dy + q->dh) {
                    continue;
                }
                if (parent == NULL || q->dw * q->dh < parent->dw * parent->dh) {
                    parent = q;
                }
            }
        follow:
            if (parent != NULL) {
                const float sx = parent->e.w / parent->dw, sy = parent->e.h / parent->dh;
                n->e.x = parent->e.x + (n->dx - parent->dx) * sx;
                n->e.y = parent->e.y + (n->dy - parent->dy) * sy;
                n->e.w = n->dw * sx;
                n->e.h = n->dh * sy;
                n->e.screen = parent->e.screen;
                n->order = parent->order;
                if (n->leader >= 0 &&
                    (n->dslot & (KES_SPRITES | KES_NUMBER_MASK)) == (parent->dslot & (KES_SPRITES | KES_NUMBER_MASK))) {
                    /* of its id and its layer (a piece's mods' tiles over it, ui/hud.c): its layer too */
                    n->e.slot = (n->e.slot & ~(KES_SPRITES | KES_NUMBER_MASK)) |
                                (parent->e.slot & (KES_SPRITES | KES_NUMBER_MASK));
                }
            }
        }
    }
    /* one drawn on the other screen in a slot that is the 3D there (engine A's
     * BG0, DISPCNT bit 3) goes to the BG layer drawn above the others, above
     * that layer's elements, as it was above them on its own screen */
    for (int i = 0; i < entry_count; ++i) {
        Entry *n = &entries[i];
        if (n->e.screen != n->source && n->e.screen == 0 && !(n->e.slot & KES_SPRITES) &&
            (n->e.slot & KES_NUMBER_MASK) == 0u && (IO32(0) & 0x08u)) {
            int best = 1;
            for (int b = 2; b < 4; ++b) {
                if ((IO16(0x08u + 2u * (uint32_t)b) & 3u) < (IO16(0x08u + 2u * (uint32_t)best) & 3u)) {
                    best = b;
                }
            }
            n->e.slot = (n->e.slot & ~KES_NUMBER_MASK) | (uint32_t)best;
            n->order += 1;
        }
    }
    for (int e = 0; e < 2; ++e) {
        int moved = 0;
        for (int i = 0; i < entry_count && !moved; ++i) {
            moved =
                entries[i].source == e &&
                (entries[i].e.screen != e || ((entries[i].e.slot & KES_PICTURE) && !(entries[i].e.slot & KES_DIRECT)));
        }
        if (moved) {
            palettes_seen[e] = palettes_of(e);
        }
    }
    qsort(entries, (size_t)entry_count, sizeof(Entry), above);
    for (int i = 0; i < entry_count; ++i) {
        Entry *n = &entries[i];
        if (n->part != KHDAYS_UI_PAUSE && !(n->dslot & KES_SPRITES) &&
            ((captured_layers[n->source] >> (n->dslot & KES_NUMBER_MASK)) & 1u)) {
            /* a layer the window's own picture stands for (the game's pause on it now): another part's element
             * there stands for what the layer no longer shows (a scene's text canvas, its characters the
             * pause's now) */
            continue;
        }
        if ((n->e.screen != n->source || (n->e.slot & KES_PICTURE)) && !(n->e.slot & KES_DIRECT)) {
            /* Independent images and cross-screen elements need colours from their source palette. */
            const int direct = direct_image(n);
            if (direct < 0) {
                continue;
            }
            n->e.image = direct;
            n->e.slot |= KES_DIRECT;
        }
        if (khdays_ui_mode(n->part) == KHDAYS_UI_ON) {
            add_record(n->e.screen, 0, n);
        }
        if (n->e.screen == n->source) {
            add_record(n->e.screen, 1, n); /* (the check's list keeps the DS's place) */
        }
    }
}

void khdays_ui_collect(int wide_margin, int upper)
{
    const unsigned long long at = khdays_stall_part_now(); /* STALLPARTS: a late frame's log */
    static KhdaysSteps steps; /* which part, a slow one not saying it itself (the pause, the places) */
    khdays_steps_begin(&steps);
    collect(wide_margin, upper, &steps);
    khdays_steps_step(&steps, "places");
    khdays_steps_end(&steps, "text and HUD", 16.0);
    khdays_stall_part_add(KHDAYS_STALL_COLLECT, at);
}

const uint32_t *khdays_ui_records(int screen, int list, uint32_t *count)
{
    *count = record_count[screen & 1][list != 0];
    return records[screen & 1][list != 0];
}

int khdays_ui_checked_bounds(int screen, int *x0, int *y0, int *x1, int *y1)
{
    int any = 0;
    for (int i = 0; i < entry_count; ++i) {
        const Entry *n = &entries[i];
        int ax, ay, bx, by;
        if (n->e.screen != screen || khdays_ui_mode(n->part) == KHDAYS_UI_OFF) {
            continue;
        }
        ax = (int)n->e.x;
        ay = (int)n->e.y;
        bx = (int)(n->e.x + n->e.w + 0.999f);
        by = (int)(n->e.y + n->e.h + 0.999f);
        if (!any) {
            *x0 = ax, *y0 = ay, *x1 = bx, *y1 = by;
            any = 1;
        } else {
            *x0 = ax < *x0 ? ax : *x0;
            *y0 = ay < *y0 ? ay : *y0;
            *x1 = bx > *x1 ? bx : *x1;
            *y1 = by > *y1 ? by : *y1;
        }
    }
    return any;
}

const char *khdays_ui_element_at(int screen, int list, float x, float y)
{
    const uint32_t n = record_count[screen & 1][list != 0];
    const uint32_t *r = records[screen & 1][list != 0];
    for (uint32_t i = 0; i < n; ++i, r += KE_WORDS) {
        float ex, ey, ew, eh;
        memcpy(&ex, &r[KE_X], sizeof(float));
        memcpy(&ey, &r[KE_Y], sizeof(float));
        memcpy(&ew, &r[KE_W], sizeof(float));
        memcpy(&eh, &r[KE_H], sizeof(float));
        if (x >= ex && y >= ey && x < ex + ew && y < ey + eh) {
            return record_ids[screen & 1][list != 0][i];
        }
    }
    return NULL;
}

const uint8_t *khdays_ui_left_out_cell_bits(int screen, int list)
{
    return left_any_cells[list != 0][screen & 1] ? left_cells[list != 0][screen & 1] : NULL;
}

const uint8_t *khdays_ui_left_out_obj_bits(int screen, int list)
{
    return left_any_obj[list != 0][screen & 1] ? left_obj[list != 0][screen & 1] : NULL;
}
