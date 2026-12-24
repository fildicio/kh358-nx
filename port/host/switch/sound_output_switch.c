/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The sound output on the Switch (sound_output.h): the sound thread runs the sound bridge up to
 * the DS clock every millisecond (as the PC's does), and what it makes goes to the audio output
 * service (audout: PCM16 stereo at 48000). The DS's mixer makes 32728 Hz, so a linear resample
 * covers both that and the clock's rate (the PC's SDL stream does the same with its frequency
 * ratio). A lead of silence ahead as on the PC; the sound itself never waits on the queue. */
#include "../app/sound_output.h"
#include "../app/host.h"
#include "../app/profile.h" /* struct KhdaysSound (the volumes), as the PC's sound_output.c has it */
#include "../movies/movie_hd.h"
#include "../movies/theater_music.h"
#include "../../runtime/core/clock.h"
#include "../../runtime/sound/sound.h"
#include "../../runtime/sound/sound_bridge.h"

#include "switch_sys.h"
#include "movie_hd_switch.h"
#include "menu_cue_mix.h"
#include "music_stream.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>

/* present_deko3d.cpp's channel to the SD (extern "C" there): the sound's health beside the
 * game's, one line every few seconds of the thread's run. */
void log_present(const char *format, ...);

#define LEAD_MS 30    /* how much sound the queue keeps ahead of the device */
#define BUFFER_MS 5   /* each audout buffer's span */
#define BUFFERS 8     /* how many are in flight */
#define OUT_RATE 48000
#define OUT_SAMPLES (OUT_RATE * BUFFER_MS / 1000) /* stereo frames in one buffer */
#define PAGE_SAMPLES (0x1000 / (int)sizeof(int16_t)) /* a whole audout page: what buffer_size names */

static atomic_int paused;
static atomic_int muted;
static atomic_int closing;

/* The samples the bridge made, handed over by khdays_host_audio. */
static pthread_mutex_t ring_lock = PTHREAD_MUTEX_INITIALIZER;
static int16_t ring[OUT_SAMPLES * BUFFERS * 2];
static unsigned ring_read, ring_write; /* stereo frames: the ring holds one less than its room */

/* The ring's whole-life counts, for the SD's health line: what went in and what came out
 * (a gap that grows is the two rates disagreeing, which the ring's fill alone can hide),
 * what a full ring had to drop, and how often the resampler ran out of held samples (the
 * music's gaps: a starved pass plays silence where a note should be). */
static unsigned made_count, took_count, dropped_put, starved_head, starved_tail;

/* The loudest sample the passes since the last health line made (the sound thread's own): a line
 * that says peak 0 while the game plays is the mix itself silent -- the driver never given any
 * work -- and one with a peak, unheard, is the device's route or volume instead. */
static unsigned window_peak;

static void ring_put(const int16_t *frames, int count)
{
    pthread_mutex_lock(&ring_lock);
    for (int i = 0; i < count; ++i) {
        const unsigned next = (ring_write + 1) % (unsigned)(OUT_SAMPLES * BUFFERS);
        if (next == ring_read) {
            dropped_put += (unsigned)(count - i);
            break; /* full: the feeder is behind (it never is); the oldest is dropped */
        }
        ring[ring_write * 2] = frames[i * 2];
        ring[ring_write * 2 + 1] = frames[i * 2 + 1];
        ring_write = next;
    }
    made_count += (unsigned)count;
    pthread_mutex_unlock(&ring_lock);
}

static int ring_take(int16_t *out, int count)
{
    int taken = 0;
    pthread_mutex_lock(&ring_lock);
    while (taken < count && ring_read != ring_write) {
        out[taken * 2] = ring[ring_read * 2];
        out[taken * 2 + 1] = ring[ring_read * 2 + 1];
        ring_read = (ring_read + 1) % (unsigned)(OUT_SAMPLES * BUFFERS);
        ++taken;
    }
    took_count += (unsigned)taken;
    pthread_mutex_unlock(&ring_lock);
    return taken;
}

void khdays_host_audio(const int16_t *frames, int count)
{
    if (atomic_load_explicit(&paused, memory_order_relaxed)) {
        return;
    }
    ring_put(frames, count);
}

void khdays_host_audio_float(const float *frames, int count)
{
    int16_t made[256];
    int at = 0;
    while (at < count) {
        const int piece = count - at < 128 ? count - at : 128;
        for (int i = 0; i < piece * 2; ++i) {
            const float v = frames[at * 2 + i];
            made[i] = v <= -1.0f ? -32768 : v >= 1.0f ? 32767 : (int16_t)(v * 32767.0f);
        }
        khdays_host_audio(made, piece);
        at += piece;
    }
}

