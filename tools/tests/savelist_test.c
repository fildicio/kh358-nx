/* SAVELIST's host test: the port's save list state machine (port/runtime/menus/savelist.c) driven
 * against a scripted button stream, bit for bit vs the expected event sequence -- the cursor's
 * moves (and its wrap), the game's own lists in pages (the guard's fallback: paging at the page's
 * edges, the game's own moves inside a page), the slot choose on both lists (the file put under
 * the game's slot 1, the game's cursor steered there, A/X/B handed), the delete with X, the
 * guest's row (Y), and the camp's save screen (save, saved, back to the slots). Every event is one
 * of: view:N (the port's file view), page:N (the page view's top), show:N (file N put under the
 * game's slot 1), cur:N (the port's cursor), cursor:N (the game's own cursor moved by the port),
 * hand:xyz (the buttons that reached the game that frame), played:N (the file being played),
 * saved:N / del:N (the fake game wrote/deleted file N), entries:N / prompt:N (the camp's redraw
 * back to its slots), sfx:N, redraw. And draw:page / draw:cover / draw:game: the title scenario's
 * visible screen -- who draws over the list's picture (khdays_savelist_title_load_cover): the
 * port's load page whole (draw:page), black over the game's own list while the page cannot draw
 * (draw:cover, title-load-flash2) or nothing (draw:game, the ab off turn among them). The expected
 * strings below are the spec: any drift in who
 * owns the D-pad, in the steering, or in the slot the game sees fails here first.
 *
 * The fake game behind the state machine keeps its own list in step (the hidden DS list): its
 * cursor word moves with the handed direction keys (UP steps back, DOWN on), A/X open its
 * questions, and it loads/saves/deletes the file the port put under its slot 1 -- so "the right
 * slot" is asserted end to end.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   tools/tests/savelist_test.sh
 * Sabotage (must FAIL, exit 1): the same with -DSAVELIST_SABOTAGE (savelist.c shows the file next
 * to the cursor's to the game: load would write the wrong slot), and with -DTITLELOAD_SABOTAGE
 * (khdays_savelist_title_load_page names the wrong list: the title's load page would not draw),
 * and with -DFLASH_SABOTAGE (khdays_savelist_frame_done a no-op: the view a game frame late) and
 * with -DFLASH2_SABOTAGE (khdays_savelist_title_load_cover's cover gone: the game's own DS list
 * shows whenever the port's page is not ready -- title-load-flash2).
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khdays_ds_symbols.h" /* the test fixture's DS addresses (tools/tests/savelist_test.sh) */

#include "../../port/hal/hal.h"
#include "../../port/runtime/core/game_memory.h"
#include "../../port/runtime/input/input.h"
#include "../../port/runtime/menus/saveslots.h"
#include "../../port/runtime/menus/savelist.h"
#include "../../port/runtime/mods/installed.h"

int khdays_title_load_dark(void) { return 0; } /* newgame.c's: Continue's fade to black */

/* ---- The event log ----------------------------------------------------------------------------- */

static char events[65536];
static int events_at;

static void ev(const char *format, ...)
{
    va_list args;
    int n;
    if (events_at != 0 && events_at < (int)sizeof(events) - 1) {
        events[events_at++] = ' ';
    }
    va_start(args, format);
    n = vsnprintf(events + events_at, sizeof(events) - (size_t)events_at, format, args);
    va_end(args);
    events_at += n > 0 ? n : 0;
}

static int failures;

static void same(const char *want, const char *name)
{
    events[events_at] = '\0';
    if (strcmp(events, want) != 0) {
        fprintf(stderr, "FAIL %s:\n  want: %s\n  got:  %s\n", name, want, events);
        ++failures;
    }
}

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                               \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

/* ---- The game's memory ------------------------------------------------------------------------- */

unsigned char *khdays_window; /* window.h: reference 0's host address */
u8 *khdays_io_host;           /* io.h: IO16's registers (publish reads MASTER_BRIGHT) */

static u32 vblank;    /* khdays_events_vblank_count: one frame's step each frame() */
static int setting_on; /* khdays_switch_hd_save_list_on: hd_save_list's way */
static int mod_file;  /* layouts/save/en/save.txt is on the card */
static int overhaul;  /* KHDAYS_MOD_MENU_OVERHAUL is installed */
static unsigned overlay_mask; /* bit per loaded overlay id (0 the title's, 25 the story camp's) */

