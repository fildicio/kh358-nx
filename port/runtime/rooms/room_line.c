/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* A room entered while a message is still on the screen (room_line.h). */
#include "room_line.h"

#include "../core/events.h"
#include "../core/session_log.h"
#include "../core/window.h"

#define SCENE_HOLD (*(const volatile unsigned char *)KHDAYS_W(0x0204be04u))
#define BOOT_MODE (*(const volatile unsigned char *)KHDAYS_W(0x0204c240u)) /* bit 2: a multiplayer session */
#define FIELD_ROOT (*(const volatile unsigned *)KHDAYS_W(0x0207fa00u))     /* the field's root context */

extern int Ov002_PostCrawlScoreLine(int index);
extern int Ov002_Hud_IsPanelOpen(void);
extern int Ov002_GetPanelField018c(void); /* 0 while the panel is in its states 9 to 11 (closing), else 1 */
extern int Ov002_ElementList_IsEmpty(void);
extern int Ov002_GetRootField8b68Alt(void);
extern int SoundMgr_IsBgmFadingOut(void);
extern int SoundMgr_IsState1(void);
extern int Ov022_GetEntryField66(int index);
extern int QueryActiveStateOrDelegate(void);

#ifdef KHDAYS_SWITCH
extern int khdays_switch_room_line(void); /* profile_switch.c: settings.ini room_line */
#else
static int khdays_switch_room_line(void)
{
    return 1;
}
#endif

static int kept = -1;      /* the room whose line is still to be posted, -1 none */
static unsigned kept_root;      /* the root context it belongs to: another field's is not its place */
static unsigned waiting;   /* the wait's first VBlank, 0 none */
static unsigned waited_at; /* its last: a gap is another room's wait */
static unsigned scene_n, music_n, element_n, session_n, panel_n;

void khdays_room_line_wait(unsigned flags)
{
    const unsigned now = khdays_events_vblank_count();
    if (waiting == 0u || now - waited_at > 30u) {
        waiting = now != 0u ? now : 1u;
        scene_n = music_n = element_n = session_n = panel_n = 0u;
        kept = -1; /* the room left before its line could be posted */
    }
    waited_at = now;
    /* the first of the state's waits that holds, in its order */
    if ((flags & 8u) != 0u || SCENE_HOLD != 0) {
        ++scene_n;
    } else if (SoundMgr_IsBgmFadingOut() != 0 || SoundMgr_IsState1() != 0) {
        ++music_n;
    } else if (Ov002_ElementList_IsEmpty() == 0) {
        ++element_n;
    } else if (Ov002_GetRootField8b68Alt() != 0 && (flags & 0x200u) == 0u) {
        ++session_n;
    }
}

int khdays_room_line_music(void)
{
    if (SoundMgr_IsState1() != 0) {
        return 1; /* the new music loading: a step or two, the game's own wait */
    }
    /* in a multiplayer session every console opens its room in step */
    return SoundMgr_IsBgmFadingOut() != 0 && (!khdays_switch_room_line() || (BOOT_MODE & 4) != 0);
}

int khdays_room_line_post(int index)
{
    int posted = Ov002_PostCrawlScoreLine(index);
    if (posted == 0) {
        /* in a multiplayer session every console opens its room in step: the game's own wait */
        if (!khdays_switch_room_line() || (BOOT_MODE & 4) != 0) {
            ++panel_n;
            return 0;
        }
        kept = index;
        kept_root = FIELD_ROOT;
        khdays_log("room line: the room opens under a message still up; its own line follows it");
        posted = 1;
    }
    if (waiting != 0u) {
        const unsigned took = khdays_events_vblank_count() - waiting;
        if (took > 60u) {
            khdays_log("room line: the room waited %.1f s to open: a scene %u, the music %u, elements %u, the session %u, "
                       "a message %u (steps)",
                       took / 60.0, scene_n, music_n, element_n, session_n, panel_n);
        }
        waiting = 0u;
    }
    return posted;
}

void khdays_room_line_tick(unsigned flags)
{
    if (kept < 0) {
        return;
    }
    if (kept_root != FIELD_ROOT || Ov022_GetEntryField66(QueryActiveStateOrDelegate()) != kept) {
        kept = -1; /* the room left: its line with it */
        return;
    }
    if ((flags & (0x8u | 0x20u | 0x80u)) != 0u || Ov002_Hud_IsPanelOpen() != 0 || Ov002_GetPanelField018c() == 0) {
        return;
    }
    if (Ov002_PostCrawlScoreLine(kept) != 0) {
        khdays_log("room line: the kept line posted");
        kept = -1;
    }
}