/* The device's silence, queued ahead as the PC's stream keeps its lead. */
static void put_lead(int buffers)
{
    static const int16_t silence[OUT_SAMPLES * 2] = {0};
    for (int b = 0; b < buffers; ++b) {
        ring_put(silence, OUT_SAMPLES);
    }
}

/* The theater's music's feed threads (music_stream.h) when they start: pinned beside the sound
 * thread on core 2 (HANDOFF "Threads": sound and the compose helper) -- the Ogg decode must not
 * run on the game's core 0, and music_stream.c itself knows no libnx. */
static void music_feed_thread_init(void)
{
    khdays_switch_sys_pin(2, "the music's feed");
}

void khdays_sound_output_open(void)
{
    khdays_music_stream_set_thread_init(music_feed_thread_init);
    khdays_sound_bridge_set_feeder_init(music_feed_thread_init); /* the music streams' file reads: off the sound thread */
    /* the device is opened by khdays_host_sound_start's thread */
}

void khdays_sound_output_set(const struct KhdaysSound *settings)
{
    /* The volumes, as the PC's sound_output.c sets them: the game's four categories (sound_bridge),
     * and the HD media's own gains beside them -- an HD video's is the master volume times the
     * movies', a monologue's voice the voices', and the theater's music the music's. The Switch has
     * no volume settings yet (devices_switch.c: everything at full), so nothing calls this; it is
     * here so the categories are in force when it does. */
    khdays_sound_bridge_set_volumes(settings->volume, settings->music, settings->effects, settings->voices,
                                    settings->movies);
    khdays_hd_set_gain((float)settings->volume / 100.0f * (float)settings->movies / 100.0f);
    khdays_hd_voice_set_gain((float)settings->volume / 100.0f * (float)settings->voices / 100.0f);
    khdays_theater_music_set_gain((float)settings->volume / 100.0f * (float)settings->music / 100.0f);
}

void khdays_sound_output_close(void)
{
    atomic_store(&closing, 1);
}

void khdays_sound_output_pause(int pause)
{
    atomic_store(&paused, pause != 0);
}

void khdays_sound_output_mute(int mute)
{
    atomic_store(&muted, mute != 0);
}

/* The resample of one buffer: from the ring's 32728 Hz at the clock's rate to the device's.
 * The device only ever reads inside what is held: a starved ring (the game is not making sound
 * yet) plays silence for the rest of the buffer and resets the position, and the samples a pass
 * reads past move on. The pass reads `need` samples ahead of the position, the position kept
 * below one whole sample at each pass's start -- a take that filled hold to OUT_SAMPLES let the
 * position run to the end of those instead, left no room to take, and starved every other pass,
 * which played a half of silence each time and dropped what the ring then held back. */
static void resample(int16_t *out)
{
    static int16_t hold[2 * (OUT_SAMPLES * 2) * 2]; /* a pass's whole read, whatever the rate */
    static int held;
    static double position; /* where between held samples the device is, below one whole sample */
    const double step = KHDAYS_SOUND_RATE * khdays_clock_rate() / (double)OUT_RATE;
    const int muted_now = atomic_load_explicit(&muted, memory_order_relaxed);
    const int room = (int)(sizeof(hold) / (2 * sizeof(hold[0])));
    int need;
    if (position >= 1.0) { /* the last pass read past whole samples: off the front */
        const int used = (int)position;
        memmove(hold, hold + used * 2, (size_t)(held - used) * 2 * sizeof(hold[0]));
        held -= used;
        position -= used;
    }
    need = (int)(position + OUT_SAMPLES * step) + 2 - held;
    if (need > room - held) {
        need = room - held;
    }
    if (need > 0) {
        held += ring_take(hold + held * 2, need);
    }
    if (held == 0) {
        ++starved_head; /* the whole pass found nothing: the device's own silence for it */
        memset(out, 0, OUT_SAMPLES * 2 * sizeof(out[0]));
        position = 0.0;
        return;
    }
    for (int i = 0; i < OUT_SAMPLES; ++i) {
        const int whole = (int)position, next = whole + 1;
        const double part = position - whole;
        if (next >= held) {
            /* the ring ran dry mid-pass: the rest is silence, the leftovers forgotten */
            ++starved_tail;
            memset(out + i * 2, 0, (size_t)(OUT_SAMPLES - i) * 2 * sizeof(out[0]));
            position = 0.0;
            held = 0;
            break;
        }
        for (int c = 0; c < 2; ++c) {
            const int a = hold[whole * 2 + c];
            const int b = hold[next * 2 + c];
            const double mixed = a + (b - a) * part;
            const int value = muted_now ? 0 : (int)mixed;
            out[i * 2 + c] = (int16_t)(value < -32768 ? -32768 : value > 32767 ? 32767 : value);
        }
        position += step;
    }
    for (int i = 0; i < OUT_SAMPLES * 2; ++i) {
        const int sample = out[i];
        const unsigned loud = sample < 0 ? -(unsigned)sample : (unsigned)sample;
        if (loud > window_peak) {
            window_peak = loud;
        }
    }
}

