/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* mem_onescreen's host test (MEMONESC): the story's memories (the 3D on both screens, the DS's
 * capture/swap of the two fights) with the secondary screen dropped. tools/tests/mem_onescreen_test.sh
 * builds this with port/ui/situation.c, situation_decide.c and composition.c, then the sabotages that
 * must FAIL. What it pins:
 *
 *  (1) the detection: the sequence's state -- engine A changing screens twice in the last 8 VBlanks
 *      (situation_decide.c's engine_swaps, the capture/swap signature) in the game's field -- decides
 *      field-3d-both. A state-based signature, never a scene id: the same field with the engines
 *      staying put is NOT the sequence.
 *  (2) the engage: khdays_situation_mem_onescreen engages only there (any other two-screen scene must
 *      NOT engage), sets mem-onescreen and clears lower-shown (the compositions' lower-screen sections
 *      stop matching), and putting the lever back clears the state.
 *  (3) the picture: khdays_composition_for with the lever on gives the gameplay layout -- screens
 *      upper, the 3D drawn (the upper screen's view: Roxas's) -- and NO shape reads the lower screen
 *      (the halves' right half and the INFORMATION banner are gone: engines_read then wants engine A
 *      alone, so engine B's 2D compose is skipped with it). With the lever off -- the default -- the
 *      picture is unchanged: the battle keeps the halves, its lower screen in the picture.
 *  (4) the wiring greps (the .sh): the setting appended after fsr_mask everywhere, the engage/
 *      disengage log line, the compositions file's mem-onescreen sections.
 */
#include "ui/composition.h"
#include "ui/situation.h"
#include "runtime/menus/camp.h"

#include <SDL3/SDL.h> /* the test's stub header (tools/tests/mem_onescreen_test.sh writes it) */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The test's stubs (port/tests/onescreen_test.c's set): the compositions file's reads and the log,
 * no pictures decoded, no thread. */
int khdays_mods_find(const char *relative, char *path, int size)
{
    (void)relative;
    snprintf(path, (size_t)size, "%s", KHDAYS_PORT_COMPOSITIONS_FILE);
    return 1;
}
int khdays_mod_installed(int mod)
{
    (void)mod;
    return 1;
}
int khdays_mod_named(const char *name)
{
    (void)name;
    return 0; /* the menu-overhaul mod known: the sections naming it parse as in the real build */
}
long khdays_host_read_file(const char *path, void *data, size_t room)
{
    FILE *f = fopen(path, "rb");
    long got;
    if (f == NULL) {
        return -1;
    }
    got = (long)fread(data, 1, room, f);
    fclose(f);
    return got;
}
void khdays_log(const char *format, ...)
{
    (void)format;
}
uint8_t *khdays_png_read(const char *path, int *width, int *height, const char **error)
{
    (void)path;
    *width = *height = 0;
    *error = "the test decodes no pictures";
    return NULL;
}
void khdays_png_free(uint8_t *pixels)
{
    (void)pixels;
}
int khdays_camp_screen(int *story)
{
    *story = 0;
    return KHDAYS_CAMP_NONE;
}
/* SDL's thread pair (composition.c's backdrop read-ahead): run at once, no thread. */
static SDL_Thread stub_thread;
SDL_Thread *SDL_CreateThread(SDL_ThreadFunction fn, const char *name, void *data)
{
    (void)name;
    fn(data);
    return &stub_thread;
}
void SDL_WaitThread(SDL_Thread *thread, int *status)
{
    (void)thread;
    (void)status;
}

static int failed;
#define CHECK(ok, what)                                                                                                \
    do {                                                                                                               \
        if (!(ok)) {                                                                                                   \
            fprintf(stderr, "mem_onescreen_test: FAIL: %s\n", what);                                                   \
            failed = 1;                                                                                                \
        }                                                                                                              \
    } while (0)

static uint32_t no_pixel(void *ctx, int screen, int x, int y)
{
    (void)ctx;
    (void)screen;
    (void)x;
    (void)y;
    return 0u;
}

/* The sequence's inputs: the game's field, engine A changing screens (the capture/swap), nothing
 * else open (no pause, no tutorial, no event dialog). */
static KhdaysSituationInputs field_inputs(uint32_t engine_swaps)
{
    KhdaysSituationInputs in;
    memset(&in, 0, sizeof(in));
    in.taken = 1u;
    in.scene = 2; /* SCENE_FIELD (situation_decide.c's) */
    in.engine_swaps = engine_swaps;
    in.mission_start = -1;
    in.event_status = -1;
    in.camp_screen = KHDAYS_CAMP_NONE;
    return in;
}

static int decided_scene(const KhdaysSituationInputs *in)
{
    KhdaysSituationFrame f;
    KhdaysSituation s;
    memset(&f, 0, sizeof(f));
    memset(&s, 0, sizeof(s));
    f.in = in;
    f.pixel = no_pixel;
    khdays_situation_decide(&f, &s);
    return s.scene;
}

/* The composition's verdict: whether any shape reads the lower screen (KOF_LOWER, engines_read's
 * engine B) and whether the 3D is drawn. */
static void picture_of(uint32_t states, int *screens, int *reads_lower, int *hide3d, int *shapes)
{
    KhdaysSituation s;
    KhdaysComposition c;
    memset(&s, 0, sizeof(s));
    s.scene = KHDAYS_SIT_FIELD_3D_BOTH;
    s.states = states;
    memset(&c, 0, sizeof(c));
    khdays_composition_for(&s, 256, &c);
    *screens = c.screens;
    *hide3d = c.hide3d_all;
    *shapes = c.shape_count;
    *reads_lower = 0;
    for (int i = 0; i < c.shape_count; ++i) {
        if ((c.shapes[i].words[KO_FLAGS] & KOF_LOWER) != 0u) {
            *reads_lower = 1;
        }
    }
}

int main(void)
{
    enum { LEVER_OFF = 0, LEVER_ON = 1 };
    KhdaysSituationInputs in;
    KhdaysSituation s;
    int screens, reads_lower, hide3d, shapes;

    khdays_composition_load();

    /* (veilfix) a story cutscene with the story camp's overlay still loaded (stale screen 0): the field's
     * event runs, so it is not the camp menu (Xaldin's Darkside shots were covered by a black veil) */
    in = field_inputs(0u);
    in.camp_screen = 0;
    in.camp_story = 1;
    in.event_runs = 0u;
    in.camp_running = 1;
    CHECK(decided_scene(&in) == KHDAYS_SIT_CAMP_MENU, "the story camp's menu (its update running) stays the camp menu");
    in.camp_screen = 4;
    CHECK(decided_scene(&in) == KHDAYS_SIT_SAVE_MENU, "the story's save screen stays the save menu");
    in.camp_screen = 0;
    /* run90 (hardware): the Darkside shot -- the camp's overlay left loaded (screen 0), its update NOT
     * running, and no Ov023_SceneRun either: not the camp menu */
    in.camp_running = 0;
    CHECK(decided_scene(&in) != KHDAYS_SIT_CAMP_MENU, "a camp overlay left loaded (not running) must not be the camp menu");
    in.event_runs = 0x7u;
    in.event_status = 1;
    CHECK(decided_scene(&in) != KHDAYS_SIT_CAMP_MENU, "a running story cutscene must not be the camp menu");
    in.scene = 19; /* SCENE_CAMP: always the camp, whatever else runs */
    CHECK(decided_scene(&in) == KHDAYS_SIT_CAMP_MENU, "the camp's own scene stays the camp menu");
    in.camp_story = 0;
    in.camp_screen = 1;
    CHECK(decided_scene(&in) == KHDAYS_SIT_WORLD_SELECTOR, "Mission Mode's Holo-Missions stays the selector");

    /* (1) detection on: the sequence's state is the 3D on both screens. One swap alone is not it (a
     * fresh state must not flip the layout); once the sequence is on, one swap keeps it (the game
     * skips a swap now and then when its frame runs late) */
    in = field_inputs(1u);
    CHECK(decided_scene(&in) != KHDAYS_SIT_FIELD_3D_BOTH, "a single engine swap must not decide field-3d-both");
    in = field_inputs(3u);
    CHECK(decided_scene(&in) == KHDAYS_SIT_FIELD_3D_BOTH, "the capture/swap state must decide field-3d-both");
    in = field_inputs(1u);
    CHECK(decided_scene(&in) == KHDAYS_SIT_FIELD_3D_BOTH, "one swap must keep the sequence on (the game skips one)");

    /* (2) detection off for another two-screen scene -- the ordinary field (both screens show their
     * content, engine A stays on its screen) and the pause's two screens: the lever must not engage */
    in = field_inputs(0u);
    CHECK(decided_scene(&in) == KHDAYS_SIT_FIELD, "the ordinary field must stay the field");
    memset(&s, 0, sizeof(s));
    s.scene = decided_scene(&in);
    s.states = (1u << KHDAYS_ST_HUD) | (1u << KHDAYS_ST_LOWER_SHOWN);
    CHECK(khdays_situation_mem_onescreen(&s, LEVER_ON) == 0, "the ordinary field must not engage");
    CHECK((s.states & (1u << KHDAYS_ST_MEM_ONESCREEN)) == 0u, "the ordinary field must not set mem-onescreen");
    CHECK((s.states & (1u << KHDAYS_ST_LOWER_SHOWN)) != 0u, "the ordinary field must keep lower-shown");
    in = field_inputs(0u);
    in.pause_mode = 1;
    memset(&s, 0, sizeof(s));
    s.scene = decided_scene(&in);
    CHECK(s.scene == KHDAYS_SIT_PAUSE, "the pause must decide pause");
    CHECK(khdays_situation_mem_onescreen(&s, LEVER_ON) == 0, "the pause must not engage");

    /* (3) the engage on the sequence: mem-onescreen set, lower-shown cleared; putting the lever back
     * disengages and clears the state */
    memset(&s, 0, sizeof(s));
    s.scene = KHDAYS_SIT_FIELD_3D_BOTH;
    s.states = (1u << KHDAYS_ST_HUD) | (1u << KHDAYS_ST_LOWER_SHOWN);
    CHECK(khdays_situation_mem_onescreen(&s, LEVER_ON) == 1, "the sequence must engage");
    CHECK((s.states & (1u << KHDAYS_ST_MEM_ONESCREEN)) != 0u, "the sequence must set mem-onescreen");
    CHECK((s.states & (1u << KHDAYS_ST_LOWER_SHOWN)) == 0u, "the engage must clear lower-shown");
    CHECK(khdays_situation_mem_onescreen(&s, LEVER_OFF) == 0, "the lever off must disengage");
    CHECK((s.states & (1u << KHDAYS_ST_MEM_ONESCREEN)) == 0u, "the disengage must clear mem-onescreen");

    /* (4) the picture on the battle (hud): the lever on -- screens upper at the gameplay layout, the
     * 3D in it, and nothing of the lower screen (its halves and INFORMATION banner gone) */
    memset(&s, 0, sizeof(s));
    s.scene = KHDAYS_SIT_FIELD_3D_BOTH;
    s.states = (1u << KHDAYS_ST_HUD) | (1u << KHDAYS_ST_LOWER_SHOWN) | (1u << KHDAYS_ST_INFO_NEW);
    khdays_situation_mem_onescreen(&s, LEVER_ON);
    picture_of(s.states, &screens, &reads_lower, &hide3d, &shapes);
    CHECK(screens == KHDAYS_SCREENS_UPPER, "the engaged picture must be the upper screen's");
    CHECK(hide3d == 0, "the engaged picture must draw the 3D (the main view)");
    CHECK(reads_lower == 0, "the engaged picture must read no lower screen (engine B skipped)");
    CHECK(shapes >= 5, "the engaged picture must keep the gameplay HUD's shapes");
    /* the same battle with the dialog's memory card only (no hud): the dialog is the upper screen's
     * own and stays, the lower screen's card does not come back */
    memset(&s, 0, sizeof(s));
    s.scene = KHDAYS_SIT_FIELD_3D_BOTH;
    s.states = (1u << KHDAYS_ST_DIALOG) | (1u << KHDAYS_ST_LOWER_SHOWN);
    khdays_situation_mem_onescreen(&s, LEVER_ON);
    picture_of(s.states, &screens, &reads_lower, &hide3d, &shapes);
    CHECK(screens == KHDAYS_SCREENS_UPPER, "the engaged event must be the upper screen's");
    CHECK(reads_lower == 0, "the engaged event must read no lower screen");
    CHECK(shapes >= 1, "the engaged event must keep the dialog shape");

    /* (5) the default with the lever off: unchanged -- the battle keeps the halves, the lower screen
     * in the picture */
    memset(&s, 0, sizeof(s));
    s.scene = KHDAYS_SIT_FIELD_3D_BOTH;
    s.states = (1u << KHDAYS_ST_HUD) | (1u << KHDAYS_ST_LOWER_SHOWN) | (1u << KHDAYS_ST_INFO_NEW);
    khdays_situation_mem_onescreen(&s, LEVER_OFF);
    picture_of(s.states, &screens, &reads_lower, &hide3d, &shapes);
    CHECK((s.states & (1u << KHDAYS_ST_LOWER_SHOWN)) != 0u, "the lever off must keep lower-shown");
    CHECK(reads_lower == 1, "the lever off must keep the lower screen's halves in the picture");

    if (failed) {
        return 1;
    }
    printf("mem_onescreen_test: PASS\n");
    return 0;
}
