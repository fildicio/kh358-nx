/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The logos before the title passed at a press (runtime/menus/logo_skip.c), over the game's own three states as the
 * decomp has them: a press at every frame of every logo. Built and run by tools/tests/logo_skip_test.sh. */
#include "../runtime/menus/language_menu.h"
#include "../runtime/menus/logo_skip.h"
#include "../runtime/scripts/screens.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c) (++checks, (c) ? 0 : (++fails, fails < 20 ? printf("FAIL line %d: %s\n", __LINE__, #c) : 0))
enum { A = 1, B = 2, START = 8 };

/* --- the game's side --- */
typedef void *(*State)(void);
void *Ov000_LogoFadeState(void);
void *Ov000_LogoFadeState2(void);
void *Ov000_LogoFadeState3(void);
void *Ov000_HandoffState(void) { return NULL; }
static long game_heap[0x70], part[0x40]; /* the scene's heap, its words widened by the script; a picture */
static int brightness[2], sets, handed[8], loads, freed;
void *NNSi_FndGetCurrentRootHeap(void) { return game_heap; }
void Ov000_FadeStateHookNoOp(void) {}
void SetMasterBrightnessMain(int b) { brightness[0] = b; ++sets; }
void SetMasterBrightnessSub(int b) { brightness[1] = b; }
void Gfx_EnqueueTableCmdAtC(int id, void *data, int a, int size) { (void)data; (void)a; (void)size; ++handed[id]; }
void *Archive_LoadFile(unsigned address, int mode) { (void)address; (void)mode; ++loads; return part; }
void GetResourceSubBlock_CHAR2(void *handle, void **out) { *out = handle; }
void DC_FlushRange(void *at, int size) { (void)at; (void)size; }
void GX_LoadBG1Char(void *from, int offset, int size) { (void)from; (void)offset; (void)size; }
void NNSi_FndFreeFromDefaultHeap(void *handle) { (void)handle; ++freed; }

/* --- the port's --- */
static int always, card_language = 1;
int khdays_settings_skip_logos(void) { return always; }
int khdays_settings_game_language(void) { return card_language; }
int khdays_rom_language(int language) { return language; }
const char *khdays_language_layout(void) { return "layout"; }
void khdays_log(const char *format, ...) { (void)format; }

typedef struct Run {
    int frames, lit, jump, notice_frames, notice_after;
} Run;

/* From the first logo to the state after them; `press` the frame START goes down at (-1 never), held `hold` frames. */
static Run play(int press, int hold, unsigned button, int before)
{
    static const State states[4] = {Ov000_LogoFadeState, Ov000_LogoFadeState2, Ov000_LogoFadeState3,
                                    (State)Ov000_HandoffState};
    Run r;
    int logo = 0, last = 16;
    memset(&r, 0, sizeof(r));
    memset(handed, 0, sizeof(handed));
    loads = freed = 0;
    game_heap[0] = 0;
    khdays_logo_skip_frame(0, NULL, (uint16_t)before);
    while (logo < 3 && r.frames < 2000) {
        const unsigned buttons = press >= 0 && r.frames >= press && r.frames < press + hold ? button : 0u;
        void *next;
        khdays_logo_skip_frame(logo + 1, (volatile int32_t *)game_heap, (uint16_t)(before != 0 ? before : (int)buttons));
        khdays_screens_lock();
        if (khdays_screens_notice_text() != NULL) {
            ++r.notice_frames;
            if (press >= 0 && r.frames >= press) ++r.notice_after;
        }
        khdays_screens_unlock();
        next = states[logo]();
        CHECK(brightness[0] == brightness[1] && brightness[0] >= 0 && brightness[0] <= 16);
        if (abs(brightness[0] - last) > r.jump) r.jump = abs(brightness[0] - last);
        last = brightness[0];
        r.lit += brightness[0] < 16;
        if (next != NULL) {
            CHECK(next == (void *)states[logo + 1]);
            CHECK(game_heap[0] == 0); /* the next one starts at its first frame */
            ++logo;
        }
        ++r.frames;
    }
    khdays_logo_skip_frame(0, NULL, 0);
    khdays_screens_lock();
    CHECK(khdays_screens_notice_text() == NULL);
    khdays_screens_unlock();
    CHECK(logo == 3 && brightness[0] == 16);
    CHECK(handed[1] == 3 && handed[5] == 3); /* every logo's picture handed over, once */
    CHECK(loads == 1 && freed == 1);         /* the title's part, once */
    return r;
}

int main(void)
{
    Run whole, r;
    int longest = 0, jump = 0;
    for (int i = 0x54; i < 0x70; ++i) game_heap[i] = (long)part;
    game_heap[2] = 1;
    khdays_screens_init();

    whole = play(-1, 0, 0, 0);
    CHECK(whole.frames == 3 * 92 && whole.jump <= 1); /* untouched: as the game has it */
    CHECK(whole.notice_frames == whole.frames);
    for (int button = 0; button < 2; ++button) {
        for (int hold = 1; hold <= 200; hold += 199) {
            for (int press = 0; press < whole.frames; ++press) {
                r = play(press, hold, button ? A : START, 0);
                CHECK(r.frames <= whole.frames);
                CHECK(r.notice_after == 0);
                if (r.jump > jump) jump = r.jump;
                if (r.frames - press > longest) longest = r.frames - press;
            }
        }
    }
    printf("from a press to the title's part: at most %d frames; the brightness moves by %d at most\n", longest, jump);
    CHECK(longest <= 24 && jump <= 2); /* no flash */

    r = play(10, 1, B, 0); /* another button is no press */
    CHECK(r.frames == whole.frames && r.notice_frames == whole.notice_frames);
    r = play(-1, 0, 0, START); /* held since before the logos: not a press either */
    CHECK(r.frames == whole.frames);
    r = play(5, 1, START, 0); /* and the next time round it works again */
    CHECK(r.frames < 40);
    always = 1;
    r = play(-1, 0, 0, 0);
    CHECK(r.lit == 0 && r.notice_frames == 0 && r.frames <= 8);
    always = 0;
    khdays_logo_skip_frame(2, NULL, START); /* no counter: nothing written */
    khdays_logo_skip_frame(0, NULL, 0);

    /* every language's line, whatever number the settings hold; a screen or the title's prompt hides it */
    for (card_language = -1; card_language <= 7; ++card_language) {
        int32_t counter = 3;
        const char *text;
        khdays_logo_skip_frame(1, &counter, 0);
        khdays_screens_lock();
        text = khdays_screens_notice_text();
        CHECK(text != NULL && strchr(text, '+') != NULL && strcmp(khdays_screens_notice_layout(), "layout") == 0);
        khdays_screens_unlock();
        CHECK(counter == 3);
        khdays_logo_skip_frame(0, NULL, 0);
    }
    khdays_screens_notice("x", "");
    {
        KhdaysScreen page;
        memset(&page, 0, sizeof(page));
        page.kind = KHDAYS_SCREEN_PAGE;
        khdays_screens_show(&page, 7, 7);
        CHECK(khdays_screens_notice_text() == NULL);
        khdays_screens_close(7);
        CHECK(khdays_screens_notice_text() != NULL);
    }
    printf("logo_skip_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
