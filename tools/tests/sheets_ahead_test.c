/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* sheets_ahead.c: a sheet of a loaded file is read once, by the worker, and the frame gets the very picture it would
 * have read; a sheet being read is waited for; one not begun is read by the frame; off, no worker. */
#include "runtime/mods/sheets_ahead.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures;
#define CHECK(x) ((x) ? (void)0 : (void)(++failures, printf("%d: %s\n", __LINE__, #x)))

static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t c = PTHREAD_COND_INITIALIZER;
static int on = 1, hd = 1, gate, began, reads_mine, reads_worker, listed_pause;
static pthread_t frame;

static void hold(int closed)
{
    pthread_mutex_lock(&m);
    gate = closed;
    pthread_cond_broadcast(&c);
    pthread_mutex_unlock(&m);
}
static int value(int *of)
{
    int v;
    pthread_mutex_lock(&m);
    v = *of;
    pthread_mutex_unlock(&m);
    return v;
}
static void until(int *of, int least)
{
    pthread_mutex_lock(&m);
    while (*of < least) {
        pthread_cond_wait(&c, &m);
    }
    pthread_mutex_unlock(&m);
}

static int indexed;
int khdays_mods_indexed(void) { return indexed; }
int khdays_switch_sheets_ahead(void) { return on; }
int khdays_textures_hd(void) { return hd; }
int khdays_switch_sys_pin(int core, const char *who) { (void)who; return core; }
int khdays_settings_game_language(void) { return 1; }
const char *khdays_language_code(int language) { return language == 1 ? "en" : "fr"; }
void log_present(const char *format, ...) { (void)format; }

int khdays_names_file_sheets(const char *file, void (*each)(void *, const char *), void *ctx)
{
    char name[200];
    if (strcmp(file, "pause/pausebg_en.pbg.z") == 0) {
        pthread_mutex_lock(&m);
        ++listed_pause;
        pthread_mutex_unlock(&m);
    }
    for (int i = 0; i < 2; ++i) {
        snprintf(name, sizeof(name), "%s/chr/%d", file, i);
        each(ctx, name);
    }
    return 2;
}
static int listed_results;
int khdays_names_archive_sheets(const char *archive, void (*each)(void *, const char *), void *ctx)
{
    char name[200];
    pthread_mutex_lock(&m);
    ++listed_results;
    pthread_mutex_unlock(&m);
    snprintf(name, sizeof(name), "%s#1/chr/0", archive);
    each(ctx, name);
    return 1;
}
int khdays_mods_find(const char *relative, char *path, int size)
{
    if (strstr(relative, "none") != NULL) {
        return 0;
    }
    snprintf(path, (size_t)size, "mods/%s", relative);
    return 1;
}
/* a sheet's picture: its size and texels from its path */
static uint8_t *decode(const char *path, int *w, int *h)
{
    uint8_t *p;
    unsigned sum = 7;
    pthread_mutex_lock(&m);
    ++began;
    if (pthread_equal(pthread_self(), frame)) {
        ++reads_mine;
    } else {
        ++reads_worker;
        pthread_cond_broadcast(&c);
        while (gate) {
            pthread_cond_wait(&c, &m);
        }
    }
    pthread_mutex_unlock(&m);
    for (const char *s = path; *s; ++s) {
        sum = sum * 31u + (unsigned char)*s;
    }
    *w = 512;
    *h = strstr(path, "big") != NULL ? 1024 : 64;
    p = malloc((size_t)*w * (size_t)*h * 4u);
    for (int i = 0; i < *w * *h * 4; ++i) {
        p[i] = (uint8_t)(sum + (unsigned)i * 13u);
    }
    return p;
}
uint8_t *khdays_png_read_indexed(const char *path, int *w, int *h, uint8_t palette[1024], const char **error)
{
    (void)palette;
    if (strstr(path, "broken") != NULL) {
        *error = "bad file";
        return NULL;
    }
    if (strstr(path, "indexed") == NULL) {
        *error = "not indexed";
        return NULL;
    }
    return decode(path, w, h);
}
uint8_t *khdays_png_read(const char *path, int *w, int *h, const char **error)
{
    (void)error;
    return decode(path, w, h);
}
void khdays_png_free(uint8_t *pixels) { free(pixels); }

/* the same picture as a read of its own */
static void same(const char *name, int indexed)
{
    KhdaysSheetPicture p;
    char path[300];
    int w, h, wrong = 0;
    uint8_t *own;
    CHECK(khdays_sheets_ahead_picture(name, &p));
    snprintf(path, sizeof(path), "mods/graphics/%s.png", name);
    CHECK(strcmp(p.path, path) == 0 && p.error == NULL && p.indexed == indexed);
    const int mine = value(&reads_mine);
    own = decode(path, &w, &h);
    pthread_mutex_lock(&m);
    reads_mine = mine; /* the test's own read is not counted */
    pthread_mutex_unlock(&m);
    CHECK(p.texels != NULL && w == p.width && h == p.height);
    for (int i = 0; p.texels != NULL && i < w * h; ++i) {
        uint32_t word;
        memcpy(&word, own + (size_t)i * 4u, 4);
        wrong += p.texels[i] != (indexed ? own[i] : word);
    }
    CHECK(wrong == 0);
    free(own);
    free(p.texels);
}

