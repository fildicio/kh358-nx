/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* A song heard while it is still being decoded (sound_mods.c, replace.c), the real sources over faked mods:
 *   the early load's samples are the whole load's, `heard` comes with what plays from its place on, no sooner;
 *   a sound wanted while a song is decoded is ready before the song is done; the song is READY by then too;
 *   a song still being decoded is never let go, however far past the budget.
 * -DSOUND_EARLY_SABOTAGE decodes whole songs, as before: it must FAIL. */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "sound/replace.h"

static int gated_load(KhdaysReplacement *r, const char *path, const KhdaysOriginalLoop *original, char *why, int size,
                      double from, void (*heard)(void *), void *context);
#define khdays_replacement_load_early gated_load
static unsigned long long budget = 1ull << 40;
#define KEPT_BYTES budget
#include "runtime/sound/sound_mods.c"
#undef khdays_replacement_load_early

static int failures;
#define CHECK(c) ((c) ? (void)0 : (void)(++failures, printf("%s:%d: %s\n", __FILE__, __LINE__, #c)))

/* --- what sound_mods.c asks of the rest -------------------------------------------------- */
struct Start { LPTHREAD_START_ROUTINE entry; PVOID parameter; };
static void *thread_main(void *arg)
{
    struct Start s = *(struct Start *)arg;
    free(arg);
    s.entry(s.parameter);
    return NULL;
}
HANDLE khdays_switch_create_thread(LPTHREAD_START_ROUTINE entry, PVOID parameter)
{
    static int dummy;
    pthread_t t;
    struct Start *s = malloc(sizeof(*s));
    s->entry = entry;
    s->parameter = parameter;
    pthread_create(&t, NULL, thread_main, s);
    pthread_detach(t);
    return (HANDLE)&dummy;
}
BOOL khdays_switch_query_performance_counter(LARGE_INTEGER *t)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    t->QuadPart = now.tv_sec * 1000000000LL + now.tv_nsec;
    return TRUE;
}
BOOL khdays_switch_query_performance_frequency(LARGE_INTEGER *t)
{
    t->QuadPart = 1000000000LL;
    return TRUE;
}
void khdays_switch_sleep_cond(CONDITION_VARIABLE *cond, SRWLOCK *lock, DWORD ms)
{
    (void)ms;
    pthread_cond_wait((pthread_cond_t *)cond, (pthread_mutex_t *)lock);
}
int khdays_hud_setting(int setting)
{
    (void)setting;
    return 1;
}
unsigned char *khdays_window; /* the rest is never called here: the test's script lets the linker leave it */
const char *const khdays_hud_setting_keys[KHDAYS_OPT_COUNT];

/* --- a FLAC of any length: 256 mono samples a frame, VERBATIM (port/tests/sound_test.c's writer) -------- */
static uint8_t flac_crc8(const uint8_t *p, size_t n)
{
    uint8_t c = 0;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; ++i) {
            c = (uint8_t)(c & 0x80 ? (c << 1) ^ 0x07 : c << 1);
        }
    }
    return c;
}

static uint16_t flac_crc16(const uint8_t *p, size_t n)
{
    uint16_t c = 0;
    while (n--) {
        c ^= (uint16_t)(*p++ << 8);
        for (int i = 0; i < 8; ++i) {
            c = (uint16_t)(c & 0x8000 ? (c << 1) ^ 0x8005 : c << 1);
        }
    }
    return c;
}