/* The fake game's words (the layouts' documented offsets: docs/RUNTIME_MAP.md 15.4) */
#define CTX_TITLE 0x02010000u
#define CTX_CAMP 0x02020000u
#define TITLE_CTX 0x02030000u /* the title's own context (its key repeat) */
#define MENU_CAMP 0x02028000u
#define T_GUEST_SHOWN 0x4accu
#define T_STATE 0x4ad0u
#define T_SECOND 0x4ad4u
#define T_CHECK_STEP 0x4ae0u
#define T_PAGE 0x4b08u
#define T_RECORDS 0x4b10u
#define T_RECORD_HOLDS 0x10u
#define T_YES 0x4b70u
#define T_CARD_ERROR 0x6a48u
#define T_REPEAT 0x4be8u
#define C_PAGE 0x959cu /* the camp's context's menu word */
#define C_REPEAT 0x963eu
#define M_SLOT 0x0u
#define M_PHASE 0x4u
#define M_OPENING_SLOT 0x8u
#define M_OPENING 0xcu
#define M_ENTRIES 0x10u
#define M_ENTRY_SIZE 0x1cu
#define M_ENTRY_HOLDS 0x10u
#define M_YES 0x64u
#define M_SLOT_X 0x140u
#define M_ERROR 0x23cu
#define M_READING 0x244u
#define M_COUNTER 0x1ef8u
#define CAMP_RUNNING 0x020b574cu  /* the word naming the story camp's running screen */
#define CAMP_TABLE 0x020b4ab0u    /* its screens' handler table */
#define CAMP_SAVE_SCREEN 0x020b4e2cu /* its save screen's hooks */
#define CAMP_CONTEXT 0x020b5748u  /* its context's word */
enum { M_PICK, M_ASK, M_SAVING, M_READING_AGAIN, M_DONE, M_FAILED };

static void w32(KhdaysRef at, unsigned value)
{
    wr32(at, value);
}

static void w8(KhdaysRef at, unsigned char value)
{
    *(volatile unsigned char *)KHDAYS_W(at) = value;
}

static unsigned r32(KhdaysRef at)
{
    return rd32(at);
}

static void clear(KhdaysRef at, unsigned bytes)
{
    memset(KHDAYS_W(at), 0, bytes);
}

/* ---- The slots' fake (saveslots.h) -------------------------------------------------------------- */

static u8 states[KHDAYS_SLOT_COUNT][KHDAYS_STATE_BYTES];
static int fstate[KHDAYS_SLOT_COUNT]; /* KHDAYS_SLOT_* */
static int shown_file, port_view;
static int page_top = -1;
static u32 generation;

static void reset_slots(void)
{
    memset(states, 0, sizeof(states));
    memset(fstate, 0, sizeof(fstate));
    shown_file = 0;
    port_view = 0;
    page_top = -1;
}

/* A state's field, as khdays_slots_field reads it: `bits` bits from bit `bit` of the bit array at
 * the state's +0x10 (32-bit words, the first bit the word's highest). */
static void set_field(u8 *state, int bit, int bits, unsigned value)
{
    unsigned *words = (unsigned *)(void *)(state + 0x10);
    for (int i = 0; i < bits; ++i) {
        const int b = bit + i;
        const unsigned mask = 1u << (31 - (b & 31));
        if ((value >> (bits - 1 - i)) & 1u) {
            words[b >> 5] |= mask;
        } else {
            words[b >> 5] &= ~mask;
        }
    }
}

u32 khdays_slots_field(const u8 *state, int bit, int bits)
{
    const unsigned *words = (const unsigned *)(const void *)(state + 0x10);
    unsigned out = 0;
    for (int i = 0; i < bits; ++i) {
        const int b = bit + i;
        out = (out << 1) | ((words[b >> 5] >> (31 - (b & 31))) & 1u);
    }
    return out;
}

static u32 counter_of(int file)
{
    return khdays_slots_field(states[file], 0xc77, 16) << 16 | khdays_slots_field(states[file], 0xc87, 16);
}

u32 khdays_slots_generation(void)
{
    return generation;
}

int khdays_slots_state(int file, const u8 **state)
{
    if (state != NULL) {
        *state = states[file];
    }
    return fstate[file];
}

int khdays_slots_shown(void)
{
    return shown_file;
}

void khdays_slots_show(int file)
{
    ev("show:%d", file);
    shown_file = file;
}

void khdays_slots_show_page(int top)
{
    if (top != page_top) {
        ev("page:%d", top);
    }
    page_top = top;
}

int khdays_slots_page(void)
{
    return page_top;
}

void khdays_slots_set_port_view(int on)
{
    if (on != port_view) {
        ev("view:%d", on);
    }
    port_view = on;
    if (on) {
        page_top = -1; /* the port's view ends the page view (saveslots.h) */
    }
}

int khdays_slots_latest(void)
{
    int best = -1;
    u32 high = 0;
    for (int f = 0; f < KHDAYS_SLOT_COUNT; ++f) {
        if (fstate[f] == KHDAYS_SLOT_SAVED && (best < 0 || counter_of(f) > high)) {
            best = f;
            high = counter_of(f);
        }
    }
    return best;
}

u32 khdays_slots_highest_counter(void)
{
    const int latest = khdays_slots_latest();
    return latest >= 0 ? counter_of(latest) : 0;
}

