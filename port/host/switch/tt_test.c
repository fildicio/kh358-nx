/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* tt_test.h */
#include "tt_test.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#define ROOMS 24
#define FREEZE_MS 45.0  /* a picture up for longer: one and a half of 30 fps's */
#define LOAD_MS 400.0   /* longer: a room's load, not a freeze */
#define SAY_EVERY 30.0  /* seconds of play between two tables */
#define FREEZES_SAID 150u
#define TURNS_SECONDS 90.0
#define TURN 8u

static const char *const causes[TT_CAUSES] = {"GPU wait",      "HUD sequences", "picture upload", "2D submit",
                                              "3D submit",     "picture",       "present",        "GPU settle",
                                              "prepare",       "window other",  "waiting for the game"};
typedef struct Room {
    char name[40];
    double seconds, gpu[3], frozen[TT_CAUSES], worst;
    unsigned pictures, repeats, gpus, freezes[TT_CAUSES], loads;
} Room;
static struct {
    Room room[ROOMS];
    int rooms, now;
    double seen;
    char named[40];
    KhdaysTtFrame last;
    int have;
    double said_at, played;
    unsigned said;
    double draws[2];
    unsigned drawn[2], turn;
} t;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

void khdays_tt_reset(void)
{
    memset(&t, 0, sizeof(t));
}

void khdays_tt_seen(double now)
{
    pthread_mutex_lock(&lock);
    t.seen = now;
    pthread_mutex_unlock(&lock);
}

void khdays_tt_room(const char *name)
{
    const char *slash = strrchr(name, '/');
    pthread_mutex_lock(&lock);
    snprintf(t.named, sizeof(t.named), "%s", slash != NULL ? slash + 1 : name);
    pthread_mutex_unlock(&lock);
}

static int playing(double now)
{
    return t.seen > 0.0 && now - t.seen < 1.0;
}

static Room *room_now(void)
{
    const char *name = t.named[0] != '\0' ? t.named : "(first room)";
    if (t.now < t.rooms && strcmp(t.room[t.now].name, name) == 0) {
        return &t.room[t.now];
    }
    for (int i = 0; i < t.rooms; ++i) {
        if (strcmp(t.room[i].name, name) == 0) {
            t.now = i;
            return &t.room[i];
        }
    }
    t.now = t.rooms < ROOMS ? t.rooms++ : ROOMS - 1;
    snprintf(t.room[t.now].name, sizeof(t.room[t.now].name), "%s", name);
    return &t.room[t.now];
}

static void table(KhdaysTtSay say)
{
    char line[480];
    for (int i = 0; i < t.rooms; ++i) {
        const Room *r = &t.room[i];
        unsigned freezes = 0;
        int at;
        if (r->seconds < 1.0) {
            continue;
        }
        for (int c = 0; c < TT_CAUSES; ++c) {
            freezes += r->freezes[c];
        }
        at = snprintf(line, sizeof(line),
                      "tt_test: %s: %.0f s, %.1f new pictures a second (+%.1f repeats), GPU ms 2D %.1f 3D %.1f picture %.1f, "
                      "%u freezes (worst %.0f ms), %u loads:",
                      r->name, r->seconds, r->pictures / r->seconds, r->repeats / r->seconds,
                      r->gpus ? r->gpu[0] / r->gpus : 0.0, r->gpus ? r->gpu[1] / r->gpus : 0.0,
                      r->gpus ? r->gpu[2] / r->gpus : 0.0, freezes, r->worst, r->loads);
        for (int c = 0; c < TT_CAUSES; ++c) {
            if (r->freezes[c] != 0u && at > 0 && at < (int)sizeof(line)) {
                at += snprintf(line + at, sizeof(line) - (size_t)at, " %s %u (%.0f ms each)", causes[c], r->freezes[c],
                               r->frozen[c] / r->freezes[c]);
            }
        }
        say(line);
    }
    if (t.drawn[0] != 0u && t.drawn[1] != 0u) {
        snprintf(line, sizeof(line), "tt_test: the 3D's draws: new pixel shaders %.2f ms (%u pictures), old ones %.2f ms (%u)",
                 t.draws[1] / t.drawn[1], t.drawn[1], t.draws[0] / t.drawn[0], t.drawn[0]);
        say(line);
    }
}

void khdays_tt_frame(const KhdaysTtFrame *f, KhdaysTtSay say)
{
    pthread_mutex_lock(&lock);
    if (!playing(f->at)) {
        t.have = 0;
        pthread_mutex_unlock(&lock);
        return;
    }
    if (t.have) {
        const KhdaysTtFrame *was = &t.last;
        const double gap = (f->at - was->at) * 1000.0;
        Room *r = room_now();
        if (gap > LOAD_MS) {
            ++r->loads; /* neither its time nor its freeze is play's */
        } else {
            r->seconds += gap / 1000.0;
            t.played += gap / 1000.0;
            if (f->signature != was->signature) {
                ++r->pictures;
            } else {
                ++r->repeats;
            }
            if (gap > FREEZE_MS) {
                /* the time from the last picture's start to this one's is the last one's work, then the wait */
                double held[TT_CAUSES], rest = was->cost;
                int most = 0;
                for (int c = 0; c < TT_PARTS; ++c) {
                    held[c] = was->part[c];
                    rest -= was->part[c];
                }
                held[TT_OTHER] = rest;
                held[TT_GAME] = gap - was->cost;
                for (int c = 1; c < TT_CAUSES; ++c) {
                    most = held[c] > held[most] ? c : most;
                }
                ++r->freezes[most];
                r->frozen[most] += gap;
                r->worst = gap > r->worst ? gap : r->worst;
                if (t.said < FREEZES_SAID) {
                    char line[480];
                    ++t.said;
                    snprintf(line, sizeof(line),
                             "tt_test: freeze %.0f ms after picture %u in %s: %s %.1f ms; its window %.1f (ran %.1f): GPU wait "
                             "%.1f sequences %.1f upload %.1f 2D %.1f 3D %.1f picture %.1f present %.1f settle %.1f prepare %.1f "
                             "other %.1f; then waited for the game %.1f; %u polygons",
                             gap, was->number, r->name, causes[most], held[most], was->cost, was->busy, held[0], held[1], held[2],
                             held[3], held[4], held[5], held[6], held[7], held[8], held[9], held[10], was->polys);
                    say(line);
                }
            }
        }
    }
    t.last = *f;
    t.have = 1;
    if (t.played - t.said_at >= SAY_EVERY) {
        t.said_at = t.played;
        table(say);
    }
    pthread_mutex_unlock(&lock);
}

void khdays_tt_gpu(double d2, double d3, double picture)
{
    pthread_mutex_lock(&lock);
    if (t.have) {
        Room *r = room_now();
        r->gpu[0] += d2;
        r->gpu[1] += d3;
        r->gpu[2] += picture;
        ++r->gpus;
    }
    pthread_mutex_unlock(&lock);
}

int khdays_tt_lean(double now, int lean)
{
    int side = lean;
    pthread_mutex_lock(&lock);
    if (lean && playing(now) && t.played < TURNS_SECONDS) {
        side = (t.turn++ / TURN) % 2u == 0u;
    }
    pthread_mutex_unlock(&lock);
    return side;
}

void khdays_tt_draws(int lean, double ms)
{
    pthread_mutex_lock(&lock);
    if (t.have && t.played < TURNS_SECONDS && ms > 0.0) {
        t.draws[lean != 0] += ms;
        ++t.drawn[lean != 0];
    }
    pthread_mutex_unlock(&lock);
}