static void write_song(const char *path, uint32_t frames, uint32_t rate, uint32_t loop_start, uint32_t loop_length)
{
    FILE *f = fopen(path, "wb");
    uint8_t info[4 + 34] = {0};
    const uint64_t packed = (uint64_t)rate << 44 | (uint64_t)15 << 36 | frames;
    char tags[2][40];
    uint32_t length = 12;
    snprintf(tags[0], 40, "LOOPSTART=%u", loop_start);
    snprintf(tags[1], 40, "LOOPLENGTH=%u", loop_length);
    fwrite("fLaC", 1, 4, f);
    info[3] = 34, info[4] = 1, info[6] = 1;
    for (int i = 0; i < 8; ++i) {
        info[14 + i] = (uint8_t)(packed >> (56 - 8 * i));
    }
    fwrite(info, 1, sizeof(info), f);
    length += 8 + (uint32_t)(strlen(tags[0]) + strlen(tags[1]));
    fwrite((uint8_t[]){0x84, 0, (uint8_t)(length >> 8), (uint8_t)length, 4, 0, 0, 0, 't', 'e', 's', 't', 2, 0, 0, 0}, 1, 16, f);
    for (int i = 0; i < 2; ++i) {
        fwrite((uint8_t[]){(uint8_t)strlen(tags[i]), 0, 0, 0}, 1, 4, f);
        fwrite(tags[i], 1, strlen(tags[i]), f);
    }
    for (uint32_t b = 0; b < frames / 256; ++b) {
        uint8_t frame[4 + 3 + 1 + 1 + 512 + 2] = {0xff, 0xf8, 0x80, 0x08};
        int n = 4;
        uint16_t crc;
        if (b < 0x80) {
            frame[n++] = (uint8_t)b;
        } else if (b < 0x800) {
            frame[n++] = (uint8_t)(0xc0 | b >> 6);
            frame[n++] = (uint8_t)(0x80 | (b & 63));
        } else {
            frame[n++] = (uint8_t)(0xe0 | b >> 12);
            frame[n++] = (uint8_t)(0x80 | (b >> 6 & 63));
            frame[n++] = (uint8_t)(0x80 | (b & 63));
        }
        frame[n] = flac_crc8(frame, (size_t)n);
        ++n;
        frame[n++] = 0x02;
        for (uint32_t i = 0; i < 256; ++i) {
            const uint16_t v = (uint16_t)((b * 256 + i) * 7919u >> 3 | 1u);
            frame[n++] = (uint8_t)(v >> 8);
            frame[n++] = (uint8_t)v;
        }
        crc = flac_crc16(frame, (size_t)n);
        frame[n++] = (uint8_t)(crc >> 8);
        frame[n++] = (uint8_t)crc;
        fwrite(frame, 1, (size_t)n, f);
    }
    fclose(f);
}

/* --- the decoder, a song's first `heard` held at a gate ----------------------------------- */
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static int at_gate, is_open, songs_done, b_before_song;
static void (*real_heard)(void *);
static void held(void *context)
{
    real_heard(context); /* READY from here */
    pthread_mutex_lock(&gate);
    at_gate = 1;
    pthread_cond_broadcast(&changed);
    while (!is_open) {
        pthread_cond_wait(&changed, &gate);
    }
    pthread_mutex_unlock(&gate);
}
static int gated_load(KhdaysReplacement *r, const char *path, const KhdaysOriginalLoop *original, char *why, int size,
                      double from, void (*heard)(void *), void *context)
{
#ifdef SOUND_EARLY_SABOTAGE
    (void)from, (void)heard, (void)context, (void)held;
    return khdays_replacement_load(r, path, original, why, size);
#else
    const int song = strstr(path, "song") != NULL;
    int got;
    if (song) {
        real_heard = heard;
    }
    got = khdays_replacement_load_early(r, path, original, why, size, from, song ? held : heard, context);
    if (song) {
        pthread_mutex_lock(&gate);
        ++songs_done;
        pthread_mutex_unlock(&gate);
    } else {
        b_before_song = songs_done == 0;
    }
    return got;
#endif
}

static int comes(const volatile LONG *state, LONG want) /* within 5 s */
{
    for (int i = 0; i < 5000 && __atomic_load_n(state, __ATOMIC_ACQUIRE) != want; ++i) {
        usleep(1000);
    }
    return __atomic_load_n(state, __ATOMIC_ACQUIRE) == want;
}

typedef struct Heard { const KhdaysReplacement *r; int calls; uint64_t first; int there; double from; } Heard;
static void count(void *context)
{
    Heard *h = context;
    if (h->calls++ == 0) {
        h->first = h->r->decoded;
        h->there = khdays_replacement_there(h->r, h->from) && khdays_replacement_there(h->r, h->from + 1.9 * 44100);
    }
}

