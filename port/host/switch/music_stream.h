/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The theater's music's streams on the Switch (music_stream.c): the SDL audio streams
 * theater_music.c plays its tracks on (the SDL3 shim's own, SDL3/SDL.h), over the sound thread's
 * mix. Each stream's feed callback decodes its track on a thread of its own into a ring, made
 * 48 kHz stereo as the samples are put in; the sound thread adds what the rings hold to each
 * buffer of the device, as it adds the HD video's own sound (movie_hd_switch.c). Plain C, no
 * libnx: the host test (port/tests/theater_music_test.c) runs it on a Mac or Linux. */
#ifndef KHDAYS_MUSIC_STREAM_H
#define KHDAYS_MUSIC_STREAM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The sound thread (sound_output_switch.c), each buffer for the device: every open stream's
 * sound -- `frames` stereo frames at 48 kHz -- times its gain (SDL_SetAudioStreamGain), added to
 * `out` (PCM16, interleaved) and saturated. A paused stream's ring stands still (its pause is
 * the device's, as on the PC); a ring that runs dry plays silence until its feed fills it again.
 * The sound thread waits for nothing: a stream whose feed is mid-put is skipped for the buffer. */
void khdays_music_stream_mix(int16_t *out, int frames);

/* What the Switch does to a feed thread when it starts -- called at the head of the feed's own
 * thread (sound_output_switch.c pins it to the sound's core: the decode must not run on the
 * game's). Set once at start-up, before any stream is opened. */
void khdays_music_stream_set_thread_init(void (*init)(void));

#ifdef __cplusplus
}
#endif

#endif
