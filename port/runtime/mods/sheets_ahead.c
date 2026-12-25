/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The mods' HD 2D sheets read ahead of their first showing (sheets_ahead.h). */
#include "sheets_ahead.h"

#include "names.h"
#include "../core/rom.h"
#include "../../host/render/png_io.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* `name`'s picture found, read and widened to a word a texel. Any thread. */
static int picture_read(const char *name, KhdaysSheetPicture *out)
{
    char relative[200];
    uint8_t *pixels;
    memset(out, 0, sizeof(*out));
    snprintf(relative, sizeof(relative), "graphics/%s.png", name);
    if (!khdays_mods_find(relative, out->path, sizeof(out->path))) {
        out->path[0] = '\0';
        return 0;
    }
    pixels = khdays_png_read_indexed(out->path, &out->width, &out->height, NULL, &out->error);
    out->indexed = pixels != NULL;
    if (pixels == NULL && out->error != NULL && strcmp(out->error, "not indexed") == 0) {
        pixels = khdays_png_read(out->path, &out->width, &out->height, &out->error);
    }
    if (pixels == NULL) {
        out->error = out->error != NULL ? out->error : "unknown";
        return 0;
    }
    out->error = NULL;
    {
        const size_t texels = (size_t)out->width * (size_t)out->height;
        out->texels = (uint32_t *)malloc(texels * 4u);
        if (out->texels == NULL) {
            out->error = "no memory";
        } else if (out->indexed) {
            for (size_t i = 0; i < texels; ++i) {
                out->texels[i] = pixels[i];
            }
        } else {
            memcpy(out->texels, pixels, texels * 4u);
        }
    }
    khdays_png_free(pixels);
    return out->texels != NULL;
}

#if defined(KHDAYS_SWITCH) || defined(SHEETS_AHEAD_TEST)
#include "textures.h"
#include "../../host/screens/ui_text.h"
#include <pthread.h>
#include <time.h>

int khdays_switch_sheets_ahead(void); /* profile_switch.c: settings.ini sheets_ahead */
int khdays_switch_sys_pin(int core, const char *who);
int khdays_settings_game_language(void);
int khdays_mods_indexed(void); /* rom.cpp: the mods' folders all listed */
void log_present(const char *format, ...);

enum { FILES = 64, NAME = 160 };
/* Pictures read and not shown yet: no more are read past this (a sheet is 3 to 12 MB; the HUD's, the pause's and the
 * results' together are some 55, the first HUD's own 20). */
#ifndef SHEETS_AHEAD_BYTES
#define SHEETS_AHEAD_BYTES (96u << 20)
#endif

enum { READING, READY };
typedef struct Ahead {
    struct Ahead *next;
    int state;
    char name[NAME];
    KhdaysSheetPicture picture;
    double ms; /* its read */
} Ahead;

/* All under `lock`, a leaf: nothing is read from the card, and no other lock taken, while it is held. */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t files_came = PTHREAD_COND_INITIALIZER, picture_done = PTHREAD_COND_INITIALIZER;
static pthread_t worker;
static int worker_state; /* 0 not started, 1 running, -1 stopped or never made */
static char files[FILES][NAME];
static unsigned files_in, files_out;
static Ahead *aheads; /* being read, or ready and not taken */
static size_t ready_bytes;
static char (*shown)[NAME]; /* the sheets asked for already: tiles2d.c asks once each, so none is read again */
static int nshown, cap_shown;

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

static Ahead **find(const char *name)
{
    Ahead **at = &aheads;
    while (*at != NULL && strcmp((*at)->name, name) != 0) {
        at = &(*at)->next;
    }
    return at;
}

static int was_shown(const char *name)
{
    for (int i = 0; i < nshown; ++i) {
        if (strcmp(shown[i], name) == 0) {
            return 1;
        }
    }
    return 0;
}

/* The worker: one sheet of a file that came. */
static void sheet_ahead(void *ctx, const char *name)
{
    Ahead *a;
    double from;
    (void)ctx;
    if (strlen(name) >= NAME || (a = (Ahead *)calloc(1, sizeof(*a))) == NULL) {
        return;
    }
    snprintf(a->name, sizeof(a->name), "%s", name);
    a->state = READING;
    pthread_mutex_lock(&lock);
    if (worker_state != 1 || *find(name) != NULL || was_shown(name) || ready_bytes >= SHEETS_AHEAD_BYTES) {
        pthread_mutex_unlock(&lock);
        free(a);
        return;
    }
    a->next = aheads;
    aheads = a;
    pthread_mutex_unlock(&lock);
    from = now_ms();
    picture_read(name, &a->picture); /* `a` stays the worker's until it is READY: the taker waits */
    pthread_mutex_lock(&lock);
    a->ms = now_ms() - from;
    a->state = READY; /* with no texels too: no mod has it, which the frame need not look for again */
    if (a->picture.texels != NULL) {
        ready_bytes += (size_t)a->picture.width * (size_t)a->picture.height * 4u;
    }
    pthread_cond_broadcast(&picture_done);
    pthread_mutex_unlock(&lock);
}