static void *release_soon(void *arg)
{
    (void)arg;
    usleep(60000);
    hold(0);
    return NULL;
}

int main(void)
{
    KhdaysSheetPicture p;
    pthread_t t;
    frame = pthread_self();

    /* off, or HD graphics off, or not the 2D's: nothing begun; the frame reads */
    on = 0;
    khdays_sheets_ahead_loaded("UI/off/a");
    on = 1;
    hd = 0;
    khdays_sheets_ahead_loaded("UI/off/a");
    hd = 1;
    khdays_sheets_ahead_loaded("ba/ch/ro/def.z");
    usleep(20000);
    CHECK(value(&began) == 0);
    same("UI/off/a/chr/0", 0);
    CHECK(value(&reads_mine) == 1);

    /* read ahead: the frame reads nothing itself, and nothing twice */
    khdays_sheets_ahead_loaded("UI/x.p2@40");
    until(&reads_worker, 2);
    same("UI/x.p2@40/chr/0", 0);
    same("UI/x.p2@40/chr/1", 0);
    CHECK(value(&reads_mine) == 1 && value(&reads_worker) == 2);
    khdays_sheets_ahead_loaded("UI/x.p2@40"); /* loaded again: shown already */
    khdays_sheets_ahead_loaded("UI/indexed");
    until(&reads_worker, 4);
    same("UI/indexed/chr/1", 1);
    same("UI/indexed/chr/0", 1);
    CHECK(value(&reads_worker) == 4 && value(&reads_mine) == 1);

    /* being read: waited for, whole; the file's next sheet, not begun, is the frame's to read */
    hold(1);
    khdays_sheets_ahead_loaded("UI/slow");
    until(&reads_worker, 5);
    same("UI/slow/chr/1", 0);
    CHECK(value(&reads_mine) == 2);
    pthread_create(&t, NULL, release_soon, NULL);
    same("UI/slow/chr/0", 0);
    pthread_join(t, NULL);
    CHECK(value(&reads_mine) == 2);

    /* no mod has it; a file that cannot be read says why */
    khdays_sheets_ahead_loaded("UI/none");
    khdays_sheets_ahead_loaded("UI/broken");
    usleep(30000);
    CHECK(!khdays_sheets_ahead_picture("UI/none/chr/0", &p) && p.path[0] == '\0' && p.texels == NULL);
    CHECK(!khdays_sheets_ahead_picture("UI/broken/chr/0", &p) && p.path[0] != '\0' && strcmp(p.error, "bad file") == 0);
    CHECK(value(&reads_worker) == 5); /* slow/chr/1 was the frame's: not read again */

    /* the field's HUD brings its pause screen and the results' sheets, once */
    khdays_sheets_ahead_loaded("UI/btl/main.p2@200");
    khdays_sheets_ahead_loaded("UI/btl/main.p2@400");
    until(&reads_worker, 15);
    usleep(20000);
    CHECK(value(&listed_pause) == 1 && value(&listed_results) == 2 && value(&reads_worker) == 15);
    same("gameover/gameoverbg_en.pbg.z/chr/0", 0);
    same("gameover/gameoverbg_en.pbg.z/chr/1", 0);
    /* and the first menu after the mods are listed brings the HUD's own, once */
    indexed = 1;
    khdays_sheets_ahead_loaded("UI/btl/main.p2@400");
    khdays_sheets_ahead_loaded("UI/btl/main.p2@400");
    until(&reads_worker, 16);
    usleep(20000);
    CHECK(value(&listed_results) == 3 && value(&reads_worker) == 16);
    same("UI/btl/main.p2#1/chr/0", 0);
    same("pause/pausebg_en.pbg.z/chr/0", 0);
    same("UI/srslt/res.p2#1/chr/0", 0); /* the results', of the game's own files and of the language's */
    same("UI/srslt/res_en.p2#1/chr/0", 0);
    CHECK(value(&reads_mine) == 2);

    /* the bytes kept: 2 MB pictures (5 MB allowed here, a little held already) stop being read, the frame reads them */
    khdays_sheets_ahead_loaded("UI/big1");
    khdays_sheets_ahead_loaded("UI/big2");
    for (int i = 0; i < 100 && value(&reads_worker) < 20; ++i) {
        usleep(20000);
    }
    CHECK(value(&reads_worker) == 19);
    same("UI/big2/chr/1", 0);
    CHECK(value(&reads_mine) == 3);

    /* the host closes with a read under way; asks after it are the caller's */
    khdays_sheets_ahead_loaded("UI/late");
    khdays_sheets_ahead_stop();
    same("UI/late/chr/0", 0);
    same("UI/after/chr/0", 0);
    khdays_sheets_ahead_loaded("UI/after");
    printf(failures ? "sheets_ahead_test: %d FAILED\n" : "sheets_ahead_test: PASS\n", failures);
    return failures != 0;
}