int khdays_slots_file_of(int slot)
{
    return page_top >= 0 ? page_top + slot : slot == 0 ? shown_file : -1;
}

/* ---- The rest of the game's side ---------------------------------------------------------------- */

u32 khdays_events_vblank_count(void)
{
    return vblank;
}

int khdays_switch_hd_save_list_on(void)
{
    return setting_on;
}

int GetLanguage(void)
{
    return 1;
}

int khdays_language_wanted(void)
{
    return 0;
}

int GetFrameRateMode(void)
{
    return 2; /* direction(): a repeat step's VBlanks as they are written */
}

int PlaySound(int bank, int sound)
{
    (void)bank;
    if (sound != 0) {
        ev("sfx:%d", sound);
    }
    return 0;
}

int khdays_overlay_loaded(int id)
{
    return (int)((overlay_mask >> id) & 1u);
}

int khdays_mod_installed(int mod)
{
    return mod == KHDAYS_MOD_MENU_OVERHAUL ? overhaul : 0;
}

int khdays_mods_started_count(void)
{
    return 1;
}

static int find_calls; /* khdays_mods_find asks, all paths */

int khdays_mods_find(const char *relative, char *path, int size)
{
    ++find_calls;
    if (!mod_file || strncmp(relative, "layouts/save/", 13) != 0) {
        return 0;
    }
    snprintf(path, (size_t)size, "save.txt");
    return 1;
}

void khdays_missions_loaded(int file)
{
    ev("played:%d", file);
}

void khdays_log(const char *format, ...)
{
    (void)format;
}

/* the flash's lines' clock (savelist.c's GetTickCount64 -> the shim's tick): a frame's worth per
 * frame(), settable when a scenario cares (title-load-flash2) */
static unsigned long long tick_ms = 1000;
unsigned long long khdays_switch_tick_count_ms(void)
{
    return tick_ms;
}

void khdays_autosave_set_mode(int mode)
{
    (void)mode;
}

int GameState_GetField(int field, int bits)
{
    (void)field;
    (void)bits;
    return 0; /* the camp's cursor starts on its slot 0 */
}

/* The counts' grid: the level counted lands at the record's +0x78 (level_of) */
void NNS_FndInitList(KhdaysRef list, unsigned short offset)
{
    (void)list;
    (void)offset;
}

KhdaysRef NNS_FndAllocFromDefaultExpHeapEx(unsigned int size, int align)
{
    (void)size;
    (void)align;
    return 0x02300000u;
}

int NNSi_FndFreeFromDefaultHeap(KhdaysRef block)
{
    (void)block;
    return 0;
}

static int in_vblank, vblank_loads; /* the frame's publish runs in the VBlank interrupt: no game load there */

int MsgDb_IsLoaded(int id)
{
    vblank_loads += in_vblank;
    (void)id;
    return 1;
}

int MsgDb_LoadDb(int id, int mode)
{
    (void)id;
    (void)mode;
    return 0;
}

int ResSlot_Release_2(int id)
{
    (void)id;
    return 0;
}

static void count_cells(KhdaysRef record)
{
    wr32(record + 0x78u, 3); /* level_of: the count plus one -> 4 */
}

void Ov000_InitRecordContext(KhdaysRef record, KhdaysRef zero)
{
    (void)record;
    (void)zero;
}

void Ov000_BuildMenuGrid(KhdaysRef record, KhdaysRef work, KhdaysRef list, KhdaysRef ids)
{
    (void)record;
    (void)work;
    (void)list;
    (void)ids;
}

void Ov000_RebuildViewAndCountCells(KhdaysRef record, KhdaysRef grid, KhdaysRef list, int unused)
{
    (void)grid;
    (void)list;
    (void)unused;
    count_cells(record);
}

void Ov000_ReleaseHandleGridAndList(KhdaysRef record, KhdaysRef grid, KhdaysRef list)
{
    (void)record;
    (void)grid;
    (void)list;
}

KhdaysRef func_ov000_02058360(KhdaysRef record)
{
    return record;
}

int Ov000_LookupTypeCode(int which)
{
    return which;
}

#define COUNTING_STUBS(prefix)                                                                                         \
    void prefix##_##InitRecordContext(KhdaysRef record, KhdaysRef zero)                                                \
    {                                                                                                                  \
        (void)record;                                                                                                  \
        (void)zero;                                                                                                    \
    }                                                                                                                  \
    void prefix##_##BuildMenuGrid(KhdaysRef record, KhdaysRef work, KhdaysRef list, KhdaysRef ids)                     \
    {                                                                                                                  \
        (void)record;                                                                                                  \
        (void)work;                                                                                                    \
        (void)list;                                                                                                    \
        (void)ids;                                                                                                     \
    }                                                                                                                  \
    void prefix##_##ReleaseHandleGridAndList(KhdaysRef record, KhdaysRef grid, KhdaysRef list)                         \
    {                                                                                                                  \
        (void)record;                                                                                                  \
        (void)grid;                                                                                                    \
        (void)list;                                                                                                    \
    }                                                                                                                  \
    int prefix##_##LookupTypeCode(int which)                                                                           \
    {                                                                                                                  \
        return which;                                                                                                  \
    }

