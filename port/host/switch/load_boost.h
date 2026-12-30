/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* load_boost: when Nintendo's own CPU boost (appletSetCpuBoostMode FastLoad: CPU 1785 MHz, the GPU down to
 * 76.8 MHz) is on -- only while the game's thread is held up by a load the frame waits for, never in play.
 * Pure C, no <switch.h>: switch_sys.c drives the console from it; tools/tests/load_boost_test.c proves it.
 *
 * Two signals ask for it:
 *  - a blocking load scope on the game's thread (models.cpp's room_wait: the game's time held while a room
 *    is built), once it has lasted KHDAYS_LOAD_BOOST_SCOPE_MS (a room ready at once never boosts);
 *  - the game's thread busy KHDAYS_LOAD_BOOST_STALL_MS without a wait (no frame made meanwhile: a scene's
 *    or a model's load). Play's longest hitches are ~130 ms, so play never reaches it.
 * Workers building ahead (room_preload, room_early) ask nothing: the game's thread keeps waiting each frame.
 * Boosted KHDAYS_LOAD_BOOST_LIMIT_MS straight, it goes back to normal and stays there until the load ends. */
#ifndef KHDAYS_LOAD_BOOST_H
#define KHDAYS_LOAD_BOOST_H

#include <stdint.h>

#define KHDAYS_LOAD_BOOST_SCOPE_MS 16u
#define KHDAYS_LOAD_BOOST_STALL_MS 200.0
#define KHDAYS_LOAD_BOOST_LIMIT_MS 5000u
#define KHDAYS_LOAD_BOOST_CLOCK_MS 100u    /* the GPU taken as still slow this long after a boost */
#define KHDAYS_LOAD_BOOST_LOG_ALL 40u      /* the first boosts each said; later only the long ones */
#define KHDAYS_LOAD_BOOST_LOG_LONG_MS 500u
#define KHDAYS_LOAD_BOOST_SUMMARY 10u      /* a summary line every this many boosts */

enum {
    KHDAYS_LOAD_BOOST_KEEP = 0, /* nothing to change */
    KHDAYS_LOAD_BOOST_ON,       /* boost now */
    KHDAYS_LOAD_BOOST_OFF,      /* back to normal: the load ended */
    KHDAYS_LOAD_BOOST_TIMEOUT,  /* back to normal: boosted too long */
};

typedef struct {
    int enabled;              /* settings.ini load_boost on and fast_clocks off */
    int depth;                /* blocking load scopes open */
    uint64_t scope_since;     /* ms: when the outermost scope opened */
    const char *scope_reason; /* the outermost scope's name */
    int boosted;
    uint64_t boosted_at;      /* ms */
    const char *reason;       /* why the boost is on ("room_wait", "game_stall") */
    int latched;              /* the timeout fired: no boost until no signal asks */
    unsigned count;           /* boosts ended */
    uint64_t total_ms;        /* their time, summed */
    uint64_t last_ms;         /* the last ended boost's time */
} KhdaysLoadBoost;

void khdays_load_boost_init(KhdaysLoadBoost *b, int enabled);
void khdays_load_boost_enter(KhdaysLoadBoost *b, uint64_t now_ms, const char *reason);
void khdays_load_boost_leave(KhdaysLoadBoost *b);
/* The decision at `now_ms`, the game's thread `game_busy_ms` without a wait (0 while it waits). */
int khdays_load_boost_step(KhdaysLoadBoost *b, uint64_t now_ms, double game_busy_ms);
/* Whether the GPU's clock was down for a boost at any moment since `since_ms` (boosted now, or until then or less than
 * KHDAYS_LOAD_BOOST_CLOCK_MS before): a GPU time measured from then on says nothing about the scene. */
int khdays_load_boost_since(const KhdaysLoadBoost *b, uint64_t since_ms);
/* Whether to say the boost that just turned on (before) or ended (after, its time `ms`). */
int khdays_load_boost_say_on(const KhdaysLoadBoost *b);
int khdays_load_boost_say_off(const KhdaysLoadBoost *b, uint64_t ms);
int khdays_load_boost_say_summary(const KhdaysLoadBoost *b);

#endif
