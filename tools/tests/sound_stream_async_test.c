/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The music streams' file reads must stay off the sound thread (port/sound/stream_reader.c, async mode): the fake file
 * stalls 25 ms on every read and 60 on every 16th (the SD while a save loads: 21 Dec's log); the sound thread's
 * khdays_streams_sample, called every ms as the real one, must never take over ~2 ms, must give the file's own samples
 * when it gives any, and must have most of them after a warm-up. -DSABOTAGE leaves the streams on demand
 * (no set_async: the sample waits on the read) and must FAIL; so must -DSMALL_READS (without read_ahead.h: the decode's own few
 * hundred bytes a read cannot keep up, the noise of 1221n). */
#include "../../port/sound/read_ahead.h"
#include "../../port/sound/stream_reader.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t streams_lock = PTHREAD_MUTEX_INITIALIZER;
static void take(void *c) { (void)c; pthread_mutex_lock(&streams_lock); }
static void drop(void *c) { (void)c; pthread_mutex_unlock(&streams_lock); }

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

#define DATA 0x40
static unsigned reads;
static void read_card(void *context, uint32_t offset, uint8_t *out, uint32_t size)
{
    (void)context;
    usleep((++reads % 16 == 0 ? 60 : 25) * 1000);
    for (uint32_t i = 0; i < size; ++i) {
        const uint32_t at = offset + i - DATA; /* the file's data: sample n is n & 0x7fff */
        const uint32_t n = at / 2;
        out[i] = (uint8_t)(at % 2 ? (n & 0x7fff) >> 8 : n & 0xff);
    }
}

static uint32_t read_file(void *context, uint32_t offset, void *destination, uint32_t size)
{
#ifdef SMALL_READS
    read_card(context, offset, destination, size);
#else
    static KhdaysReadAhead ahead;
    khdays_read_ahead(&ahead, read_card, context, offset, DATA + 100u * 0x4000u, destination, size);
#endif
    return size;
}

static void *feeder(void *streams)
{
    for (;;) {
        if (!khdays_streams_feed(streams)) {
            usleep(1000);
        }
    }
    return NULL;
}

int main(void)
{
    static int8_t index_table[16];
    static int16_t step_table[89];
    KhdaysStreams *streams = khdays_streams_new(index_table, step_table);
    KhdaysStreamPrepared p;
    int handle, bad = 0;
    unsigned asked = 0, served = 0, served_late = 0;
    double longest = 0, start;
    pthread_t thread;
    memset(&p, 0, sizeof(p));
    p.player = 0;
    p.channels = 1;
    p.channel[0] = 0;
    p.ring = 0x1000;
    p.ring_bytes = 0x800;
    p.header[0x18] = 1; /* PCM16 */
    p.header[0x19] = 0;
    p.header[0x1a] = 1;
    p.header[0x28] = DATA;
    p.header[0x2c] = 100; /* blocks */
    p.header[0x31] = 0x40; /* block_size 0x4000 bytes */
    p.header[0x34] = 0x00;
    p.header[0x35] = 0x20; /* block_samples 0x2000 */
    p.header[0x38] = 0x00;
    p.header[0x39] = 0x40;
    p.header[0x3c] = 0x00;
    p.header[0x3d] = 0x20;
#ifndef SABOTAGE
    khdays_streams_set_async(streams, take, drop, NULL);
    pthread_create(&thread, NULL, feeder, streams);
#else
    (void)thread;
    (void)feeder;
    (void)take;
    (void)drop;
#endif
    khdays_streams_prepared(streams, &p, (KhdaysStreamFile){NULL, read_file});
    handle = khdays_streams_bind(streams, 0, 0x1000, 0x800 / 4, 1);
    if (handle < 0) {
        printf("sound_stream_async_test: bind failed\n");
        return 1;
    }
    usleep(300 * 1000); /* the title's start: the feeder has a head start */
    start = now_ms();
    for (unsigned ms = 0; ms < 1500; ++ms) {
        for (unsigned n = 0; n < 32; ++n) { /* 32 kHz: 32 samples a ms */
            const uint64_t index = (uint64_t)ms * 32 + n;
            int32_t sample;
            const double t0 = now_ms();
            const int ok = khdays_streams_sample(streams, handle, index, &sample);
            const double took = now_ms() - t0;
            if (took > longest) {
                longest = took;
            }
            ++asked;
            if (ok) {
                ++served;
                if (ms >= 500) {
                    ++served_late;
                }
                if (sample != (int32_t)(index & 0x7fff) && sample != (int32_t)(int16_t)(index & 0x7fff)) {
                    ++bad;
                }
            }
        }
        while (now_ms() - start < ms + 1.0) {
        }
    }
    printf("sound_stream_async_test: longest sample() %.2f ms, served %u of %u (%u after 500 ms of %u), wrong %d\n",
           longest, served, asked, served_late, 1000u * 32u, bad);
    if (longest > 2.0 || bad != 0 || served_late < 1000u * 32u) {
        printf("sound_stream_async_test: FAIL\n");
        return 1;
    }
    { /* any place in any order, the file's end among them: the same bytes as asked straight */
        static KhdaysReadAhead ahead;
        static uint8_t got[70000], want[70000];
        const uint32_t end = DATA + 200001u;
        uint32_t r = 1u;
        for (int i = 0; i < 60; ++i) {
            r = r * 1103515245u + 12345u;
            const uint32_t size = i % 5 == 0 ? 69999u : 1u + (r >> 8) % 3000u;
            const uint32_t from = i % 7 == 0 ? end - size : DATA + (r >> 4) % (200001u - size);
            khdays_read_ahead(&ahead, read_card, NULL, from, end, got, size);
            read_card(NULL, from, want, size);
            if (memcmp(got, want, size) != 0 || ahead.from + ahead.size > end) {
                printf("sound_stream_async_test: read_ahead gave other bytes: FAIL\n");
                return 1;
            }
        }
    }
    printf("sound_stream_async_test: ok\n");
    return 0;
}