COUNTING_STUBS(Ov025)
COUNTING_STUBS(Ov008)

void Ov025_RebuildViewAndCountCells(KhdaysRef record, KhdaysRef grid, KhdaysRef list, int unused)
{
    (void)grid;
    (void)list;
    (void)unused;
    count_cells(record);
}

void Ov008_RebuildViewAndCountCells(KhdaysRef record, KhdaysRef grid, KhdaysRef list, int unused)
{
    (void)grid;
    (void)list;
    (void)unused;
    count_cells(record);
}

KhdaysRef func_ov025_02087254(KhdaysRef record)
{
    return record;
}

KhdaysRef func_ov008_02053464(KhdaysRef record)
{
    return record;
}

void Ov000_RefreshSelectionGroupDraw(void)
{
    ev("redraw");
}

void Ov000_UpdateNumberDisplays(void)
{
}

void Ov000_PlaceCursorByMode(int enabled, int mode)
{
    (void)enabled;
    ev("cursor:%d", mode);
}

void Ov025_SaveMenu_RefreshRows(KhdaysRef menu)
{
    (void)menu;
}

void Ov025_RefreshSaveRowDigits(void)
{
}

void Ov025_PlaceElementByVariant(KhdaysRef menu, int old, int now)
{
    (void)menu;
    (void)old;
    ev("cursor:%d", now);
}

void Ov008_SaveMenu_RefreshRows(KhdaysRef menu)
{
    (void)menu;
}

void Ov008_RefreshSaveRowDigits(KhdaysRef menu)
{
    (void)menu;
}

void Ov008_PlaceElementByVariant(KhdaysRef menu, int old, int now)
{
    (void)menu;
    (void)old;
    ev("cursor:%d", now);
}

void Ov025_SetMenuEntriesVisible(int shown, int prompt)
{
    (void)prompt;
    ev("entries:%d", shown);
}

void Ov025_SaveMenuDrawPrompt(KhdaysRef menu, int phase)
{
    (void)menu;
    ev("prompt:%d", phase);
}

void Ov008_SetMenuEntriesVisible(int shown, int prompt)
{
    (void)prompt;
    ev("entries:%d", shown);
}

void Ov008_SaveMenuDrawPrompt(KhdaysRef menu, int phase)
{
    (void)menu;
    ev("prompt:%d", phase);
}

/* ---- The fake game ----------------------------------------------------------------------------- */

enum { MODE_NONE, MODE_TITLE, MODE_CAMP };
static int mode;

