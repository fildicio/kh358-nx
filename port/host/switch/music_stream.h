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
 * the device's, as on the PC); a ring that runs dry plays silence until its feed fills it again. */
void khdays_music_stream_mix(int16_t *out, int frames);

#ifdef __cplusplus
}
#endif

#endif
