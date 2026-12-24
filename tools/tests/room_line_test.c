/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* room_line.c with the game's functions stood in for: a room under a message opens at once and its line follows once. */
#include <stdio.h>

static unsigned vblank, root = 0x1000;
static int panel, multi, room, posts, posted_room = -1, setting = 1;
static unsigned char memory[0x100000];
#define KHDAYS_ROOM_LINE_TEST
static void khdays_log(const char *f, ...) { (void)f; }
static unsigned khdays_events_vblank_count(void) { return vblank; }
int khdays_switch_room_line(void) { return setting; }
int Ov002_Hud_IsPanelOpen(void) { return panel >= 1 && panel <= 8; }
int Ov002_GetPanelField018c(void) { return !(panel >= 9 && panel <= 11); }
int Ov002_PostCrawlScoreLine(int i) { if (Ov002_Hud_IsPanelOpen()) return 0; ++posts; posted_room = i; return 1; }
int Ov002_ElementList_IsEmpty(void) { return 1; }
int Ov002_GetRootField8b68Alt(void) { return 0; }
static int fading, loading;
int SoundMgr_IsBgmFadingOut(void) { return fading; }
int SoundMgr_IsState1(void) { return loading; }
int Ov022_GetEntryField66(int i) { return i; }
int QueryActiveStateOrDelegate(void) { return room; }
#define KHDAYS_W(a) ((void *)((a) == 0x0207fa00u ? (void *)&root : (a) == 0x0204c240u ? (void *)&memory[1] : (void *)&memory[0]))
#include "cut.c"

static int bad;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "line %d: %s\n", __LINE__, #c); bad = 1; } } while (0)

static int enter(int to, int frames) /* the wait's frames until the room opens; -1: still closed */
{
    int i;
    room = to; vblank += 100;
    for (i = 0; i < frames; ++i) { vblank += 2; khdays_room_line_wait(0); if (khdays_room_line_post(room)) return i; }
    return -1;
}
static void play(int frames) { while (frames--) { vblank += 2; khdays_room_line_tick(0); } }

int main(void)
{
    CHECK(enter(1, 10) == 0 && posts == 1); /* no message: as the game */
    play(50); CHECK(posts == 1);
    panel = 3; CHECK(enter(2, 10) == 0); CHECK(posts == 1); /* a message: open at once, nothing posted yet */
    play(50); CHECK(posts == 1);
    panel = 10; play(50); CHECK(posts == 1); /* closing */
    panel = 0; khdays_room_line_tick(8); CHECK(posts == 1); /* in a scene */
    play(50); CHECK(posts == 2 && posted_room == 2); /* once */
    panel = 3; CHECK(enter(3, 10) == 0); panel = 0; CHECK(enter(4, 10) == 0); play(50); CHECK(posts == 3 && posted_room == 4); /* left before */
    panel = 3; CHECK(enter(5, 10) == 0); root = 0x2000; panel = 0; play(50); CHECK(posts == 3); /* another field */
    panel = 3; memory[1] = 4; CHECK(enter(6, 10) == -1); memory[1] = 0; /* multiplayer: the game's own wait */
    setting = 0; CHECK(enter(7, 10) == -1); setting = 1;
    (void)multi;
    /* the music: a fade holds no room, a load does; multiplayer and the setting off keep the game's wait */
    CHECK(khdays_room_line_music() == 0);
    fading = 1; CHECK(khdays_room_line_music() == 0);
    setting = 0; CHECK(khdays_room_line_music() == 1); setting = 1;
    memory[1] = 4; CHECK(khdays_room_line_music() == 1); memory[1] = 0;
    fading = 0; loading = 1; CHECK(khdays_room_line_music() == 1); loading = 0;
    if (!bad) printf("room_line_test: PASS\n");
    return bad;
}