/* The buttons that reach the game, applied to its own lists: the hidden DS list kept in step */
static void fake_game(u16 out)
{
    if (mode == MODE_TITLE) {
        unsigned state = r32(CTX_TITLE + T_STATE);
        const int guest = *(volatile unsigned char *)KHDAYS_W(CTX_TITLE + T_GUEST_SHOWN) != 0;
        const unsigned places = guest ? 4u : 3u;
        if (r32(KHDAYS_DS_data_ov000_0205ac24) == 0) {
            /* the title's own menu, its list not open (Ov000_LoadScreenInit not run yet): A on
             * "Load Game" opens the game's own list, its first state the fade out -- from this
             * frame its DS list is what the picture holds */
            if (out & KHDAYS_KEY_A) {
                w32(KHDAYS_DS_data_ov000_0205ac24, CTX_TITLE);
                w32(CTX_TITLE + T_STATE, 0u);
            }
        } else if (state == 0u || state == 1u) {
            w32(CTX_TITLE + T_STATE, state + 1u); /* the fade out, the fade in */
        } else if (state == 2u) {
            if (out & KHDAYS_KEY_UP) {
                w32(CTX_TITLE + T_PAGE, (r32(CTX_TITLE + T_PAGE) + places - 1u) % places);
            }
            if (out & KHDAYS_KEY_DOWN) {
                w32(CTX_TITLE + T_PAGE, (r32(CTX_TITLE + T_PAGE) + 1u) % places);
            }
            if (out & KHDAYS_KEY_A) {
                w32(CTX_TITLE + T_STATE, 3u); /* its question (load / play as the guest) */
            }
            if (out & KHDAYS_KEY_X) {
                w32(CTX_TITLE + T_STATE, 5u); /* its delete question */
            }
            if (out & KHDAYS_KEY_B) {
                w32(CTX_TITLE + T_STATE, 7u); /* leaving: its list still drawn while it fades */
            }
        } else if (state == 3u) {
            if (out & KHDAYS_KEY_A) {
                w32(CTX_TITLE + T_STATE, 6u); /* loaded */
            }
            if (out & KHDAYS_KEY_B) {
                w32(CTX_TITLE + T_STATE, 2u);
            }
        } else if (state == 5u) {
            if (out & KHDAYS_KEY_A) {
                const int file = khdays_slots_file_of((int)r32(CTX_TITLE + T_PAGE));
                if (file >= 0 && file < KHDAYS_SLOT_COUNT) {
                    fstate[file] = KHDAYS_SLOT_EMPTY;
                    ++generation;
                    ev("del:%d", file);
                }
                w32(CTX_TITLE + T_STATE, 2u);
            }
            if (out & KHDAYS_KEY_B) {
                w32(CTX_TITLE + T_STATE, 2u);
            }
        } else if (state == 6u) {
            w32(CTX_TITLE + T_STATE, 2u);
        } else if (state == 7u) {
            w32(CTX_TITLE + T_STATE, 8u); /* done */
        } else if (state == 8u) {
            /* the screen closed: the title's menu draws from this frame (the context freed) */
            w32(KHDAYS_DS_data_ov000_0205ac24, 0u);
        }
    } else if (mode == MODE_CAMP) {
        const int phase = (int)r32(MENU_CAMP + M_PHASE);
        if (phase == M_PICK) {
            if (out & KHDAYS_KEY_UP) {
                w32(MENU_CAMP + M_SLOT, (r32(MENU_CAMP + M_SLOT) + 2u) % 3u); /* StepSelectionBackward */
            }
            if (out & KHDAYS_KEY_DOWN) {
                w32(MENU_CAMP + M_SLOT, (r32(MENU_CAMP + M_SLOT) + 1u) % 3u); /* StepSelectionForward */
            }
            if (out & KHDAYS_KEY_A) {
                w32(MENU_CAMP + M_PHASE, (unsigned)M_ASK);
            }
        } else if (phase == M_ASK) {
            if (out & KHDAYS_KEY_A) {
                const int file = khdays_slots_file_of((int)r32(MENU_CAMP + M_SLOT));
                if (file >= 0 && file < KHDAYS_SLOT_COUNT) {
                    fstate[file] = KHDAYS_SLOT_SAVED;
                    set_field(states[file], 0xc77, 16, 0); /* its save counter on from the highest */
                    set_field(states[file], 0xc87, 16, 1000 + (unsigned)file);
                    ++generation;
                    ev("saved:%d", file);
                }
                w32(MENU_CAMP + M_PHASE, (unsigned)M_SAVING);
            }
            if (out & KHDAYS_KEY_B) {
                w32(MENU_CAMP + M_PHASE, (unsigned)M_PICK);
            }
        } else if (phase == M_SAVING) {
            w32(MENU_CAMP + M_PHASE, (unsigned)M_DONE);
        }
    }
}

/* ---- One frame ---------------------------------------------------------------------------------- */

static int last_cursor = -999;
static int last_draw = -1; /* who draws the list this frame (khdays_savelist_title_load_cover) */
static int draw_each;      /* the flash scenarios: who draws logged every frame, not just on change */
static int page_ready = 1; /* the port's page could draw this frame (its pieces there): the
                            * "page not ready for N frames" scenario drops it (title-load-flash2) */

static void frame(u16 buttons)
{
    const u16 out = khdays_savelist_buttons(buttons);
    KhdaysSaveView v;
    khdays_savelist_view(&v);
    if (v.screen != KHDAYS_SAVELIST_NONE) {
        if (v.cursor != last_cursor) {
            ev("cur:%d", v.cursor);
            last_cursor = v.cursor;
        }
    } else {
        last_cursor = -999;
    }
    if (out != 0) {
        static const char names[] = "abstlrudxyRL";
        static const u16 keys[] = {KHDAYS_KEY_A,    KHDAYS_KEY_B,    KHDAYS_KEY_SELECT, KHDAYS_KEY_START,
                                   KHDAYS_KEY_LEFT, KHDAYS_KEY_RIGHT, KHDAYS_KEY_UP,    KHDAYS_KEY_DOWN,
                                   KHDAYS_KEY_X,    KHDAYS_KEY_Y,    KHDAYS_KEY_R,     KHDAYS_KEY_L};
        char held[16];
        int n = 0;
        for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
            if (out & keys[i]) {
                held[n++] = names[i];
            }
        }
        held[n] = '\0';
        ev("hand:%s", held);
    }
    fake_game(out);
    in_vblank = 1;
    khdays_savelist_frame_done(); /* the game's step is done: the view as the picture just drawn */
    in_vblank = 0;
    {
        /* this frame's picture / who draws over it: draw:page (the port's load page whole over the
         * present), draw:cover (black over the game's own list while the page cannot draw: its
         * pieces not there yet -- title-load-flash2) or draw:game (the port draws nothing: the
         * game's own list). The present asks after the frame is done (window_switch.c), so the
         * probe sits here: the flash of the DS list is a draw:game on a frame whose picture holds
         * that list */
        const int who =
            khdays_savelist_title_load_cover(khdays_savelist_title_load_page() && page_ready);
        if (who != last_draw || draw_each) {
            ev(who == 2 ? "draw:page" : who == 1 ? "draw:cover" : "draw:game");
            last_draw = who;
        }
    }
    ++vblank;
    tick_ms += 16;
}

