/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_load_late (runtime/mods/textures.c): a mod's texture shown for the first time is read by a worker. The real
 * shown()/mark() over the stale test's faked world, the file's read held at a gate:
 *   the list never waits for the read, and draws the game's own (-1) until it is done, then the replacement;
 *   a slot rewritten while its first texture is being read never takes that texture;
 *   a texture no mod has settles at -1; a black screen's lists never wait, the first list after it has them all.
 *   with the texels kept at their cap, a loaded file's are still read ahead, and no more than a quarter of it.
 * -DTEXTURES_LATE_SABOTAGE turns the setting off: the list then waits at the gate and the test must FAIL. */
#define _GNU_SOURCE
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#define main stale_main
#define khdays_png_read stale_png_read
#include "textures_stale_test.c"
#undef main
#undef khdays_png_read

static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t opened = PTHREAD_COND_INITIALIZER;
static int is_open, reads, big, inside, most;
static pthread_t list_thread, last_reader;

unsigned char *khdays_png_read(const char *path, int *width, int *height, const char **error)
{
    struct timespec until;
    pthread_mutex_lock(&gate);
    ++reads;
    if (++inside > most)
        most = inside;
    last_reader = pthread_self();
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += 1; /* a list that waits here is caught by the clock, not hung */
    while (!is_open && pthread_cond_timedwait(&opened, &gate, &until) == 0) {
    }
    const int large = big;
    --inside;
    pthread_mutex_unlock(&gate);
    if (large) {
        *width = 512;
        *height = 256;
        *error = NULL;
        return calloc(512 * 256, 4);
    }
    return stale_png_read(path, width, height, error);
}
static void set_gate(int open)
{
    pthread_mutex_lock(&gate);
    is_open = open;
    pthread_cond_broadcast(&opened);
    pthread_mutex_unlock(&gate);
}
static int reads_now(void)
{
    pthread_mutex_lock(&gate);
    const int n = reads;
    pthread_mutex_unlock(&gate);
    return n;
}
static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}
static KhdaysG3dPolygon poly, pre;
static int show(void)
{
    KhdaysG3dList *list = make_list(&poly, &pre);
    khdays_textures_shown(list);
    khdays_textures_mark(list);
    CHECK(poly.replacement == pre.replacement);
    return poly.replacement;
}
static int settle(void) /* lists until a replacement shows, 2 s at most */
{
    int id = -1;
    for (int k = 0; k < 400 && (id = show()) < 0; ++k)
        usleep(5000);
    return id;
}

