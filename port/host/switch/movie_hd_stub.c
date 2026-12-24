/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* movie_hd.h without an HD video backend: the Switch plays the game's own movies (MobiClip,
 * khdays-mobiclip), as the PC does with [video] movies = ds. Every open fails, and movie_hd.c
 * falls back to the DS's own pictures on its own -- the flag khdays_host_graphics_flags asks
 * for (KHDAYS_HOST_MOVIES_DS). No HD video of the player's is lost: none is read. */
#include "../movies/movie_hd.h"

#include <stdio.h>
#include <string.h>

int khdays_hd_open(const char *path, KhdaysHdInfo *info, char *why, size_t size)
{
    (void)path;
    (void)info;
    snprintf(why, size, "the Switch plays the game's own movies");
    return 0;
}

int khdays_hd_open_part(const char *path, double from, double until, KhdaysHdInfo *info, char *why, size_t size)
{
    return khdays_hd_open(path, info, why, size);
    (void)from;
    (void)until;
}

int khdays_hd_open_begin(const char *path, double from, double until, char *why, size_t size)
{
    (void)path;
    (void)from;
    (void)until;
    snprintf(why, size, "the Switch plays the game's own movies");
    return 0;
}

int khdays_hd_open_poll(KhdaysHdInfo *info, char *why, size_t size)
{
    (void)info;
    snprintf(why, size, "the Switch plays the game's own movies");
    return -1;
}

void khdays_hd_fades(double in, double out)
{
    (void)in;
    (void)out;
}

void khdays_hd_start(void)
{
}

void khdays_hd_pause(int pause)
{
    (void)pause;
}

int khdays_hd_status(char *why, size_t size)
{
    (void)why;
    (void)size;
    return 2; /* no video is open */
}

void khdays_hd_set_gain(float gain)
{
    (void)gain;
}

int khdays_hd_picture_begin(KhdaysHdPicture *picture)
{
    (void)picture;
    return 0;
}

void khdays_hd_picture_done(void)
{
}

int khdays_hd_picture_rgba(uint8_t **rgba, size_t *capacity, int *w, int *h)
{
    (void)rgba;
    (void)capacity;
    (void)w;
    (void)h;
    return 0;
}

void khdays_hd_close(void)
{
}

void khdays_hd_close_scene_end(void)
{
}

void khdays_hd_voice_play(const char *const *paths, int count)
{
    (void)paths;
    (void)count;
}

void khdays_hd_voice_stop(void)
{
}

void khdays_hd_voice_pause(int pause)
{
    (void)pause;
}

void khdays_hd_voice_set_gain(float gain)
{
    (void)gain;
}

int khdays_hd_voice_clock(char *name, size_t size, double *seconds)
{
    (void)name;
    (void)size;
    (void)seconds;
    return 0;
}

int khdays_hd_voice_speaking(void)
{
    return 0;
}
