/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The menus' cues on the Switch (menu_cue_switch.cpp): a few voices of 48 kHz stereo PCM the sound thread
 * adds to each audout buffer (sound_output_switch.c), as it adds the HD video's sound: the game's own mix is
 * held while the port's pause panel is open, so the cue cannot go through it. Plain C, no libnx. */
#ifndef KHDAYS_MENU_CUE_MIX_H
#define KHDAYS_MENU_CUE_MIX_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define KHDAYS_CUE_RATE 48000
#define KHDAYS_CUE_VOICES 4 /* as the PC's streams in turn: a cue goes on as the next starts */

/* How many stereo frames `frames` at `rate` make at KHDAYS_CUE_RATE. */
int khdays_cue_resampled_frames(int frames, int rate);

/* `frames` of `channels`-channel PCM at `rate` into `out` (khdays_cue_resampled_frames of them) at
 * KHDAYS_CUE_RATE stereo, linear: a mono source goes to both sides, a third channel on is dropped. */
void khdays_cue_resample(const int16_t *in, int frames, int channels, int rate, int16_t *out);

/* Starts `frames` of 48 kHz stereo at `gain` on the next voice (the oldest's place). The samples are
 * read by the sound thread until they end: they must stay as they are for the program's life. */
void khdays_cue_play(const int16_t *stereo, int frames, float gain);

/* Adds what the voices have to `count` stereo frames of `out`, saturated. Returns how many voices sounded. */
int khdays_cue_mix(int16_t *out, int count);

#ifdef __cplusplus
}
#endif

#endif
