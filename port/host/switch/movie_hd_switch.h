/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The HD video backend on the Switch (movie_hd_switch.c): what the sound thread and the presenter use
 * beside host/movies/movie_hd.h, which the backend implements in the PC backend's place. */
#ifndef KHDAYS_MOVIE_HD_SWITCH_H
#define KHDAYS_MOVIE_HD_SWITCH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The sound thread (sound_output_switch.c), each buffer it makes for the device: the HD media's sound --
 * the video's, and a monologue's voice beside it -- `count` stereo frames at 48 kHz, times its gain,
 * added to `out` (PCM16, interleaved; the game's own mix, muted while a video plays). How many frames
 * of each the buffer holds come back in `*movie` and `*voice` (the rest is silence: none plays, its
 * ring ran dry, or it waits for its start). Returns 1 when the buffer holds any of it. */
int khdays_hd_sound_mix(int16_t *out, int count, unsigned *movie, unsigned *voice);

/* The sound thread: the buffer it just gave the device holds `movie` frames of the video's sound and
 * `voice` of a voice's (what khdays_hd_sound_mix said of it), and `n` buffers the device gave back,
 * their sound now played: the video's clock reads the difference. Called for every buffer the device
 * takes, the ones with none of it too, and for every give-back, in order. */
void khdays_hd_sound_pushed(unsigned movie, unsigned voice);
void khdays_hd_sound_freed(unsigned n);

#ifdef __cplusplus
}
#endif

#endif