static void *worker_main(void *arg)
{
    (void)arg;
    khdays_switch_sys_pin(2, "the 2D sheets' read-ahead");
    pthread_mutex_lock(&lock);
    while (worker_state == 1) {
        char file[NAME];
        if (files_in == files_out) {
            pthread_cond_wait(&files_came, &lock);
            continue;
        }
        memcpy(file, files[files_out++ % FILES], sizeof(file));
        pthread_mutex_unlock(&lock);
        if (file[0] == '*') {
            khdays_names_archive_sheets(file + 1, sheet_ahead, NULL);
        } else {
            khdays_names_file_sheets(file, sheet_ahead, NULL);
        }
        pthread_mutex_lock(&lock);
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}

static void file_came(const char *file) /* `lock` held */
{
    for (unsigned i = files_out; i != files_in; ++i) {
        if (strcmp(files[i % FILES], file) == 0) {
            return;
        }
    }
    if (files_in - files_out < FILES && strlen(file) < NAME) { /* full: its first showing reads it */
        snprintf(files[files_in++ % FILES], NAME, "%s", file);
    }
}

void khdays_sheets_ahead_loaded(const char *file)
{
    const int ui = strncmp(file, "UI/", 3) == 0;
    if ((!ui && strncmp(file, "pause/", 6) != 0) || !khdays_switch_sheets_ahead() || !khdays_textures_hd()) {
        return;
    }
    pthread_mutex_lock(&lock);
    if (worker_state == 0) {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 512 * 1024);
        worker_state = 1;
        if (pthread_create(&worker, &attr, worker_main, NULL) != 0) {
            worker_state = -1;
        }
        pthread_attr_destroy(&attr);
    }
    if (worker_state == 1) {
        file_came(file);
        {
            /* the field's HUD: read from the menus before the first field on, 0.24 s of its first frames (25 Dec) */
            static int asked;
            if (!asked && khdays_mods_indexed()) {
                asked = 1;
                file_came("*UI/btl/main.p2");
            }
        }
        if (strncmp(file, "UI/btl/", 7) == 0) {
            /* the field's HUD: its pause screen is loaded and shown in the same moment, so it is read from here on */
            static int asked;
            const char *language = khdays_language_code(khdays_settings_game_language());
            if (!asked && language != NULL && language[0] != '\0') {
                char pause[NAME];
                asked = 1;
                snprintf(pause, sizeof(pause), "pause/pausebg_%s.pbg.z", language);
                file_came(pause);
                /* and the mission's results: loaded 45 ms before they show, 0.3 s of pictures (24 Dec) */
                file_came("*UI/srslt/res.p2");
                snprintf(pause, sizeof(pause), "*UI/srslt/res_%s.p2", language);
                file_came(pause);
                snprintf(pause, sizeof(pause), "gameover/gameoverbg_%s.pbg.z", language);
                file_came(pause); /* 90 ms at a defeat (25 Dec) */
            }
        }
        pthread_cond_signal(&files_came);
    }
    pthread_mutex_unlock(&lock);
}

int khdays_sheets_ahead_picture(const char *name, KhdaysSheetPicture *out)
{
    Ahead **at, *a = NULL;
    double waited = 0.0;
    pthread_mutex_lock(&lock);
    if (!was_shown(name)) {
        if (nshown == cap_shown) {
            const int cap = cap_shown ? cap_shown * 2 : 64;
            void *grown = realloc(shown, (size_t)cap * sizeof(*shown));
            if (grown != NULL) {
                shown = (char(*)[NAME])grown;
                cap_shown = cap;
            }
        }
        if (nshown < cap_shown) {
            snprintf(shown[nshown++], NAME, "%s", name);
        }
    }
    if (*find(name) != NULL && (*find(name))->state == READING) {
        const double from = now_ms();
        while (*(at = find(name)) != NULL && (*at)->state == READING) {
            pthread_cond_wait(&picture_done, &lock);
        }
        waited = now_ms() - from;
    }
    at = find(name);
    if (*at != NULL) {
        a = *at;
        *at = a->next;
        if (a->picture.texels != NULL) {
            ready_bytes -= (size_t)a->picture.width * (size_t)a->picture.height * 4u;
        }
    }
    pthread_mutex_unlock(&lock);
    if (a == NULL) {
        const double from = now_ms();
        const int got = picture_read(name, out);
        if (got) {
            log_present("sheets: %s (%dx%d) read by the frame that shows it: %.1f ms", name, out->width, out->height,
                        now_ms() - from);
        }
        return got;
    }
    *out = a->picture;
    if (out->texels != NULL) {
        log_present("sheets: %s (%dx%d) read ahead in %.1f ms, the frame waited %.1f", name, out->width, out->height,
                    a->ms, waited);
    }
    free(a);
    return out->texels != NULL;
}

void khdays_sheets_ahead_stop(void)
{
    int joined;
    pthread_mutex_lock(&lock);
    joined = worker_state == 1;
    worker_state = -1;
    pthread_cond_signal(&files_came);
    pthread_mutex_unlock(&lock);
    if (joined) {
        pthread_join(worker, NULL); /* the read it is in is finished first, so no frame waits for ever */
    }
}
#else
void khdays_sheets_ahead_loaded(const char *file) { (void)file; }
int khdays_sheets_ahead_picture(const char *name, KhdaysSheetPicture *out) { return picture_read(name, out); }
void khdays_sheets_ahead_stop(void) {}
#endif
