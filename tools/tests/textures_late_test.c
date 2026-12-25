/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_load_late (runtime/mods/textures.c): a mod's texture shown for the first time is read by a worker. The real
 * shown()/mark() over the stale test's faked world, the file's read held at a gate:
 *   the list never waits for the read, and draws the game's own (-1) until it is done, then the replacement;
 *   a slot rewritten while its first texture is being read never takes that texture;
 *   a texture no mod has settles at -1; a black screen's lists never wait, the first list after it has them all.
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
static int is_open, reads;
static pthread_t list_thread, last_reader;

unsigned char *khdays_png_read(const char *path, int *width, int *height, const char **error)
{
    struct timespec until;
    pthread_mutex_lock(&gate);
    ++reads;
    last_reader = pthread_self();
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += 1; /* a list that waits here is caught by the clock, not hung */
    while (!is_open && pthread_cond_timedwait(&opened, &gate, &until) == 0) {
    }
    pthread_mutex_unlock(&gate);
    return stale_png_read(path, width, height, error);
}
static void set_gate(int open)
{
    pthread_mutex_lock(&gate);
    is_open = open;
    pthread_cond_broadcast(&opened);
    pthread_mutex_unlock(&gate);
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
    CHECK(reads == 1);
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
    CHECK(reads == 2);

    /* 3: the screen unseen: its lists do not wait; the first one seen has every texture asked for meanwhile, the
     * worker's and those this thread takes beside it */
    khdays_textures_screen_unseen(1);
    set_gate(0);
    const double dark = now_ms();
    static const char *const unseen[3] = {"y/A", "y2/A", "y3/A"};
    for (int k = 0; k < 3; ++k) {
        g_file = unseen[k];
        ++g_changes;
        CHECK(show() == -1);
    }
    CHECK(now_ms() - dark < 300.0);
    set_gate(1);
    khdays_textures_screen_unseen(0);
    CHECK(show() >= 0);
    CHECK(reads == 5);
    for (int k = 0; k < 3; ++k) {
        g_file = unseen[k];
        ++g_changes;
        CHECK(show() >= 0);
    }
    CHECK(reads == 5);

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
    /* 5: hd_ahead: a loaded file's pairs read before any draw, at once at the first list; a list's own ask goes first */
#ifndef TEXTURES_LATE_SABOTAGE
    {
        const int before = reads;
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
        for (int k = 0; k < 400 && reads < before + 4; ++k)
            usleep(5000);
        usleep(50000);
        CHECK(reads == before + 4); /* the three and the list's one, "none" never */
        static const char *const ready[3] = {"f1/A", "f2/A", "f3/A"};
        for (int k = 0; k < 3; ++k) {
            g_file = ready[k];
            ++g_changes;
            CHECK(show() >= 0); /* the first list has it */
        }
        CHECK(reads == before + 4);
    }
#endif
    khdays_textures_reload_stop(); /* the worker ends, a later ask reads here */
    g_file = "z/A";
    ++g_changes;
    CHECK(show() >= 0 && pthread_equal(last_reader, list_thread));
    printf("textures_late_test: %s\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}