static void press(u16 key)
{
    frame(key);
    frame(0);
}

static void scenario(const char *name)
{
    (void)name;
    overlay_mask = 0;
    mode = MODE_NONE;
    for (int i = 0; i < 3; ++i) {
        frame(0); /* the lists close; their tail's events dropped */
    }
    events_at = 0;
    last_cursor = -999;
    last_draw = -1;
    draw_each = 0;
    page_ready = 1;
    reset_slots();
    setting_on = 1;
    overhaul = 1;
    mod_file = 1; /* the HD CAMP & SAVE mod's layouts/save/en/save.txt is on the card (the task's premise) */
    clear(CTX_TITLE, 0x7000u); /* the fake game's words: nothing left from the scenario before */
    clear(CTX_CAMP, 0xa000u);
    clear(MENU_CAMP, 0x2000u);
}

/* ---- The scenarios ------------------------------------------------------------------------------ */

/* The title scene with its own menu up (no list yet: the game's list's context not written). */
static void title_menu(void)
{
    overlay_mask = 1u << 0; /* the title's overlay */
    mode = MODE_TITLE;
    w32(KHDAYS_DS_gSceneCtl + 0x8u, 1u); /* SCENE_CURRENT: TITLE_SCENE */
    w32(KHDAYS_DS_gSceneCtl + 0x0u, 0x02002000u);
    w32(0x02002000u + 0x20u, TITLE_CTX); /* OBJECT_HEAP: the title's own context */
    w32(KHDAYS_DS_data_ov000_0205ac24, 0u);
}

/* The title's list open on its files (state 2). */
static void title_open(unsigned page)
{
    title_menu();
    w32(KHDAYS_DS_data_ov000_0205ac24, CTX_TITLE);
    w32(CTX_TITLE + T_STATE, 2u);
    w32(CTX_TITLE + T_PAGE, page);
}

static void test_title_cursor(void)
{
    scenario("title cursor");
    set_field(states[2], 0, 9, 3); /* file 2: day 3 (a save) */
    fstate[2] = KHDAYS_SLOT_SAVED;
    title_open(2); /* the game's own cursor on its slot 3: the steer has a step to take */
    frame(0);
    press(KHDAYS_KEY_DOWN);
    press(KHDAYS_KEY_DOWN);
    press(KHDAYS_KEY_A); /* load file 3 (index 2): shown under slot 1, the game's cursor steered there */
    frame(0);            /* the steer's A */
    press(KHDAYS_KEY_A); /* its question's yes */
    frame(0);            /* loaded: follow_played names the file */
    same("played:-1 view:1 cur:0 draw:page cur:1 cur:2 show:2 hand:d hand:a hand:a played:2",
         "title cursor + load");
}

static void test_title_delete(void)
{
    scenario("title delete");
    set_field(states[1], 0, 9, 5);
    fstate[1] = KHDAYS_SLOT_SAVED;
    title_open(1);
    frame(0);
    press(KHDAYS_KEY_X); /* an empty row: the game's own beep, nothing else */
    press(KHDAYS_KEY_DOWN);
    press(KHDAYS_KEY_X); /* file 2 (index 1): its delete question */
    press(KHDAYS_KEY_B); /* cancelled */
    same("played:-1 view:1 cur:0 draw:page sfx:4 cur:1 show:1 hand:u hand:x hand:b", "title delete + B cancel");
}

static void test_title_guest(void)
{
    scenario("title guest");
    title_open(0);
    w8(CTX_TITLE + T_GUEST_SHOWN, 1u); /* Mission Mode's guest row after the 99 files */
    frame(0);
    press(KHDAYS_KEY_Y); /* the port's own: the guest's row, then the game's A */
    frame(0);
    press(KHDAYS_KEY_A); /* the guest's question's yes */
    frame(0);
    same("played:-1 view:1 cur:0 draw:page cur:99 hand:u hand:a hand:a played:-2", "title guest row (Y)");
}

static void test_title_wrap(void)
{
    scenario("title wrap");
    title_open(0);
    frame(0);
    press(KHDAYS_KEY_UP);   /* the cursor wraps past the first file to the last (the rows scroll) */
    press(KHDAYS_KEY_DOWN); /* and back */
    same("played:-1 view:1 cur:0 draw:page cur:98 cur:0", "title cursor wrap");
}

