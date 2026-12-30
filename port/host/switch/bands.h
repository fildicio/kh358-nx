/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* Work in COUNT equal pieces taken one at a time by whichever thread is free (the two whole screens' rows,
 * onescreen_switch.c). khdays_bands_begin, then every thread that shares it runs khdays_bands_take; the one that began
 * returns from khdays_bands_wait with every piece done. A thread that comes late finds none left and touches nothing.
 * tools/tests/bands_test.sh */
#ifndef KHDAYS_BANDS_H
#define KHDAYS_BANDS_H

#include <pthread.h>

typedef struct KhdaysBands {
    pthread_mutex_t lock;
    pthread_cond_t go, over;
    int count, next, done;
    void (*piece)(int);
} KhdaysBands;
#define KHDAYS_BANDS_INITIALIZER {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, 0, 0, 0}

static inline void khdays_bands_begin(KhdaysBands *b, int count, void (*piece)(int))
{
    pthread_mutex_lock(&b->lock);
    b->count = count;
    b->next = b->done = 0;
    b->piece = piece;
    pthread_cond_broadcast(&b->go);
    pthread_mutex_unlock(&b->lock);
}

/* `forever`: a thread of its own, asleep between works */
static inline void khdays_bands_take(KhdaysBands *b, int forever)
{
    pthread_mutex_lock(&b->lock);
    for (;;) {
        if (b->next < b->count) {
            const int mine = b->next++;
            void (*const piece)(int) = b->piece;
            pthread_mutex_unlock(&b->lock);
            piece(mine);
            pthread_mutex_lock(&b->lock);
            if (++b->done == b->count) {
                pthread_cond_broadcast(&b->over);
            }
        } else if (forever) {
            pthread_cond_wait(&b->go, &b->lock);
        } else {
            break;
        }
    }
    pthread_mutex_unlock(&b->lock);
}

static inline void khdays_bands_wait(KhdaysBands *b)
{
    pthread_mutex_lock(&b->lock);
    while (b->done < b->count) {
        pthread_cond_wait(&b->over, &b->lock);
    }
    pthread_mutex_unlock(&b->lock);
}

#endif
