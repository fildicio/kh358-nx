/* The situation's names (situation.h). Plain C: the host test builds it too. */
#include "situation.h"

#include <string.h>

static const char *const scene_names[KHDAYS_SITUATIONS] = {
    "intro",    "title",          "load-menu", "save-menu", "settings",      "day-counter",    "movie",
    "field",    "camp-menu",      "pause",     "tutorial",  "field-3d-both", "mission-review", "shop",
    "thoughts", "world-selector", "game-over", "the-end",   "unknown",
};

static const char *const state_names[KHDAYS_STATES] = {
    "hud",      "dialog",  "challenge",   "info-upper",        "info-lower",
    "lower-3d", "party-4", "info-new",    "mission-panel",     "title-lit",
    "event",    "holo",    "lower-shown", "mission-panel-mod", "information-mod",
    "mem-onescreen",
};

const char *khdays_situation_name(int scene)
{
    return scene >= 0 && scene < KHDAYS_SITUATIONS ? scene_names[scene] : "?";
}

const char *khdays_situation_state_name(int state)
{
    return state >= 0 && state < KHDAYS_STATES ? state_names[state] : "?";
}

static int named(const char *const *names, int count, const char *name, int length)
{
    for (int i = 0; i < count; ++i) {
        if ((int)strlen(names[i]) == length && strncmp(names[i], name, (size_t)length) == 0) {
            return i;
        }
    }
    return -1;
}

int khdays_situation_named(const char *name, int length)
{
    return named(scene_names, KHDAYS_SITUATIONS, name, length);
}

int khdays_situation_state_named(const char *name, int length)
{
    return named(state_names, KHDAYS_STATES, name, length);
}

uint32_t khdays_situation_recent(uint32_t *history, int happened)
{
    uint32_t count = 0;
    *history = ((*history << 1) | (happened ? 1u : 0u)) & 0xffu;
    for (uint32_t bits = *history; bits != 0; bits &= bits - 1u) {
        ++count;
    }
    return count;
}

/* MEMONESC (settings.ini's mem_onescreen): the story's memories with the secondary screen dropped.
 * Only the field-3d-both situation engages it -- the same state-based dual-3D capture/swap signature
 * that decides the situation, never a scene id -- so no other scene's picture can change. Engaging
 * clears "lower-shown": the compositions' lower-screen sections (the halves' right half, the event's
 * centred card) stop matching and the field-3d-both base -- screens upper at the gameplay layout --
 * is what shows. */
int khdays_situation_mem_onescreen(KhdaysSituation *s, int lever_on)
{
#ifdef MEM_ONESCREEN_SABOTAGE
    const int engage = lever_on; /* the failing sabotage: engages whatever the situation shows */
#else
    const int engage = lever_on && s->scene == KHDAYS_SIT_FIELD_3D_BOTH;
#endif
    if (engage) {
        s->states |= 1u << KHDAYS_ST_MEM_ONESCREEN;
#ifndef MEM_ONESCREEN_SABOTAGE_SHOWN
        s->states &= ~(1u << KHDAYS_ST_LOWER_SHOWN); /* the lower screen's sections stop matching */
#endif
    } else {
        s->states &= ~(1u << KHDAYS_ST_MEM_ONESCREEN);
    }
    return engage;
}