static void test_camp_save(void)
{
    scenario("camp save");
    overlay_mask = 1u << 25; /* the story camp's overlay (not the title's) */
    mode = MODE_CAMP;
    w32(CAMP_RUNNING, 2u);                     /* the save screen's index in the table */
    w32(CAMP_TABLE + 8u * 2u, CAMP_SAVE_SCREEN);
    w32(CAMP_CONTEXT, CTX_CAMP);
    w32(CTX_CAMP + C_PAGE, MENU_CAMP);
    w32(MENU_CAMP + M_PHASE, (unsigned)M_PICK);
    w32(MENU_CAMP + M_OPENING, 3u);
    w32(MENU_CAMP + M_SLOT, 2u); /* the camp's own cursor on its slot 3 */
    set_field(states[1], 0xc87, 16, 10); /* file 2 (index 1): the save counter's highest -> latest */
    fstate[1] = KHDAYS_SLOT_SAVED;
    khdays_savelist_set_played_file(1); /* the file being played: the cursor starts on it */
    frame(0);
    press(KHDAYS_KEY_DOWN);  /* to the empty file 3 (index 2): "create" */
    press(KHDAYS_KEY_A);     /* save to it: the game's cursor steered to its slot 1 */
    frame(0);                /* the steer's second UP */
    frame(0);                /* the steer's A: the question */
    frame(0);                /* the question waits */
    press(KHDAYS_KEY_A);     /* its yes */
    frame(0);                /* saving */
    press(KHDAYS_KEY_A);     /* "saved": back to the slots (the Menu Overhaul's) */
    press(KHDAYS_KEY_B);     /* and out */
    same("view:1 show:1 cur:1 draw:game cur:2 show:2 hand:u hand:u hand:a hand:a saved:2 entries:1 prompt:0 sfx:1 hand:b",
         "camp save + back to the slots");
}

static void test_pages(void)
{
    scenario("pages");
    setting_on = 0; /* the guard: the game's own lists in pages, as today */
    set_field(states[0], 0xc87, 16, 10);
    fstate[0] = KHDAYS_SLOT_SAVED;
    title_open(0); /* its cursor on slot 1 of a page of three */
    frame(0);      /* the page view starts on the file saved last (file 1, row 1) */
    press(KHDAYS_KEY_UP);   /* at the page's edge: the port moves the page, wraps to the last */
    press(KHDAYS_KEY_DOWN); /* and back to the first */
    press(KHDAYS_KEY_DOWN); /* inside the page: the game's own cursor moves */
    press(KHDAYS_KEY_DOWN);
    press(KHDAYS_KEY_DOWN); /* the next page */
    same("played:-1 page:0 draw:game page:96 redraw cursor:2 page:0 redraw cursor:0 hand:d hand:d page:1 redraw",
         "the game's lists in pages");
}

static void test_guard(void)
{
    scenario("guard");
    setting_on = 0;
    mod_file = 1;
    khdays_savelist_available_forget();
    CHECK(khdays_savelist_available(1) == 0); /* off: the guard stays, byte-identical today */
    setting_on = 1;
    CHECK(khdays_savelist_available(1) == 1); /* on: the port's list is available */
    mod_file = 0;
    khdays_savelist_available_forget(); /* the mods attached again */
    CHECK(khdays_savelist_available(1) == 0); /* no pieces: never the invisible cursor again */
    mod_file = 1;
    khdays_savelist_available_forget();
    CHECK(khdays_savelist_available(0) == 0); /* no language: no list */
    CHECK(khdays_savelist_available(6) == 0);
    CHECK(khdays_savelist_available(2) == 1); /* fr's own pieces */
}

static void test_flip(void)
{
    scenario("flip");
    title_open(0);
    frame(0); /* the port's list */
    setting_on = 0;
    frame(0); /* hd_save_list = ab's off turn: the game's own lists take the buttons again */
    setting_on = 1;
    frame(0); /* and back on */
    press(KHDAYS_KEY_DOWN);
    same("played:-1 view:1 cur:0 draw:page page:0 draw:game draw:page cur:1", "the ab flip between the two lists");
}

/* The flash (docs/ai-tasks/title-load-flash.md): the game opens its list in the middle of a frame
 * (its update, after the pad sample) and draws its DS list that very frame -- the black cover must
 * already hide that picture, and the page follows at the next pad sample. A draw:game on a frame whose picture holds the game's list is the flash;
 * the sabotage build (khdays_savelist_frame_done a no-op) is exactly that and must be caught. */
static void test_title_flash(void)
{
    scenario("title flash");
    set_field(states[0], 0, 9, 3); /* file 1: day 3 (a save) */
    fstate[0] = KHDAYS_SLOT_SAVED;
    title_menu();
    draw_each = 1;
    frame(0);            /* the title's own menu: the game draws */
    press(KHDAYS_KEY_A); /* the game opens its list (its fade out): its DS list is drawn THIS frame */
    frame(0);            /* its fade in */
    frame(0);            /* the files */
    draw_each = 0;
    same("played:-1 view:1 draw:game hand:a draw:cover cur:0 draw:page draw:page draw:page",
         "the list's first frame is covered (its rows wait for the pad sample), never the DS list");
}

