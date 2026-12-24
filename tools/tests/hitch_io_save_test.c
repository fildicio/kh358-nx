/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* HITCH_IO's save queue (port/runtime/core/savequeue.c), on the host: random sequences of commits of
 * three paths, each with a growing sequence number, written by the real writer thread through a slow
 * mock of khdays_host_write_file_atomic. Checked: a path's file is never written with an older number
 * than the one before (an older write never lands after a newer), after khdays_save_sync the files hold
 * the latest data committed and the queue is empty (nothing written afterwards), coalescing happened,
 * and hitch_io flipped at random mid-run (ab) loses and reorders nothing. The -DSAVEQUEUE_SABOTAGE
 * build (a newer job put before the older) must fail it. */
#include "../../port/runtime/core/savequeue.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PATHS 3
static char names[PATHS][256];
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static unsigned last_written[PATHS];
static unsigned writes_after_sync, in_sync;
static int order_violations, bad_content;
static unsigned total_writes;

void khdays_log(const char *format, ...)
{
    (void)format;
}

int khdays_host_write_file_atomic(const char *path, const void *data, size_t size)
{
    unsigned seq, i;
    FILE *f;
    int p = -1;
    for (i = 0; i < PATHS; ++i) {
        if (strcmp(path, names[i]) == 0) {
            p = (int)i;
        }
    }
    if (p < 0 || size < 8) {
        ++bad_content;
        return 0;
    }
    memcpy(&seq, data, 4);
    usleep(100u + (unsigned)(rand() % 600)); /* a slow card: the queue fills */
    pthread_mutex_lock(&m);
    if (seq < last_written[p]) {
        ++order_violations;
    }
    last_written[p] = seq;
    ++total_writes;
    if (in_sync) {
        ++writes_after_sync;
    }
    pthread_mutex_unlock(&m);
    f = fopen(path, "wb");
    if (f == NULL) {
        return 0;
    }
    fwrite(data, 1, size, f);
    fclose(f);
    return 1;
}

static unsigned file_seq(int p)
{
    unsigned seq = 0xffffffffu;
    FILE *f = fopen(names[p], "rb");
    if (f != NULL) {
        if (fread(&seq, 4, 1, f) != 1) {
            seq = 0xffffffffu;
        }
        fclose(f);
    }
    return seq;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    unsigned issued[PATHS] = {0, 0, 0};
    unsigned errors = 0;
    char line[512];
    srand(12345);
    for (int p = 0; p < PATHS; ++p) {
        snprintf(names[p], sizeof(names[p]), "%s/save%d.bin", dir, p);
        remove(names[p]);
    }
    for (int round = 0; round < 40; ++round) {
        const int commits = 5 + rand() % 60;
        khdays_hitch_io = 1;
        for (int c = 0; c < commits; ++c) {
            unsigned char data[64];
            int p = rand() % PATHS;
            unsigned seq = ++issued[p];
            if (rand() % 17 == 0) {
                khdays_hitch_io = !khdays_hitch_io; /* ab flips mid-run */
            }
            memset(data, (int)(seq & 0xff), sizeof(data));
            memcpy(data, &seq, 4);
            if (!khdays_save_write(names[p], data, sizeof(data))) {
                ++errors;
            }
            if (rand() % 40 == 0) {
                khdays_save_sync();
            }
            if (rand() % 3 == 0) {
                usleep((unsigned)(rand() % 300));
            }
        }
        khdays_save_sync();
        pthread_mutex_lock(&m);
        in_sync = 1; /* from here on, any write is one the flush left behind */
        writes_after_sync = 0;
        pthread_mutex_unlock(&m);
        usleep(3000); /* a write still coming after the flush would show here */
        for (int p = 0; p < PATHS; ++p) {
            if (issued[p] != 0 && file_seq(p) != issued[p]) {
                fprintf(stderr, "round %d: %s holds %u, the latest committed is %u\n", round, names[p], file_seq(p),
                        issued[p]);
                ++errors;
            }
        }
        pthread_mutex_lock(&m);
        if (writes_after_sync != 0) {
            fprintf(stderr, "round %d: %u writes after the flush (the queue was not empty)\n", round, writes_after_sync);
            ++errors;
        }
        in_sync = 0;
        pthread_mutex_unlock(&m);
    }
    khdays_save_stats_line(line, sizeof(line));
    printf("%s\n", line);
    {
        unsigned q = 0, w = 0, co = 0;
        sscanf(line, "hitch_io: saves queued %u, written %u, coalesced %u", &q, &w, &co);
        if (co == 0) {
            fprintf(stderr, "no write was ever coalesced (the test did not queue deep enough)\n");
            ++errors;
        }
        if (q != w + co) {
            fprintf(stderr, "queued %u != written %u + coalesced %u\n", q, w, co);
            ++errors;
        }
    }
    if (order_violations != 0 || bad_content != 0 || errors != 0) {
        printf("FAIL: hitch_io save queue: %d order violations, %d bad writes, %u other errors\n", order_violations,
               bad_content, errors);
        return 1;
    }
    printf("PASS: hitch_io save queue: %u writes, files always the latest, never an older write after a newer\n",
           total_writes);
    return 0;
}
