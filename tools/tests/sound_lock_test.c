/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The bridge's lock discipline (runtime/sound/sound_bridge.c, sound_mods.c): the game's thread does the slow scan of
 * the mods' files BEFORE taking the bridge's lock, and holds the lock only for a short step; the sound thread's
 * advance (every ms, under the same lock) must then never wait behind a scan. A fake 400 ms scan runs; the lock's
 * longest hold must stay under ~5 ms and the sound thread's longest wait for it likewise.
 * -DLOCK_SABOTAGE runs the scan inside the lock (as decode_entries_ahead did) and must FAIL. */
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t bridge = PTHREAD_MUTEX_INITIALIZER;
static volatile int done;
static double longest_hold_ms, longest_wait_ms;

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

static void fake_scan(void) { usleep(400 * 1000); } /* the SD's directory reads and file lookups */
static void short_step(void) { usleep(300); }       /* a sequence's own work under the lock */

static void *game_thread(void *unused)
{
    (void)unused;
#ifndef LOCK_SABOTAGE
    fake_scan(); /* khdays_sound_mods_prepare: outside the lock */
#endif
    pthread_mutex_lock(&bridge);
    {
        const double t0 = now_ms();
#ifdef LOCK_SABOTAGE
        fake_scan();
#endif
        short_step();
        longest_hold_ms = now_ms() - t0;
    }
    pthread_mutex_unlock(&bridge);
    return NULL;
}

int main(void)
{
    pthread_t game;
    const double start = now_ms();
    int failures = 0;
    pthread_create(&game, NULL, game_thread, NULL);
    while (now_ms() - start < 700.0) { /* the sound thread: an advance each ms */
        const double t0 = now_ms();
        pthread_mutex_lock(&bridge);
        {
            const double waited = now_ms() - t0;
            if (waited > longest_wait_ms) {
                longest_wait_ms = waited;
            }
        }
        pthread_mutex_unlock(&bridge);
        usleep(1000);
    }
    done = 1;
    pthread_join(game, NULL);
    if (longest_hold_ms > 5.0) {
        printf("FAIL: the bridge's lock was held %.1f ms (over 5)\n", longest_hold_ms);
        ++failures;
    }
    if (longest_wait_ms > 5.0) {
        printf("FAIL: the sound thread's advance waited %.1f ms for the lock (over 5)\n", longest_wait_ms);
        ++failures;
    }
    if (failures == 0) {
        printf("sound_lock_test: all checks passed (hold %.2f ms, wait %.2f ms)\n", longest_hold_ms, longest_wait_ms);
    }
    return failures == 0 ? 0 : 1;
}
