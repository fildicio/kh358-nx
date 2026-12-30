/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The UI's pictures no part has a use for give their memory back (runtime/mods/textures.c khdays_textures_release_idle):
 * two hours of menus stay small, a picture taken up again is clear and whole, no reader sees freed texels, and one taken up
 * with no memory left gets the spare. */
#define _GNU_SOURCE
#define main stale_main
#include "textures_stale_test.c"
#undef main
#include <pthread.h>
volatile int no_memory;

static unsigned long long changing_bytes(void)
{
    unsigned long long total, demand, changing;
    unsigned registered;
    khdays_textures_kept(&total, &demand, &changing, &registered);
    return changing;
}
static uint32_t *take_up(int id) /* elements.c khdays_ui_image_begin's two orders */
{
    if (id & 1) khdays_textures_set_idle(id, 0);
    uint32_t *t = khdays_textures_change_begin(id);
    khdays_textures_set_idle(id, 0);
    return t;
}

enum { SHARED = 24 };
static int shared[SHARED];
static _Atomic int stop, wrong;
static void *renderer(void *unused) /* draws some pictures, lets the idle ones go */
{
    unsigned s = 5;
    (void)unused;
    while (!stop) {
        const int id = shared[((s = s * 1103515245u + 12345u) >> 16) % SHARED];
        const KhdaysTextureReplacement *r = khdays_textures_replacement(id);
        khdays_textures_read_begin(id);
        if (r->rgba != NULL) {
            const uint32_t first = r->rgba[0];
            for (int k = 0; k < r->width * r->height; ++k)
                if (r->rgba[k] != first) wrong = 1; /* half written, or freed */
        }
        khdays_textures_read_end(id);
        khdays_textures_let_go(id);
    }
    return NULL;
}

int main(void)
{
    char name[64];
    /* menus: 400 sizes, each used once, 40 alive */
    int ids[400];
    for (int i = 0; i < 400; ++i) {
        snprintf(name, sizeof name, "ui:image:%d", i);
        ids[i] = khdays_textures_add_changing(name, 256, 200 + i, 0);
        CHECK(ids[i] >= 0);
        uint32_t *t = take_up(ids[i]);
        CHECK(t != NULL);
        for (int k = 0; k < 256 * (200 + i); ++k) t[k] = 0xff000000u + (uint32_t)i;
        khdays_textures_change_end(ids[i]);
        khdays_textures_let_go(ids[i]); /* in use: stays */
        if (i >= 40) {
            khdays_textures_set_idle(ids[i - 40], 1);
            khdays_textures_let_go(ids[i - 40]);
        }
        khdays_textures_release_idle();
    }
    CHECK(changing_bytes() < 41ull * 256 * 600 * 4);
    for (int i = 0; i < 400; ++i) CHECK((khdays_textures_replacement(ids[i])->rgba == NULL) == (i < 360));
    /* taken up again: clear, whole, and drawn as before; idle alone is not freed */
    for (int i = 0; i < 4; ++i) {
        const uint32_t before = khdays_textures_version(ids[i]);
        uint32_t *t = take_up(ids[i]);
        int from, to;
        CHECK(t != NULL && t == khdays_textures_replacement(ids[i])->rgba);
        for (int k = 0; k < 256 * (200 + i); ++k) CHECK(t[k] == 0);
        khdays_textures_change_end(ids[i]);
        khdays_textures_take_rows(ids[i], &from, &to);
        CHECK(from == 0 && to == 200 + i && khdays_textures_version(ids[i]) > before);
        khdays_textures_set_idle(ids[i], 1);
        khdays_textures_release_idle();
        CHECK(khdays_textures_replacement(ids[i])->rgba != NULL);
        khdays_textures_let_go(ids[i]);
        khdays_textures_set_idle(ids[i], 0); /* taken up between the two */
        khdays_textures_release_idle();
        CHECK(khdays_textures_replacement(ids[i])->rgba != NULL);
    }
    { /* no memory: the spare, clear */
        no_memory = 1;
        uint32_t *t = take_up(ids[100]);
        CHECK(t != NULL);
        for (int k = 0; k < 256 * 300; ++k) CHECK(t[k] == 0);
        khdays_textures_change_end(ids[100]);
        no_memory = 0;
    }
    { /* the renderer beside the game's thread */
        pthread_t thread;
        unsigned s = 1;
        for (int i = 0; i < SHARED; ++i) {
            snprintf(name, sizeof name, "ui:shared:%d", i);
            shared[i] = khdays_textures_add_changing(name, 64, 64 + i, 0);
        }
        CHECK(pthread_create(&thread, NULL, renderer, NULL) == 0);
        for (int n = 0; n < 60000 && !wrong; ++n) {
            const int i = (int)((s = s * 1103515245u + 12345u) >> 16) % SHARED;
            uint32_t *t = take_up(shared[i]);
            if (t == NULL) { wrong = 1; khdays_textures_change_end(shared[i]); break; }
            for (int k = 0; k < 64 * (64 + i); ++k) t[k] = (uint32_t)n;
            khdays_textures_change_end(shared[i]);
            khdays_textures_set_idle(shared[i], (s >> 20 & 1u) != 0);
            khdays_textures_release_idle();
        }
        stop = 1;
        pthread_join(thread, NULL);
        CHECK(!wrong);
        CHECK(khdays_textures_released() > 1000u); /* it did happen beside the reader */
    }
    printf("textures_idle_test: %s\n", failures ? "FAILED" : "ok");
    return failures != 0;
}
