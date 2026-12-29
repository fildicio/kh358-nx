/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* diag.c's surface without Windows' debug machinery: the crash and stall reports walk the stack
 * through the PDB and vectored exception handling, neither of which the Switch has. Names answer
 * "?", the call stack says only the failing thread, and a fatal report is stderr and the log, as
 * ever. Nothing is guessed at: the reports keep their shape, their content says what the Switch
 * can tell. */
#include "../../runtime/core/runtime.h"
#include "../../runtime/core/window.h"
#include "../../runtime/display/field_wipe.h"
#include "../../runtime/input/input.h"
#include "../../runtime/menus/camp.h"
#include "../../runtime/menus/charselect.h"
#include "../../runtime/menus/cinelist.h"
#include "../../runtime/menus/daycard.h"
#include "../../runtime/menus/shop.h"
#include "../../runtime/net/roomlist.h"
#include "../../runtime/movies/scene_trace.h"
#include "../../ui/situation.h"
#include "switch_sys.h"

#include <stdint.h>
#include <stdio.h>

void log_present(const char *format, ...);

void khdays_diag_init(void)
{
}

unsigned long long khdays_diag_symbol(const char *name)
{
    (void)name;
    return 0;
}

const char *khdays_diag_function_at(const void *address)
{
    (void)address;
    return "?";
}

void khdays_diag_stack(void)
{
    fprintf(stderr, "khdays-native: (the Switch build reports no call stack)\n");
    fflush(stderr);
}

void khdays_diag_callers(char *out, int size, int skip)
{
    (void)skip;
    if (size > 0) {
        snprintf(out, (size_t)size, "?");
    }
}

/* The two scene-tracing hooks that live in diag.c on the PC (scene_trace.c names them): the
 * Switch's reports have no script tracer, so each step is not recorded (only the scenes' step) -- but a step onto a
 * command of zeroes (opcode 0, length 0: Game_RunActionScript loops on it for good, 24 Nov: the
 * field's start) is said once per place, with the script's bounds Script_Start recorded. */
void khdays_trace_script(void *st, void *entry)
{
    static uint32_t told[8];
    const uint8_t *s = (const uint8_t *)st;
    const uint32_t cmd = *(const uint32_t *)((const uint8_t *)entry + 0x10);
    const uint32_t word = cmd != 0u ? *(const uint32_t *)KHDAYS_W(cmd) : 1u;

    /* as diag.c's: the port's scene skips (an HD video's end, the scene map's) are handed to the game
     * here, at its script's step -- without it a scene replaced by a video never ends (8 Dec: EV_S#4,
     * black after hd004) */
    khdays_scene_step(st);
    if (word != 0u || !khdays_switch_sys_diagnostics()) {
        return;
    }
    for (int i = 0; i < 8; ++i) {
        if (told[i] == cmd) {
            return;
        }
        if (told[i] == 0u) {
            told[i] = cmd;
            log_present("script: a command of zeroes at %08x (state %08x, depth %u, script %08x-%08x, %d bytes "
                        "loaded, staging %08x %08x)",
                        (unsigned)cmd, (unsigned)KHDAYS_REF(st), *(const uint32_t *)(s + 0x124),
                        *(const uint32_t *)(s + 0xc), *(const uint32_t *)(s + 0x18), *(const int *)s,
                        *(const uint32_t *)(s + 0x594), *(const uint32_t *)(s + 0x598));
            return;
        }
    }
}

/* Where a field's script comes from (Ov002_StreamFormattedLine): the name looked up in the
 * scripts' archive and the member it found, then the staging buffer's load and its first words. */
extern int (*khdays_route_MsgArchive_FindEntryByName)(KhdaysRef archive, KhdaysRef name);
extern int (*khdays_route_Stream_DecodeIntoStagingBuffer)(KhdaysRef o, int handle, int c, int d);
static int (*find_entry_before)(KhdaysRef archive, KhdaysRef name);
static int (*decode_before)(KhdaysRef o, int handle, int c, int d);
static unsigned loads_told;

static int find_entry_told(KhdaysRef archive, KhdaysRef name)
{
    const int found = find_entry_before(archive, name);

    if (loads_told < 64u) {
        ++loads_told;
        log_present("script: archive %08x, '%.24s' -> %d", (unsigned)archive,
                    name != 0u ? (const char *)KHDAYS_W(name) : "(null)", found);
    }
    return found;
}

static int decode_told(KhdaysRef o, int handle, int c, int d)
{
    const int ok = decode_before(o, handle, c, d);

    if (loads_told < 64u) {
        const uint8_t *s = (const uint8_t *)KHDAYS_W(o);
        ++loads_told;
        log_present("script: staged %08x from handle %08x: %d, %d bytes, %08x %08x %08x", (unsigned)o,
                    (unsigned)handle, ok, *(const int *)s, *(const uint32_t *)(s + 0x594),
                    *(const uint32_t *)(s + 0x598), *(const uint32_t *)(s + 0x59c));
    }
    return ok;
}

void khdays_switch_trace_loads(void)
{
    find_entry_before = khdays_route_MsgArchive_FindEntryByName;
    khdays_route_MsgArchive_FindEntryByName = find_entry_told;
    decode_before = khdays_route_Stream_DecodeIntoStagingBuffer;
    khdays_route_Stream_DecodeIntoStagingBuffer = decode_told;
}

/* Obj_UpdateAll's check of each update an object runs (diag.c's, without its naming and its exit): the
 * screens' decision (ui/situation_take.c) and the menus watch which ran. Without it the load menu was
 * taken for the title, the camp's menus for nothing. */
void khdays_check_update(int fn, int next)
{
    const uintptr_t native = (uintptr_t)khdays_function_lookup((KhdaysRef)fn);
    (void)next;
    khdays_input_update_ran((khdays_uptr)native);
    khdays_cinelist_update_ran(native);
    khdays_daycard_update_ran(native);
    khdays_roomlist_update_ran(native);
    khdays_charselect_update_ran(native);
    khdays_camp_update_ran(native);
    khdays_shop_update_ran(native);
    khdays_field_wipe_update_ran(native);
    khdays_situation_update_ran(native);
    {
        extern void khdays_update_ended(uintptr_t fn); /* events.c: a late frame names its longest updates */
        khdays_update_ended(native);
    }
}
