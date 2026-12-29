/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_reload_ahead (reload_ahead.h) through the real textures.c and its real worker thread: a frame lacks N freed 3D
 * pictures; the asking thread goes up the ids and waits for each, the worker comes down. Every picture must be there,
 * whole and its own, when it is "placed"; each is read once; what is read and not placed stays bounded; it is faster.
 * The world textures.c links against is reloadq_test.c's (included, its main renamed). tools/tests/reload_ahead_test.sh */
#define main reloadq_test_main
#include "reloadq_test.c"
#undef main
#include "../../port/host/switch/reload_ahead.h"
#include <time.h>

enum { N = 40 };
static int ids[N];
static uint8_t placed[N];
static uint32_t most_held;
static uint64_t wanted(void *ctx, uint32_t k, int *freed)
{
    (void)ctx;
    if (placed[k]) {
        return 0u;
    }
    *freed = khdays_textures_evicted(ids[k]);
    return (uint64_t)SZ * SZ * 4u;
}
static int ask(void *ctx, uint32_t k)
{
    (void)ctx;
#ifdef RELOAD_AHEAD_SABOTAGE
    return khdays_textures_reload_ask(ids[0]) >= -1; /* the wrong picture: nothing is shared */
#else
    return khdays_textures_reload_ask(ids[k]);
#endif
}
static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}
static double frame(int on, unsigned number)
{
    const double from = now_ms();
    unsigned nth = 0;
    khdays_textures_set_frame(number);
    memset(placed, 0, sizeof(placed));
    for (uint32_t k = 0; k < N; ++k) {
        if (khdays_textures_evicted(ids[k])) {
            if (on && nth++ % 4u == 0u) {
                khdays_reload_ahead(k, N, wanted, ask, NULL);
            }
            CHECK(khdays_textures_reload(ids[k]) == 1);
        }
        CHECK(khdays_textures_try_resident(ids[k]) == 1);
        uint32_t held = 0;
        for (uint32_t j = k + 1u; j < N; ++j) {
            held += !khdays_textures_evicted(ids[j]);
        }
        most_held = held > most_held ? held : most_held;
        khdays_textures_read_begin(ids[k]);
        const unsigned char *p = (const unsigned char *)khdays_textures_replacement(ids[k])->rgba;
        CHECK(p != NULL && p[3] == (unsigned char)(3u * 7u + 9u) && p[SZ * SZ * 4u - 1u] == (unsigned char)((SZ * SZ * 4u - 1u) * 7u + 9u));
        khdays_textures_read_end(ids[k]);
        placed[k] = 1;
        khdays_textures_gpu_has(ids[k]); /* on the card: may be freed */
    }
    return now_ms() - from;
}
int main(void)
{
    static char names[N][8];
    double off_ms, on_ms;
    unsigned long long w, s, n, sum, mx, w0, s0;
    g_main = pthread_self();
    g_seed = 9;
    for (int k = 0; k < N; ++k) {
        snprintf(names[k], sizeof(names[k]), "F%d", k);
        ids[k] = replacement_for_body(names[k], 0x04000000u);
        CHECK(ids[k] >= 0 && entry(ids[k])->lockable);
        khdays_textures_gpu_has(ids[k]);
    }
    khdays_textures_set_cpu_cap_mb(1); /* all but one freed after each frame */
    CHECK(khdays_textures_evicted(ids[0]) && khdays_textures_evicted(ids[N / 2]));
    g_reads = 0;
    off_ms = frame(0, 1);
    khdays_textures_reload_stats(&w0, &s0, &n, &sum, &mx);
    CHECK(w0 == 0);
    most_held = 0;
    g_reads = 0;
    on_ms = frame(1, 2);
    khdays_textures_reload_stats(&w, &s, &n, &sum, &mx);
    printf("reload_ahead_test: %d pictures: %.0f ms alone, %.0f ms shared; the worker read %llu, the asking thread %llu; "
           "%u held at most\n", N, off_ms, on_ms, w - w0, s - s0, most_held);
    CHECK(g_reads <= N);                       /* none read twice */
    CHECK(w - w0 >= N / 4);                    /* really shared */
    CHECK(most_held <= KHDAYS_RELOAD_AHEAD_MOST + 1u); /* + the one the cap kept */
    CHECK(on_ms < off_ms * 0.8);
    for (unsigned f = 3; f < 8; ++f) {
        frame((int)(f & 1u), f);
    }
    khdays_textures_reload_stop();
    CHECK(khdays_textures_reload_ask(ids[0]) == -1); /* no worker: refused, the caller reads as it always did */
    frame(1, 9);
    printf("reload_ahead_test: %s\n", failures ? "FAILED" : "PASS");
    return failures != 0;
}