int main(void)
{
    list_thread = pthread_self();
#ifndef TEXTURES_LATE_SABOTAGE
    khdays_textures_set_load_late(1);
#endif
    /* 1: the read is held: three lists pass at once with the game's own texture */
    g_file = "A";
    const double at = now_ms();
    CHECK(show() == -1);
    CHECK(show() == -1);
    CHECK(show() == -1);
    CHECK(now_ms() - at < 300.0);
    set_gate(1);
    const int a = settle();
    CHECK(a >= 0);
    CHECK(reads_now() == 1);
    CHECK(!pthread_equal(last_reader, list_thread));
    CHECK(show() == a); /* and stays */

    /* 2: another texture's read held, its slot rewritten meanwhile with one no mod has: never the first's */
    set_gate(0);
    g_file = "x/A";
    ++g_changes;
    CHECK(show() == -1);
    usleep(50000); /* the worker is at the gate */
    g_file = "B";
    ++g_changes;
    CHECK(show() == -1);
    set_gate(1);
    for (int k = 0; k < 40; ++k) {
        CHECK(show() == -1);
        usleep(5000);
    }
    /* back again: read already, known at once */
    g_file = "x/A";
    ++g_changes;
    const int xa = show();
    CHECK(xa >= 0 && xa != a);
    CHECK(reads_now() == 2);

    /* 3: the screen unseen: its lists do not wait; the first one seen has every texture asked for meanwhile, the
     * worker's and those this thread takes beside it */
    khdays_textures_screen_unseen(1);
    set_gate(0);
    const double dark = now_ms();
    static const char *const unseen[4] = {"y/A", "y2/A", "y3/A", "y4/A"};
    for (int k = 0; k < 4; ++k) {
        g_file = unseen[k];
        ++g_changes;
        CHECK(show() == -1);
    }
    CHECK(now_ms() - dark < 300.0);
#ifndef TEXTURES_LATE_SABOTAGE
    usleep(100000); /* the two workers and the black screen's third at the gate, the fourth ask waits */
    pthread_mutex_lock(&gate);
    CHECK(most == 3 && inside == 3);
    pthread_mutex_unlock(&gate);
    CHECK(khdays_textures_loading());
#endif
    set_gate(1);
    khdays_textures_screen_unseen(0);
    CHECK(show() >= 0);
    CHECK(reads_now() == 6);
    for (int k = 0; k < 4; ++k) {
        g_file = unseen[k];
        ++g_changes;
        CHECK(show() >= 0);
    }
    CHECK(reads_now() == 6);
    pthread_mutex_lock(&gate);
    most = 0;
    pthread_mutex_unlock(&gate);

    /* 4: a crowd: more names than the worker's places, each in the end its own */
    static char names[600][16];
    for (int k = 0; k < 600; ++k) {
        snprintf(names[k], sizeof(names[k]), "n%d/A", k);
        g_file = names[k];
        ++g_changes;
        show();
    }
    int last = -1;
    for (int k = 0; k < 600; ++k) {
        g_file = names[k];
        ++g_changes;
        const int id = settle();
        CHECK(id >= 0 && id != last);
        CHECK(id >= 0 && strncmp(khdays_textures_name(id), names[k], strlen(names[k])) == 0);
        last = id;
    }
    pthread_mutex_lock(&gate);
    CHECK(most <= 2); /* in play the third sleeps */
    pthread_mutex_unlock(&gate);
    /* 5: hd_ahead: a loaded file's pairs read before any draw, at once at the first list; a list's own ask goes first */
#ifndef TEXTURES_LATE_SABOTAGE
    {
        const int before = reads_now();
        set_gate(0);
        khdays_textures_ahead("f1/A/tex/t\nf1/A/tex/s\n", "q\np\n");
        khdays_textures_ahead("none/B/tex/t\n", "p\n");
        khdays_textures_ahead("f2/A/tex/t\n", "p\n");
        khdays_textures_ahead_file("f3/A"); /* its names listed by the worker */
        usleep(50000); /* t1 at the gate */
        g_file = "first/A";
        ++g_changes;
        CHECK(show() == -1);
        set_gate(1);
        CHECK(settle() >= 0);
        for (int k = 0; k < 400 && reads_now() < before + 4; ++k)
            usleep(5000);
        usleep(50000);
        for (int k = 0; k < 400 && khdays_textures_loading(); ++k)
            usleep(5000);
        CHECK(!khdays_textures_loading()); /* nothing left: the ROM's preload goes on */
        CHECK(reads_now() == before + 4); /* the three and the list's one, "none" never */
        static const char *const ready[3] = {"f1/A", "f2/A", "f3/A"};
        for (int k = 0; k < 3; ++k) {
            g_file = ready[k];
            ++g_changes;
            CHECK(show() >= 0); /* the first list has it */
        }
        CHECK(reads_now() == before + 4);
    }
    /* 6: the texels at their cap (4 MB), all of them drawn: the next file's are read all the same, 1 MB or so of them */
    {
        static char full[12][16];
        pthread_mutex_lock(&gate);
        big = 1;
        pthread_mutex_unlock(&gate);
        khdays_textures_set_cpu_cap_mb(4);
        for (int k = 0; k < 12; ++k) {
            snprintf(full[k], sizeof(full[k]), "full%d/A", k);
            g_file = full[k];
            ++g_changes;
            khdays_textures_gpu_has(settle());
        }
        unsigned long long n, bytes, again, kept;
        khdays_textures_lru_stats(&n, &bytes, &again, &kept);
        CHECK(kept > 3u * 1048576u && kept <= 4u * 1048576u);
        const int before = reads_now();
        char name[32];
        for (int k = 0; k < 12; ++k) {
            snprintf(name, sizeof(name), "next%d/A/tex/t\n", k);
            khdays_textures_ahead(name, "p\n");
        }
        for (int k = 0; k < 400 && reads_now() < before + 2; ++k)
            usleep(5000);
        usleep(50000);
        CHECK(reads_now() == before + 2 || reads_now() == before + 3); /* (the small ones above count too) */
        khdays_textures_lru_stats(&n, &bytes, &again, &kept);
        CHECK(kept <= 4u * 1048576u + 512u * 1024u);
    }
    /* 7: a file loaded again: its freed texels are read before any draw, unless the GPU has them; another file's never */
    {
        g_file = "back/A";
        ++g_changes;
        const int back = settle();
        g_file = "back2/A";
        ++g_changes;
        const int other = settle();
        CHECK(back >= 0 && other >= 0);
        khdays_textures_gpu_has(back);
        khdays_textures_gpu_has(other);
        khdays_textures_set_cpu_cap_mb(0);
        for (int k = 0; k < 600 && khdays_textures_loading(); ++k)
            usleep(5000);
        static char more[12][16];
        khdays_textures_set_cpu_cap_mb(4);
        for (int k = 0; k < 12; ++k) { /* pushed out */
            snprintf(more[k], sizeof(more[k]), "more%d/A", k);
            g_file = more[k];
            ++g_changes;
            khdays_textures_gpu_has(settle());
        }
        CHECK(khdays_textures_evicted(back) && khdays_textures_evicted(other));
        for (int id = 0; id < khdays_textures_replacements(); ++id)
            khdays_textures_gpu_has(id); /* part 6's too: none waits for its first draw */
        int before = reads_now();
        khdays_textures_ahead("back/A/tex/t\n", "p\n");
        usleep(100000);
        CHECK(khdays_textures_evicted(back) && reads_now() == before); /* the GPU has it */
        khdays_textures_gpu_lost(back);
        khdays_textures_gpu_lost(other);
        khdays_textures_ahead("back/A/tex/t\n", "p\n");
        for (int k = 0; k < 400 && khdays_textures_evicted(back); ++k)
            usleep(5000);
        usleep(50000);
        CHECK(!khdays_textures_evicted(back) && khdays_textures_evicted(other));
        CHECK(reads_now() == before + 1);
    }
#endif
    khdays_textures_reload_stop(); /* the worker ends, a later ask reads here */
    g_file = "z/A";
    ++g_changes;
    CHECK(show() >= 0 && pthread_equal(last_reader, list_thread));
    printf("textures_late_test: %s\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}