/* The sound thread: runs the bridge every millisecond, and keeps the audout queue filled (with
 * KHDAYS_PROFILE reporting once a second, as the PC's does). */
static void *sound_thread(void *unused)
{
    /* One 0x1000-aligned page per buffer: the service wants each sample buffer aligned as the
     * audout.h doc says, and the buffers swap whole -- the resample writes a page's first
     * OUT_SAMPLES stereo frames, the rest is padding. */
    static int16_t frames[BUFFERS][0x1000 / sizeof(int16_t)] __attribute__((aligned(0x1000)));
    int queued = 0, next_buffer = 0;
    khdays_switch_sys_pin(2, "the sound thread");
    /* above the compose helper it shares core 2 with: a picture's half takes tens of ms, the ring holds 40 */
    khdays_switch_sys_raise(2, "the sound thread");
    unsigned passed = 0;
    (void)unused;
    if (!khdays_switch_sys_audout_open()) {
        fprintf(stderr, "host: the audio output would not open: the game runs without sound\n");
        return NULL;
    }
    put_lead(LEAD_MS / BUFFER_MS);
    if (!khdays_switch_sys_audout_start()) {
        fprintf(stderr, "host: the audio output would not start: the game runs without sound\n");
        return NULL;
    }
    /* The audio test, asked of the device before the game ever mixes (sdmc:/switch/khdays/audtest,
     * placed there by hand): one second of a pure 440 Hz at three quarters scale, appended as its
     * own buffers and waited on like any other sound. The game's mix never touches it, so what
     * the speakers say at the next boot names the one at fault: the tone unheard is the route
     * itself (the session open, the service playing, and still nothing out), the tone heard and
     * then silence after it is the mix. The flag is deleted by the one play: the test never
     * speaks again on its own. */
    {
        static const char *const flag = "sdmc:/switch/khdays/audtest";
        FILE *const asked = fopen(flag, "rb");
        if (asked != NULL) {
            int queued_test = 0;
            fclose(asked);
            remove(flag);
            log_present("audtest: a second of 440 Hz asked of the device, the game not mixing yet");
            for (unsigned t = 0; t < OUT_RATE; t += OUT_SAMPLES) {
                for (int i = 0; i < OUT_SAMPLES; ++i) {
                    const double phase =
                        2.0 * 3.14159265358979323846 * 440.0 * (double)(t + (unsigned)i) / OUT_RATE;
                    const int16_t sample = (int16_t)(sin(phase) * 0.75 * 32767.0);
                    frames[next_buffer][i * 2] = sample;
                    frames[next_buffer][i * 2 + 1] = sample;
                }
                memset(frames[next_buffer] + OUT_SAMPLES * 2, 0,
                       (size_t)(PAGE_SAMPLES - OUT_SAMPLES * 2) * sizeof(frames[next_buffer][0]));
                if (queued_test == BUFFERS) {
                    const int freed = khdays_switch_sys_audout_wait(2);
                    queued_test = freed >= queued_test ? 0 : queued_test - freed;
                }
                if (khdays_switch_sys_audout_append(frames[next_buffer],
                                                    OUT_SAMPLES * 2 * sizeof(frames[next_buffer][0]))) {
                    ++queued_test;
                    next_buffer = (next_buffer + 1) % BUFFERS;
                }
            }
        }
    }
    for (;;) {
        if (atomic_load_explicit(&closing, memory_order_relaxed)) {
            break;
        }
        {
            /* The start-up crackle's evidence: the clock is the counter (clock.c), so a burst the ring drops is
             * this thread arriving late, not the clock running ahead. An advance over 20 ms, or a pass that
             * began over 40 ms after the last, is logged with the dropped count: whichever it is names what
             * held this thread (the bridge's lock, or the driver's own SD reads inside the advance). */
            static double last_pass_ms;
            static unsigned told;
            struct timespec t0, t1;
            double began, took;
            clock_gettime(CLOCK_MONOTONIC, &t0);
            khdays_sound_bridge_advance(khdays_clock_cycles());
            clock_gettime(CLOCK_MONOTONIC, &t1);
            began = t0.tv_sec * 1000.0 + t0.tv_nsec / 1e6;
            took = (t1.tv_sec - t0.tv_sec) * 1000.0 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
            if ((took > 20.0 || (last_pass_ms != 0.0 && began - last_pass_ms > 40.0)) && told < 30) {
                ++told;
                log_present("sound: the thread was late: %.1f ms since the last pass, the advance took %.1f ms, "
                            "dropped so far %u", last_pass_ms != 0.0 ? began - last_pass_ms : 0.0, took,
                            dropped_put);
            }
            last_pass_ms = began;
        }
        if (queued == BUFFERS) {
            const int freed = khdays_switch_sys_audout_wait(2);
            if (freed > 0) {
                khdays_hd_sound_freed((unsigned)freed); /* what they held is played: the video's clock reads on */
            }
            queued = freed >= queued ? 0 : queued - freed;
        }
        if (queued < BUFFERS) {
            unsigned movie = 0, voice = 0;
            resample(frames[next_buffer]);
            /* the HD media's sound (movie_hd_switch.c): the video's and a monologue's voice, at the
             * device's own 48 kHz, added where the game's own mix is muted behind a video */
            khdays_hd_sound_mix(frames[next_buffer], OUT_SAMPLES, &movie, &voice);
            /* the port's panels' cues (menu_cue_mix.h): mixed here, the game's mix is held under them */
            khdays_cue_mix(frames[next_buffer], OUT_SAMPLES);
            /* the theater's music over an HD video (movies/theater_music.c, through music_stream.h):
             * its tracks of their own, as the PC's sound_output.c plays them on the SDL device */
            khdays_music_stream_mix(frames[next_buffer], OUT_SAMPLES);
            /* the page's tail is padding: buffer_size names the whole page, and whatever the
             * service makes of it hears silence there, not the pass before */
            memset(frames[next_buffer] + OUT_SAMPLES * 2, 0,
                   (size_t)(PAGE_SAMPLES - OUT_SAMPLES * 2) * sizeof(frames[next_buffer][0]));
            if (khdays_switch_sys_audout_append(frames[next_buffer],
                                                OUT_SAMPLES * 2 * sizeof(frames[next_buffer][0]))) {
                ++queued;
                next_buffer = (next_buffer + 1) % BUFFERS;
                khdays_hd_sound_pushed(movie, voice);
            }
        }
        usleep(1000); /* the bridge's millisecond, as the PC's */
        if (++passed % 3000 == 0) {
            /* the ring's fill (stereo frames of its whole room), the clock's rate, and the
             * flow through it since the last line: a ring that keeps running dry is the game
             * not making sound (its thread busy, its time wrong), a full one with a wrong rate
             * is the sound it makes played at the wrong speed, made against taken is the two
             * rates' drift, and the starved and dropped passes are the music's own gaps. The
             * service's own view follows: playback advanced and appends refused at the device,
             * so a mix with a peak unheard is split between a session the service never plays
             * (its count stands still, its appends fail) and a route past it (all healthy). */
            unsigned long long played = 0;
            unsigned in_flight = 0, fails = 0;
            const unsigned fill =
                (ring_write + OUT_SAMPLES * BUFFERS - ring_read) % (unsigned)(OUT_SAMPLES * BUFFERS);
            khdays_switch_sys_audout_health(&played, &in_flight, &fails);
            log_present("sound: the ring at %u of %d frames, the time at %.3f, made %u took %u, "
                        "dropped %u, starved %u+%u, peak %u, played %llu, held %u, fails %u",
                        fill, OUT_SAMPLES * BUFFERS, khdays_clock_rate(), made_count, took_count,
                        dropped_put, starved_head, starved_tail, window_peak, played, in_flight,
                        fails);
            window_peak = 0;
        }
    }
    return NULL;
}

void khdays_host_sound_start(void)
{
    pthread_t thread;
    if (pthread_create(&thread, NULL, sound_thread, NULL) != 0) {
        fprintf(stderr, "host: no sound thread\n");
        return;
    }
    pthread_detach(thread);
}
