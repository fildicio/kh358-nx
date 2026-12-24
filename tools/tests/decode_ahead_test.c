/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* DECODE_AHEAD's host test (tools/tests/decode_ahead_test.sh): the mod's HD pictures decoded at
 * a texture file's load must reach the first draw byte for byte as the on-demand decode would
 * (the same khdays_png_read of the same path, png_io.c's kept picture), and:
 *   - the picture is decoded at the warm (before the file can change on disk), not at first draw;
 *   - past decode_ahead_mb the picture is left to its first draw (the cap is never exceeded);
 *   - with decode_ahead off nothing runs (byte for byte today);
 *   - a file's names are queued once;
 *   - the REAL name forms are warmed (cases 6-7): a packed entry's label ("...#3"), "/tex/", the
 *     mod's "@<palette>" PNG (the dump's form, replacement_for's first try) and the plain fallback.
 * The -DDECODE_AHEAD_SABOTAGE build of decode_ahead.cpp queues the pictures under their relative
 * names, so khdays_png_read of the resolved path takes nothing and decodes at first draw: case 2
 * FAILs, exit 1. The -DDECODE_AHEAD_NAMES_SABOTAGE build warms the palette-free form only (the
 * name-form mismatch the hardware run showed): case 6 FAILs, exit 1. Expects nothing of the
 * environment but cc/c++.     tools/tests/decode_ahead_test.c */
#include "../../port/runtime/mods/decode_ahead.h"
#include "../../port/host/render/png_io.h"
#include "decode_ahead_stub/stb_image.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;

static void check(int ok, const char *what)
{
    printf("%s: %s\n", ok ? "pass" : "FAIL", what);
    if (!ok)
        ++failures;
}

/* --- the environment the test drives (the stubs the lever's code takes for the world) ------- */

static char root[512]; /* the fixtures' directory: khdays_mods_find resolves under it */
static const char *names[8]; /* what khdays_names_file_textures gives for any file */
static const char *pnames[8]; /* what khdays_names_file_palettes gives for any file (the "@..." suffixes) */
static int names_calls; /* how often the file's names were asked (case 5) */
static int on = 1; /* khdays_switch_decode_ahead_on's answer */
static int mb = 16; /* khdays_switch_decode_ahead_mb's answer */
static int setting = 1; /* khdays_switch_decode_ahead_setting's answer (0: the lever is off) */

int khdays_switch_decode_ahead_on(void) { return on; }
int khdays_switch_decode_ahead_mb(void) { return mb; }
int khdays_switch_decode_ahead_setting(void) { return setting; }
int khdays_textures_hd(void) { return 1; }
unsigned long long khdays_stall_part_now(void) { return 0; } /* stall_parts.h: times only */
void khdays_stall_part_add(int part, unsigned long long since) { (void)part; (void)since; }

int khdays_mods_find(const char *relative, char *path, int size)
{
    const char *at = strncmp(relative, "graphics/", 9) == 0 ? relative + 9 : relative;
    snprintf(path, (size_t)size, "%s/%s", root, at);
    return access(path, F_OK) == 0;
}

int khdays_names_file_textures(const char *file, void (*each)(void *ctx, const char *name), void *ctx)
{
    int given = 0;
    (void)file;
    ++names_calls;
    for (const char **p = names; *p != NULL; ++p) {
        each(ctx, *p);
        ++given;
    }
    return given;
}

int khdays_names_file_palettes(const char *file, void (*each)(void *ctx, const char *name), void *ctx)
{
    int given = 0;
    (void)file;
    for (const char **p = pnames; *p != NULL; ++p) {
        each(ctx, *p);
        ++given;
    }
    return given;
}

/* png_io.c's SDL shims (port/host/switch/include/SDL3/SDL.h's decls): its kept list's lock is a
 * real one (the decode worker and the test's reads are two threads) */
static pthread_mutex_t spin = PTHREAD_MUTEX_INITIALIZER;
void SDL_LockSpinlock(int *spinlock) { (void)spinlock; pthread_mutex_lock(&spin); }
void SDL_UnlockSpinlock(int *spinlock) { (void)spinlock; pthread_mutex_unlock(&spin); }
void *SDL_malloc(size_t size) { return malloc(size); }
void SDL_free(void *memory) { free(memory); }
void *SDL_LoadFile(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    long n;
    void *data;
    if (f == NULL)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = malloc(n > 0 ? (size_t)n : 1);
    if (data == NULL || fread(data, 1, (size_t)n, f) != (size_t)n) {
        free(data);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *size = (size_t)n;
    return data;
}
int SDL_SaveFile(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    int ok;
    if (f == NULL)
        return 0;
    ok = fwrite(data, 1, size, f) == size;
    fclose(f);
    return ok;
}

/* --- the fixtures: PNGs through png_io's own writer (the stub codec's one byte per pixel) ---- */

static void make_png(const char *name, int w, int h, int seed)
{
    char path[600];
    unsigned char *rgba = (unsigned char *)malloc((size_t)w * h * 4);
    const char *why;
    snprintf(path, sizeof(path), "%s/%s", root, name);
    {
        char dir[600];
        snprintf(dir, sizeof(dir), "%s/%s", root, name);
        for (char *slash = dir + strlen(root) + 1; (slash = strchr(slash, '/')) != NULL; ++slash) {
            /* the fixture's directories (the stub khdays_mods_find resolves under root) */
            *slash = '\0';
            mkdir(dir, 0777);
            *slash = '/';
        }
    }
    for (int i = 0; i < w * h; ++i) {
        rgba[(size_t)i * 4] = (unsigned char)((i * 31 + seed) & 0xff);
        rgba[(size_t)i * 4 + 1] = 0;
        rgba[(size_t)i * 4 + 2] = 0;
        rgba[(size_t)i * 4 + 3] = 255;
    }
    why = khdays_png_write(path, rgba, w, h);
    if (why != NULL) {
        fprintf(stderr, "decode_ahead_test: %s cannot be written (%s)\n", path, why);
        exit(1);
    }
    free(rgba);
}

/* what a decode of a fixture made with `seed` must give (the stub codec's rule, stb_image.h) */
static unsigned char *expected(int w, int h, int seed)
{
    unsigned char *out = (unsigned char *)malloc((size_t)w * h * 4);
    for (int i = 0; i < w * h; ++i) {
        unsigned char rgba[4];
        stbi_stub_pixel((unsigned char)((i * 31 + seed) & 0xff), rgba);
        memcpy(out + (size_t)i * 4, rgba, 4);
    }
    return out;
}

static void overwrite(const char *name, int w, int h, int seed)
{
    make_png(name, w, h, seed);
}

static unsigned char *read_png(const char *name, int *w, int *h)
{
    char path[600];
    const char *error = NULL;
    snprintf(path, sizeof(path), "%s/%s", root, name);
    return khdays_png_read(path, w, h, &error);
}

int main(void)
{
    char dir[512];
    unsigned char *want, *got;
    int w, h;

    snprintf(dir, sizeof(dir), "%s/decode_ahead_fixtures", getenv("TMPDIR") != NULL ? getenv("TMPDIR") : "/tmp");
    snprintf(root, sizeof(root), "%s", dir);
    mkdir(root, 0777);

    /* case 1: the decoded data byte-identical to the on-demand decode */
    names[0] = "lab/tex/t1";
    names[1] = NULL;
    make_png("lab/tex/t1.png", 40, 24, 11);
    khdays_decode_ahead_file("fileA");
    khdays_decode_ahead_flush();
    got = read_png("lab/tex/t1.png", &w, &h);
    want = expected(40, 24, 11);
    check(got != NULL && w == 40 && h == 24 && memcmp(got, want, 40 * 24 * 4) == 0,
          "the warm decode is byte-identical to the on-demand decode of the same file");
    free(got);
    {
        /* the reference: the same picture decoded on demand under another name */
        char ref[600];
        const char *error = NULL;
        make_png("ref/t1_same.png", 40, 24, 11);
        snprintf(ref, sizeof(ref), "%s/ref/t1_same.png", root);
        got = khdays_png_read(ref, &w, &h, &error);
        check(got != NULL && memcmp(got, want, 40 * 24 * 4) == 0, "the reference decode matches too");
        free(got);
    }
    free(want);

    /* case 2: decoded at the warm, so the first draw takes those bytes even after the file
     * changed on disk (the sabotage build FAILs here) */
    names[0] = "lab/tex/t2";
    names[1] = NULL;
    make_png("lab/tex/t2.png", 16, 16, 22);
    khdays_decode_ahead_file("fileB");
    khdays_decode_ahead_flush();
    overwrite("lab/tex/t2.png", 16, 16, 99); /* the file changes after the warm */
    got = read_png("lab/tex/t2.png", &w, &h);
    want = expected(16, 16, 22);
    check(got != NULL && memcmp(got, want, 16 * 16 * 4) == 0,
          "the first draw takes the bytes decoded at the warm (not a decode of the changed file)");
    free(got);
    free(want);

    /* case 3: past decode_ahead_mb the picture is left to its first draw (the cap is never
     * exceeded): 4 MB of picture with a 1 MB budget */
    mb = 1;
    names[0] = "lab/tex/t3";
    names[1] = NULL;
    make_png("lab/tex/t3.png", 1024, 1024, 33);
    khdays_decode_ahead_file("fileC");
    khdays_decode_ahead_flush();
    overwrite("lab/tex/t3.png", 1024, 1024, 77);
    got = read_png("lab/tex/t3.png", &w, &h);
    want = expected(1024, 1024, 77);
    check(got != NULL && memcmp(got, want, (size_t)1024 * 1024 * 4) == 0,
          "a picture past the cap decodes at its first draw (the new file's bytes)");
    free(got);
    free(want);
    mb = 16;

    /* case 4: with decode_ahead off nothing runs (byte for byte today) */
    setting = 0;
    on = 0;
    names[0] = "lab/tex/t4";
    names[1] = NULL;
    make_png("lab/tex/t4.png", 16, 16, 44);
    khdays_decode_ahead_file("fileD");
    khdays_decode_ahead_flush();
    overwrite("lab/tex/t4.png", 16, 16, 88);
    got = read_png("lab/tex/t4.png", &w, &h);
    want = expected(16, 16, 88);
    check(got != NULL && memcmp(got, want, 16 * 16 * 4) == 0,
          "with the lever off nothing is decoded ahead (the first draw decodes as before)");
    free(got);
    free(want);
    setting = 1;
    on = 1;

    /* case 5: a file's names are queued once */
    names[0] = "lab/tex/t5";
    names[1] = NULL;
    make_png("lab/tex/t5.png", 8, 8, 55);
    names_calls = 0;
    khdays_decode_ahead_file("fileE");
    khdays_decode_ahead_flush();
    khdays_decode_ahead_file("fileE");
    khdays_decode_ahead_flush();
    check(names_calls == 1, "a file's textures are enumerated once (no repeat decode)");

    /* case 6: the REAL name forms -- a packed entry's label ("...#3"), /tex/, and the mod's PNG
     * under its palette-suffixed name ("...@PAL1.png"): the form the dump writes and textures.c's
     * replacement_for asks FIRST. The -DDECODE_AHEAD_NAMES_SABOTAGE build (the palette-free form
     * only, the old name-form mismatch) leaves it to its first draw: FAILs here. */
    names[0] = "mi/wd/wd_tt#3/tex/Wall";
    names[1] = NULL;
    pnames[0] = "PAL1";
    pnames[1] = NULL;
    make_png("mi/wd/wd_tt#3/tex/Wall@PAL1.png", 24, 16, 66);
    khdays_decode_ahead_file("fileF");
    khdays_decode_ahead_flush();
    overwrite("mi/wd/wd_tt#3/tex/Wall@PAL1.png", 24, 16, 77);
    got = read_png("mi/wd/wd_tt#3/tex/Wall@PAL1.png", &w, &h);
    want = expected(24, 16, 66);
    check(got != NULL && w == 24 && h == 16 && memcmp(got, want, 24 * 16 * 4) == 0,
          "a palette-suffixed PNG (the dump's form, replacement_for's first try) is warmed");
    free(got);
    free(want);

    /* case 7: both forms of one texture, both warmed -- the fallback name serves the palettes
     * that have no "@..." art of their own */
    names[0] = "mi/wd/wd_tt#3/tex/Door";
    names[1] = NULL;
    pnames[0] = "PAL1";
    pnames[1] = NULL;
    make_png("mi/wd/wd_tt#3/tex/Door@PAL1.png", 8, 8, 12);
    make_png("mi/wd/wd_tt#3/tex/Door.png", 8, 8, 13);
    khdays_decode_ahead_file("fileG");
    khdays_decode_ahead_flush();
    overwrite("mi/wd/wd_tt#3/tex/Door@PAL1.png", 8, 8, 81);
    overwrite("mi/wd/wd_tt#3/tex/Door.png", 8, 8, 82);
    got = read_png("mi/wd/wd_tt#3/tex/Door@PAL1.png", &w, &h);
    want = expected(8, 8, 12);
    check(got != NULL && memcmp(got, want, 8 * 8 * 4) == 0,
          "the palette-suffixed form is warmed even when the fallback exists too");
    free(got);
    free(want);
    got = read_png("mi/wd/wd_tt#3/tex/Door.png", &w, &h);
    want = expected(8, 8, 13);
    check(got != NULL && memcmp(got, want, 8 * 8 * 4) == 0,
          "the fallback form is warmed alongside it (other palettes draw from it)");
    free(got);
    free(want);
    pnames[0] = NULL;

    if (failures != 0) {
        printf("decode_ahead_test: %d FAIL\n", failures);
        return 1;
    }
    printf("decode_ahead_test: PASS\n");
    return 0;
}
