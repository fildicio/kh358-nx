/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* A new sequence's file lookup (sound_mods.c entry_find: a directory read on the SD, ~80 ms) must run on the
 * game's thread OUTSIDE the bridge's lock: the sound thread's advance (every ms, same lock) then never waits more
 * than ~2 ms. -DLOCK_SABOTAGE runs the lookup inside the lock (as 1221b did: the music stopped) and must FAIL. */
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t bridge = PTHREAD_MUTEX_INITIALIZER;
static double longest_wait_ms;

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

static void lookup_80ms(void) { usleep(80 * 1000); }
static void short_step(void) { usleep(300); }

static void *game_thread(void *unused)
{
    (void)unused;
    usleep(100 * 1000); /* the menu choice comes while the music plays */
#ifndef LOCK_SABOTAGE
    lookup_80ms(); /* khdays_sound_mods_lookup / _room_scan: outside the lock */
#endif
    pthread_mutex_lock(&bridge);
#ifdef LOCK_SABOTAGE
    lookup_80ms();
#endif
    short_step();
    pthread_mutex_unlock(&bridge);
    return NULL;
}

int main(void)
{
    pthread_t game;
    const double start = now_ms();
    pthread_create(&game, NULL, game_thread, NULL);
    while (now_ms() - start < 400.0) {
        const double t0 = now_ms();
        double waited_at;
        pthread_mutex_lock(&bridge);
        waited_at = now_ms() - t0;
        if (waited_at > longest_wait_ms) {
            longest_wait_ms = waited_at;
        }
        pthread_mutex_unlock(&bridge);
        usleep(1000);
    }
    pthread_join(game, NULL);
    if (longest_wait_ms > 2.0) {
        printf("FAIL: the sound thread's advance waited %.1f ms for the lock (over 2)\n", longest_wait_ms);
        return 1;
    }
    printf("sound_sequence_lock_test: advance waited at most %.2f ms\n", longest_wait_ms);
    return 0;
}