/* Its mirror: the page holds while the game's own list still draws (its leaving states 7 and 8) and
 * leaves the frame the title's menu draws again -- no frame of the DS list when the page closes,
 * and no page over the menu. */
static void test_title_close(void)
{
    scenario("title close");
    set_field(states[0], 0, 9, 3);
    fstate[0] = KHDAYS_SLOT_SAVED;
    title_open(0);
    draw_each = 1;
    frame(0);            /* the list on its files: the page */
    press(KHDAYS_KEY_B); /* the game leaves (7, 8): its list still drawn while it fades */
    frame(0);            /* the screen closes: the title's menu draws from this frame */
    frame(0);
    draw_each = 0;
    same("played:-1 view:1 cur:0 draw:page hand:b draw:page draw:page draw:game draw:game",
         "the page leaves with the picture that replaces the list");
}

/* The page not ready for N frames (title-load-flash2): the game's own list is in the picture but
 * the port's page cannot draw yet (its pieces still loading) -- the present must show black over
 * it (draw:cover), never the game's list (draw:game). The sabotage build
 * (khdays_savelist_title_load_cover's cover gone) is exactly that flash and must be caught. */
static void test_title_cover(void)
{
    scenario("title cover");
    set_field(states[0], 0, 9, 3);
    fstate[0] = KHDAYS_SLOT_SAVED;
    title_menu();
    draw_each = 1;
    page_ready = 0;        /* the page's pieces not there yet */
    frame(0);              /* the title's own menu: the game draws */
    press(KHDAYS_KEY_A);   /* the game opens its list: its DS list is drawn THIS frame */
    frame(0);              /* still not ready */
    page_ready = 1;        /* the pieces land */
    frame(0);              /* the page draws */
    draw_each = 0;
    same("played:-1 view:1 draw:game hand:a draw:cover cur:0 draw:cover draw:cover draw:page",
         "the game's list is covered in black while the page is not ready, never shown");
}

/* The port's list cannot take the picture yet (the words' pieces not found): the game's own list
 * is in the picture and the view never publishes -- the cover must hold there too
 * (khdays_savelist_title_load_in_picture is asked before khdays_savelist_available). */
static void test_title_cannot(void)
{
    scenario("title cannot");
    set_field(states[0], 0, 9, 3);
    fstate[0] = KHDAYS_SLOT_SAVED;
    title_menu();
    frame(0);              /* the title's own menu */
    mod_file = 0;          /* layouts/save/en/save.txt not found: the port's list cannot take it */
    khdays_savelist_available_forget();
    draw_each = 1;
    press(KHDAYS_KEY_A);   /* the game opens its list */
    frame(0);
    mod_file = 1;          /* the pieces found */
    khdays_savelist_available_forget();
    frame(0);              /* the page draws */
    frame(0);
    draw_each = 0;
    same("played:-1 view:1 draw:game page:0 hand:a draw:cover draw:cover draw:cover cur:0 draw:page draw:page",
         "the cover holds while the port's list cannot take the picture, never the game's list");
}

/* the mods lookup is asked once per language, never per frame (it may list the SD folder) */
static void test_available_once(void)
{
    scenario("available once");
    setting_on = 1;
    mod_file = 1;
    khdays_savelist_available_forget();
    find_calls = 0;
    for (int i = 0; i < 500; ++i) {
        (void)khdays_savelist_available(1);
        (void)khdays_savelist_buttons(0);
        khdays_savelist_frame_done();
    }
    CHECK(find_calls <= 1);
}

int main(void)
{
    khdays_window = (unsigned char *)calloc(1, 0x02500000u);
    static u8 io[0x10000];
    khdays_io_host = io;
    if (khdays_window == NULL) {
        fprintf(stderr, "savelist_test: no memory\n");
        return 1;
    }
    khdays_savelist_set_settings(1, 0); /* [save] files = 99, autosave off */
    test_title_cursor();
    test_title_delete();
    test_title_guest();
    test_title_wrap();
    test_camp_save();
    test_pages();
    test_guard();
    test_flip();
    test_title_flash();
    test_title_close();
    test_title_cover();
    test_title_cannot();
    test_available_once();
    CHECK(vblank_loads == 0); /* a load there waits on the thread it cut into: Load stuck for good */
    if (failures != 0) {
        fprintf(stderr, "savelist_test: %d FAILURES\n", failures);
        return 1;
    }
    printf("savelist_test: PASS (cursor, paging, slot choose, delete, guest, camp save, guard, flip, "
           "title flash, title cover)\n");
    return 0;
}
