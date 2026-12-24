/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The Switch's HD video backend (host/switch/movie_hd_switch.c) on a Mac or Linux with FFmpeg, on one of
 * the player's files: opened, played to its end at the pace of a 60 Hz display (every picture taken as
 * khdays_hd_picture_begin offers it), it must end within a second of the file's length, or of the part
 * asked for (the third and fourth arguments, from and until in seconds: khdays_hd_open_part), with no
 * picture outside that part, coming up from black over its first half second and going down to it over
 * its last (khdays_hd_fades). The sound has no device here: the backend is asked for the picture alone
 * (KHDAYS_HD_SILENT), and once for the sound too -- which then runs on the counter's clock after its
 * second of hearing nothing (the watchdog). Without the files the plays are skipped.
 *
 *   clang -std=gnu17 -I port/host/switch -I port/host/switch/include \\
 *         port/host/switch/movie_hd_switch.c port/tests/movie_hd_switch_test.c \\
 *         $(pkg-config --cflags --libs libavformat libavcodec libswresample libavutil) -lpthread -lm */
#include "../host/movies/movie_hd.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

void log_present(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    putchar('\n');
}

static double seconds_now(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1.0e9;
}

static void sleep_until(double at)
{
    while (seconds_now() < at) {
        usleep(1000);
    }
}

/* One play-through of `length` seconds (the file's, or its part's). Returns 0 when all its checks hold. */
static int play(const char *path, double from, double until, double length, int silent)
{
    KhdaysHdInfo info;
    KhdaysHdPicture picture;
    char why[320];
    double began, first = -1.0, latest = 0.0, ended_at = -1.0, last_change = 0.0;
    float first_level = -1.0f, last_level = 1.0f, most = 0.0f;
    long pictures = 0, outside = 0;
    int status = 0, fail = 0;
    if (access(path, R_OK) != 0) {
        printf("movie_hd_switch_test: no %s; skipped\n", path);
        return 0;
    }
    if (silent) {
        setenv("KHDAYS_HD_SILENT", "1", 1);
    } else {
        unsetenv("KHDAYS_HD_SILENT");
    }
    khdays_hd_fades(0.5, 0.5);
    if (!khdays_hd_open_part(path, from, until, &info, why, sizeof(why))) {
        printf("movie_hd_switch_test: %s cannot be played: %s\n", path, why);
        return 1;
    }
    printf("movie_hd_switch_test: %s: %dx%d, %.3f frames a second, %d channels at %d Hz%s\n", path, info.width,
           info.height, info.fps, info.channels, info.rate, silent ? ", silent" : "");
    /* before the start the first picture waits: it is offered, and nothing else is */
    if (!khdays_hd_picture_begin(&picture)) {
        printf("movie_hd_switch_test: no first picture before the start\n");
        fail = 1;
    } else {
        first = picture.time;
        first_level = picture.level;
        khdays_hd_picture_done();
        pictures++;
    }
    began = last_change = seconds_now();
    khdays_hd_start();
    for (double at = began; status == 0 && at - began < length + 6.0; at += 1.0 / 60.0) {
        sleep_until(at);
        while (khdays_hd_picture_begin(&picture)) {
            if (picture.time + 0.02 < from || (until > 0.0 && picture.time >= until + 0.02)) {
                outside++;
            }
            if (picture.time > latest) {
                latest = picture.time;
                last_level = picture.level;
                last_change = seconds_now();
            }
            if (picture.level > most) {
                most = picture.level;
            }
            pictures++;
            khdays_hd_picture_done();
        }
        status = khdays_hd_status(why, sizeof(why));
        if (status < 0) {
            printf("movie_hd_switch_test: it failed part-way: %s\n", why);
            fail = 1;
        }
    }
    ended_at = seconds_now();
    if (status != 1) {
        printf("movie_hd_switch_test: it did not end: status %d after %.1f s (the length %.1f s)\n", status,
               ended_at - began, length);
        fail = 1;
    }
    {
        /* the length, less what was played before the start (the first picture's time from the part's);
         * with a sound nobody plays, the counter's clock begins a second late (the watchdog's second of
         * hearing nothing): the play takes a second longer */
        const double expected = length - (from > 0.0 ? first - from : first) + (silent ? 0.0 : 1.0);
        const double taken = last_change - began;
        if (taken < expected - 0.6 || taken > expected + 1.0) {
            printf("movie_hd_switch_test: its last picture came %.2f s into a play of %.2f s\n", taken, expected);
            fail = 1;
        }
    }
    if (outside != 0) {
        printf("movie_hd_switch_test: %ld pictures outside the part [%.2f, %.2f)\n", outside, from, until);
        fail = 1;
    }
    if (first_level > 0.35f || last_level > 0.35f || most < 0.99f) {
        printf("movie_hd_switch_test: its fades: the first picture at %.2f, the last at %.2f, the most %.2f\n",
               first_level, last_level, most);
        fail = 1;
    }
    printf("movie_hd_switch_test: %s%s: %ld pictures, %.2f s to %.2f s of the file, in %.2f s: %s\n", path,
           from > 0.0 || until > 0.0 ? " (a part)" : "", pictures, first, latest, ended_at - began,
           fail ? "FAIL" : "ok");
    khdays_hd_close();
    if (khdays_hd_status(why, sizeof(why)) != 2) {
        printf("movie_hd_switch_test: a closed video is not 'none'\n");
        fail = 1;
    }
    return fail;
}

int main(int argc, char **argv)
{
    const char *const folder = argc > 1 ? argv[1] : "data/cutscenes/cinematics";
    char path[1024];
    int fail = 0;
    snprintf(path, sizeof(path), "%s/hd808.mp4", folder); /* 7.2 s */
    fail |= play(path, 0.0, 0.0, 7.2, 1);
    snprintf(path, sizeof(path), "%s/hd833.mp4", folder); /* its part from 129.4 s to 135.0 s */
    fail |= play(path, 129.4, 135.0, 5.6, 1);
    snprintf(path, sizeof(path), "%s/hd808.mp4", folder);
    fail |= play(path, 0.0, 0.0, 7.2, 0);
    snprintf(path, sizeof(path), "%s/not-there.mp4", folder);
    {
        KhdaysHdInfo info;
        char why[320] = "";
        if (khdays_hd_open(path, &info, why, sizeof(why))) {
            printf("movie_hd_switch_test: a missing file opened\n");
            fail = 1;
        } else if (why[0] == '\0') {
            printf("movie_hd_switch_test: a missing file said nothing\n");
            fail = 1;
        }
    }
    printf("movie_hd_switch_test: %s\n", fail ? "FAIL" : "PASS");
    return fail ? 1 : 0;
}
