/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The menus' cues' voices (menu_cue_mix.h). The window thread starts them, the sound thread mixes them: a
 * mutex held for a few hundred samples' work keeps the two apart. */
#include "menu_cue_mix.h"

#include <pthread.h>

typedef struct Voice {
    const int16_t *samples; /* stereo; NULL: silent */
    int frames, at;
    float gain;
} Voice;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static Voice voices[KHDAYS_CUE_VOICES];
static int next_voice;

int khdays_cue_resampled_frames(int frames, int rate)
{
    if (frames <= 0 || rate <= 0) {
        return 0;
    }
    return (int)(((long long)frames * KHDAYS_CUE_RATE + rate - 1) / rate);
}

void khdays_cue_resample(const int16_t *in, int frames, int channels, int rate, int16_t *out)
{
    const int count = khdays_cue_resampled_frames(frames, rate);
    const double step = (double)rate / KHDAYS_CUE_RATE;
    for (int i = 0; i < count; ++i) {
        const double position = i * step;
        int whole = (int)position;
        const double part = position - whole;
        int next;
        if (whole > frames - 1) {
            whole = frames - 1;
        }
        next = whole + 1 < frames ? whole + 1 : whole;
        for (int c = 0; c < 2; ++c) {
            const int from = channels > 1 ? c : 0;
            const int a = in[whole * channels + from], b = in[next * channels + from];
            out[i * 2 + c] = (int16_t)(a + (b - a) * part);
        }
    }
}

void khdays_cue_play(const int16_t *stereo, int frames, float gain)
{
    if (stereo == 0 || frames <= 0) {
        return;
    }
    pthread_mutex_lock(&lock);
    voices[next_voice].samples = stereo;
    voices[next_voice].frames = frames;
    voices[next_voice].at = 0;
    voices[next_voice].gain = gain;
    next_voice = (next_voice + 1) % KHDAYS_CUE_VOICES;
    pthread_mutex_unlock(&lock);
}

int khdays_cue_mix(int16_t *out, int count)
{
    int sounded = 0;
    pthread_mutex_lock(&lock);
    for (int v = 0; v < KHDAYS_CUE_VOICES; ++v) {
        sounded += voices[v].samples != 0;
    }
    /* every voice summed first, then saturated once: a loud cue clipped alone must not swallow another */
    for (int i = 0; sounded != 0 && i < count; ++i) {
        for (int c = 0; c < 2; ++c) {
            int value = out[i * 2 + c];
            for (int v = 0; v < KHDAYS_CUE_VOICES; ++v) {
                const Voice *voice = &voices[v];
                if (voice->samples != 0 && voice->at + i < voice->frames) {
                    value += (int)((float)voice->samples[(voice->at + i) * 2 + c] * voice->gain);
                }
            }
            out[i * 2 + c] = (int16_t)(value < -32768 ? -32768 : value > 32767 ? 32767 : value);
        }
    }
    for (int v = 0; v < KHDAYS_CUE_VOICES; ++v) {
        Voice *voice = &voices[v];
        if (voice->samples != 0) {
            voice->at += count;
            if (voice->at >= voice->frames) {
                voice->samples = 0;
            }
        }
    }
    pthread_mutex_unlock(&lock);
    return sounded;
}
