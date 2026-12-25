/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* button_icons.c's sheet read ahead: a worker and the game's thread at every order give the same icons, the sheet is
 * read once, and one read ahead is not read again. -DICONS_SABOTAGE: the worker never runs, so the "ahead" case reads
 * on the game's thread and must be caught. tools/tests/button_icons_ahead_test.sh. */
#include "../../port/ui/button_icons.c"
#include <pthread.h>
#include <unistd.h>
static atomic_int reads;
static pthread_t reader;
static int slow_us;
static const char *sheet_dir;
int khdays_mods_find(const char *relative, char *path, int size)
{
    if (strcmp(relative, "layouts/camp/en/camp.txt") != 0)
        return 0;
    snprintf(path, (size_t)size, "%s/camp.txt", sheet_dir);
    return 1;
}
uint8_t *khdays_png_read(const char *path, int *w, int *h, const char **channels)
{
    (void)channels;
    if (strstr(path, "sheet.png") == NULL)
        return NULL;
    atomic_fetch_add(&reads, 1);
    reader = pthread_self();
    usleep((useconds_t)slow_us);
    *w = *h = 16;
    unsigned char *p = malloc(16 * 16 * 4);
    for (int i = 0; i < 16 * 16 * 4; ++i)
        p[i] = (unsigned char)(i * 7);
    return p;
}
void khdays_png_free(unsigned char *p) { free(p); }
uint8_t *khdays_png_read_memory(const uint8_t *d, int n, int *w, int *h, const char **c)
{
    (void)d; (void)n; (void)w; (void)h; (void)c;
    return NULL;
}
const unsigned char *khdays_pad_icon_png(const char *name, unsigned *size) { (void)name; *size = 0; return NULL; }
int khdays_devices_icon_family(void) { return 0; }
const char *khdays_pad_family_icons(int f) { (void)f; return "xbox"; }
int khdays_pad_collection_icons(int f, int i, char n[2][KHDAYS_ICON_NAME]) { (void)f; (void)i; (void)n; return 0; }
const char *khdays_pad_icon_name(int i) { (void)i; return NULL; }
const KhdaysProfile *khdays_devices_profile(void) { return NULL; }
int khdays_devices_pad_in_use(void) { return 0; }
SDL_Gamepad *khdays_devices_gamepad(void) { return NULL; }
static void *worker(void *arg)
{
    usleep((useconds_t)(size_t)arg);
#ifndef ICONS_SABOTAGE
    khdays_button_icons_ahead();
#endif
    return NULL;
}
static void reset(void)
{
    for (int i = 0; i < icons.count; ++i)
        free(icons.at[i].rgba);
    free(icons.at);
    memset(&icons, 0, sizeof(icons));
    atomic_store(&ahead_state, 0);
    layouts_read = 0;
    atomic_store(&reads, 0);
}
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(int argc, char **argv)
{
    sheet_dir = argc > 1 ? argv[1] : ".";
    for (int round = 0; round < 120; ++round) {
        /* 0: the worker long done; 1: asked while it reads; 2: at once; 3: the game's thread first */
        const int kind = round & 3;
        pthread_t t;
        slow_us = 1000;
        CHECK(pthread_create(&t, NULL, worker, (void *)(size_t)(kind == 3 ? 3000 : 0)) == 0);
        if (kind == 0) {
            pthread_join(t, NULL);
        } else if (kind == 1) {
            usleep(400);
        }
        int w = 0, h = 0;
        const uint8_t *a = khdays_collection_icon("xbox:east", &w, &h);
        CHECK(a != NULL && w == 4 && h == 3);
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 16; ++x)
                CHECK(a[y * 16 + x] == (uint8_t)((((y + 2) * 16 + 1) * 4 + x) * 7));
        CHECK(khdays_collection_icon("key:40", &w, &h) != NULL && w == 2 && h == 2);
        CHECK(khdays_collection_icon("none", &w, &h) == NULL);
        if (kind == 0)
            CHECK(!pthread_equal(reader, pthread_self())); /* the frame did not read it */
        if (kind != 0)
            pthread_join(t, NULL);
        CHECK(atomic_load(&reads) == 1);
        CHECK(khdays_collection_icon("xbox:east", &w, &h) == a);
        reset();
    }
    puts("button_icons_ahead_test: PASS");
    return 0;
}