int main(int argc, char **argv)
{
    enum { RATE = 44100, FRAMES = 256 * 6000 }; /* 35 s */
    char song[300], blip[300], why[160];
    KhdaysReplacement whole, early;
    snprintf(song, sizeof(song), "%s/song.flac", argc > 1 ? argv[1] : ".");
    snprintf(blip, sizeof(blip), "%s/blip.flac", argc > 1 ? argv[1] : ".");
    write_song(song, FRAMES, RATE, 10 * RATE, 20 * RATE);
    write_song(blip, 256 * 20, RATE, 0, 0);

    /* 1: the same samples, heard no sooner than its lead, from its start, from 5 s, from 27 s and past the loop (32 s = 12 s) */
    CHECK(khdays_replacement_load(&whole, song, NULL, why, sizeof(why)) && whole.frames == FRAMES && whole.looped);
    for (int k = 0; k < 4; ++k) {
        static const double from[4] = {0.0, 5.0, 27.0, 32.0}, at[4] = {2.0, 7.0, 29.0, 14.0};
        Heard h = {&early, 0, 0, 0, from[k] * RATE};
        CHECK(khdays_replacement_load_early(&early, song, NULL, why, sizeof(why), from[k], count, &h));
        CHECK(h.calls > 0 && h.there);
        CHECK(h.first >= (uint64_t)(at[k] * RATE) && h.first < (uint64_t)((at[k] + 0.5) * RATE));
        CHECK(early.decoded == 0 && early.frames == whole.frames && early.loop_start == whole.loop_start &&
              early.loop_end == whole.loop_end && early.looped);
        CHECK(memcmp(early.samples, whole.samples, FRAMES * sizeof(int16_t)) == 0);
        khdays_replacement_free(&early);
    }
    khdays_replacement_free(&whole);

    /* 2: the queue */
    static Entry s = {.identifier = "seq/song", .state = LET_GO, .setting = -1};
    static Entry b = {.identifier = "seqarc/blip", .state = LET_GO, .setting = -1};
    snprintf(s.path, sizeof(s.path), "%s", song);
    snprintf(b.path, sizeof(b.path), "%s", blip);
    entry_publish(&s);
    entry_publish(&b);
    enqueue(&s, 1);
    pthread_mutex_lock(&gate);
    for (int i = 0; i < 50 && !at_gate; ++i) {
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += 1;
        pthread_cond_timedwait(&changed, &gate, &until);
        if (i > 3) {
            break;
        }
    }
    CHECK(at_gate); /* (the sabotage stops here) */
    if (!at_gate) {
        printf("%d checks failed\n", failures);
        return 1;
    }
    /* a piece of the song decoded, the rest not */
    pthread_mutex_unlock(&gate);
    CHECK(__atomic_load_n(&s.state, __ATOMIC_ACQUIRE) == READY && __atomic_load_n(&s.decoding, __ATOMIC_ACQUIRE));
    {
        float a = 0.0f; /* sampled while it is decoded: what there is, then silence */
        for (int i = 1; i < 1000; ++i) {
            a += khdays_replacement_sample(&s.file, i, 0) != 0.0f;
        }
        CHECK(a > 900.0f);
        CHECK(khdays_replacement_sample(&s.file, FRAMES / 2, 0) == 0.0f && !khdays_replacement_there(&s.file, FRAMES / 2));
    }
    budget = 1; /* everything is past it */
    keep_within_budget();
    CHECK(s.state == READY && s.file.samples != NULL);
    budget = 1ull << 40;
    enqueue(&b, 1);
    pthread_mutex_lock(&gate);
    is_open = 1;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&gate);
    CHECK(comes(&b.state, READY));
    CHECK(comes(&s.decoding, 0) && songs_done == 1);
    CHECK(b_before_song);
    budget = 1;
    keep_within_budget();
    CHECK(s.state == LET_GO && s.file.samples == NULL); /* whole and played by nothing: let go as before */
    printf(failures ? "%d checks failed\n" : "all early song checks passed\n", failures);
    return failures != 0;
}
