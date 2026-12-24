/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The theater's music's streams on the Switch (music_stream.h): theater_music.c's SDL audio
 * streams (the SDL3 shim's own, SDL3/SDL.h) over the sound thread's mix -- as the PC's are over
 * an SDL audio device. Each stream: the feed callback on a thread of its own (it decodes Ogg
 * Vorbis through stb_vorbis, which the sound thread must never wait on), a ring of the device's
 * 48 kHz stereo floats, and the linear resample to them as the samples are put in (the same
 * resample the game's own mix takes: sound_output_switch.c). The gain set with
 * SDL_SetAudioStreamGain is applied at the mix, so a volume ramp goes as it is told, when told. */
#include "music_stream.h"

#include <SDL3/SDL.h>

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define STREAM_RATE 48000      /* the device's rate: what the rings hold */
#define RING_FRAMES 32768      /* one ring's stereo frames (0.7 s): the reservoir the mix drains */
#define FEED_ROOM 4096         /* the room a stream wants before its feed is called at all */
#define FEED_KEEP 2048         /* ...of which a chunk's share is kept back (the feed's overshoot, below) */
#define FEED_CHUNK_FRAMES 1024 /* theater_music.c decodes a chunk at a time and may overshoot its
                                * `additional` by nearly one chunk: the keep covers it at any rate */

struct SDL_AudioStream {
    pthread_mutex_t lock;
    pthread_cond_t wake; /* the feed's thread waits in it for room or a resume */
    SDL_AudioStreamCallback callback;
    void *userdata;
    int channels; /* what the feed puts in (1 or 2; a third channel is dropped) */
    double step;  /* its frames for one of the ring's */
    /* the resample: the stereo frames the next put continues from (at most two), and where
     * between the window's frames the ring stands */
    float carry[2][2];
    int carried;
    double position;
    float *scratch;    /* a put's frames, as stereo: the window is the carry and these */
    int scratch_room;  /* stereo frames it holds */
    float ring[RING_FRAMES * 2];
    unsigned write, read; /* stereo frames, wrapped on RING_FRAMES */
    _Atomic float gain;   /* the sound thread's read of it: cheap and never behind a lock */
    int paused;
    int quit; /* SDL_DestroyAudioStream: the feed's thread ends */
    pthread_t feeder;
    int feeder_up;
    unsigned long long dropped; /* frames a put found no room for (the feed asked too much) */
};

/* What the Switch does to a feed thread when it starts (sound_output_switch.c: pinned to the
 * sound's core): the Switch's own choice, held here so this file knows no libnx. Set once at
 * start-up, before any stream is opened. */
static void (*feed_thread_init)(void);

void khdays_music_stream_set_thread_init(void (*init)(void))
{
    feed_thread_init = init;
}

/* Every open stream, as the mix walks them (a handful; opened and destroyed with the videos). */
static pthread_mutex_t streams_lock = PTHREAD_MUTEX_INITIALIZER;
static SDL_AudioStream *streams[4];

static int streams_add(SDL_AudioStream *s)
{
    int added = 0;
    pthread_mutex_lock(&streams_lock);
    for (int i = 0; i < (int)(sizeof(streams) / sizeof(streams[0])); ++i) {
        if (streams[i] == NULL) {
            streams[i] = s;
            added = 1;
            break;
        }
    }
    pthread_mutex_unlock(&streams_lock);
    return added;
}

static void streams_remove(SDL_AudioStream *s)
{
    pthread_mutex_lock(&streams_lock);
    for (int i = 0; i < (int)(sizeof(streams) / sizeof(streams[0])); ++i) {
        if (streams[i] == s) {
            streams[i] = NULL;
        }
    }
    pthread_mutex_unlock(&streams_lock);
}

/* Under `s->lock`: the stereo frames the ring has not taken yet (one kept free: full is empty). */
static int room_locked(const SDL_AudioStream *s)
{
    return RING_FRAMES - 1 - (int)((s->write - s->read) & (RING_FRAMES - 1u));
}

/* Under `s->lock`: `ms` at most waiting for room or a resume (the wake, or the poll at its end). */
static void feed_wait(SDL_AudioStream *s, int ms)
{
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_nsec += (long)ms * 1000000L;
    if (until.tv_nsec >= 1000000000L) {
        until.tv_sec += 1;
        until.tv_nsec -= 1000000000L;
    }
    pthread_cond_timedwait(&s->wake, &s->lock, &until);
}

/* The feed's thread: the callback called for as much as the ring has room for, whenever it has.
 * A track that has played out puts nothing; it is then left in peace a moment, its stream
 * destroyed when the schedule lets go of it (theater_music.c). */
static void *feed_run(void *data)
{
    SDL_AudioStream *s = (SDL_AudioStream *)data;
    if (feed_thread_init != NULL) {
        feed_thread_init(); /* the Switch pins it to the sound's core (sound_output_switch.c) */
    }
    for (;;) {
        int frames, request;
        unsigned was;
        pthread_mutex_lock(&s->lock);
        for (;;) {
            if (s->quit) {
                pthread_mutex_unlock(&s->lock);
                return NULL;
            }
            frames = room_locked(s);
            if (!s->paused && frames >= FEED_ROOM) {
                break;
            }
            feed_wait(s, 20);
        }
        was = s->write;
        pthread_mutex_unlock(&s->lock);
        /* asked in the feed's own frames: enough to fill the ring but for the keep, which covers
         * the chunk it may overshoot by at whatever rate the track is */
        request = (int)((double)(frames - FEED_KEEP) * s->step);
        if (request < 1) {
            request = 1;
        }
        s->callback(s->userdata, s, request * s->channels * (int)sizeof(float),
                    request * s->channels * (int)sizeof(float));
        pthread_mutex_lock(&s->lock);
        frames = s->write == was; /* nothing was put */
        pthread_mutex_unlock(&s->lock);
        if (frames) {
            usleep(5 * 1000);
        }
    }
}

/* --- SDL's own shape (SDL3/SDL.h), as theater_music.c calls it ------------------------------------- */

SDL_AudioStream *SDL_OpenAudioDeviceStream(SDL_AudioDeviceID devid, const SDL_AudioSpec *spec,
                                           SDL_AudioStreamCallback callback, void *userdata)
{
    SDL_AudioStream *s;
    (void)devid;
    if (spec == NULL || spec->format != SDL_AUDIO_F32 || spec->channels < 1) {
        SDL_SetError("the music's streams take float samples of one or two channels");
        return NULL;
    }
    s = (SDL_AudioStream *)calloc(1, sizeof(*s));
    if (s == NULL) {
        SDL_SetError("no memory for the music's stream");
        return NULL;
    }
    pthread_mutex_init(&s->lock, NULL);
    pthread_cond_init(&s->wake, NULL);
    s->callback = callback;
    s->userdata = userdata;
    s->channels = spec->channels > 2 ? 2 : spec->channels;
    s->step = spec->freq > 0 ? (double)spec->freq / (double)STREAM_RATE : 1.0;
    atomic_store(&s->gain, 1.0f);
    s->paused = 1; /* SDL3's streams open paused: SDL_ResumeAudioStreamDevice plays them */
    if (!streams_add(s)) {
        SDL_DestroyAudioStream(s);
        SDL_SetError("no place among the music's streams");
        return NULL;
    }
    if (s->callback != NULL && /* no callback: the caller feeds it by hand (SDL3's way too) */
        pthread_create(&s->feeder, NULL, feed_run, s) != 0) {
        SDL_DestroyAudioStream(s);
        SDL_SetError("no thread for the music's stream");
        return NULL;
    }
    s->feeder_up = s->callback != NULL;
    return s;
}

/* One stereo frame of the resample's window: the carry, then the put's own frames. */
static const float *window_frame(const SDL_AudioStream *s, long long at)
{
    return at < s->carried ? s->carry[at] : &s->scratch[(at - s->carried) * 2];
}

SDL_bool SDL_PutAudioStreamData(SDL_AudioStream *stream, const void *buf, int len)
{
    SDL_AudioStream *s = stream;
    const float *in = (const float *)buf;
    long long total, used;
    double pos;
    int frames;
    if (s == NULL || buf == NULL || len <= 0) { /* the NULL check first: nothing is read before it */
        return SDL_FALSE;
    }
    frames = len / (s->channels * (int)sizeof(float));
    if (frames <= 0) {
        return SDL_FALSE;
    }
    pthread_mutex_lock(&s->lock);
    if (frames > s->scratch_room) {
        float *grown = (float *)realloc(s->scratch, (size_t)frames * 2u * sizeof(float));
        if (grown == NULL) {
            pthread_mutex_unlock(&s->lock);
            return SDL_FALSE;
        }
        s->scratch = grown;
        s->scratch_room = frames;
    }
    for (int i = 0; i < frames; ++i) { /* a mono source goes to both sides, a third channel is dropped */
        s->scratch[i * 2] = s->channels == 1 ? in[i] : in[i * s->channels];
        s->scratch[i * 2 + 1] = s->channels == 1 ? in[i] : in[i * s->channels + 1];
    }
    /* the resample to the ring's 48 kHz stereo: the window is the carry and this put's frames, and
     * the frames its stands between are kept for the next put (none is lost, none twice) */
    total = s->carried + frames;
    pos = s->position;
    while ((long long)pos + 1 < total) {
        const float *a = window_frame(s, (long long)pos);
        const float *b = window_frame(s, (long long)pos + 1);
        const float k = (float)(pos - floor(pos));
        if (room_locked(s) < 1) {
            ++s->dropped;
        } else {
            s->ring[s->write * 2] = a[0] + (b[0] - a[0]) * k;
            s->ring[s->write * 2 + 1] = a[1] + (b[1] - a[1]) * k;
            s->write = (s->write + 1u) & (RING_FRAMES - 1u);
        }
        pos += s->step;
    }
    used = (long long)pos;
    if (used > total) {
        used = total;
    }
    /* the frames the window keeps for the next put -- copied in their own place first: the window
     * is still the old carry and this put's frames, and its indexing must not change under the
     * copy (the carry holds at most two, and the keep is at most one: the loop's own bound) */
    {
        float kept[2][2];
        int keep = 0;
        for (long long at = used; at < total && keep < 2; ++at) {
            memcpy(kept[keep], window_frame(s, at), sizeof(kept[0]));
            ++keep;
        }
        for (int at = 0; at < keep; ++at) {
            memcpy(s->carry[at], kept[at], sizeof(s->carry[0]));
        }
        s->carried = keep;
#ifdef MUSIC_SABOTAGE
        s->carried = 0; /* SABOTAGE: the frame kept between puts is dropped -- the tests must catch it */
#endif
    }
    s->position = pos - (double)used;
    pthread_cond_signal(&s->wake);
    pthread_mutex_unlock(&s->lock);
    return SDL_TRUE;
}

SDL_bool SDL_SetAudioStreamGain(SDL_AudioStream *stream, float gain)
{
    if (stream == NULL) {
        return SDL_FALSE;
    }
    atomic_store(&stream->gain, gain); /* an atomic float: the sound thread's read is never behind a lock */
    return SDL_TRUE;
}

SDL_bool SDL_PauseAudioStreamDevice(SDL_AudioStream *stream)
{
    if (stream == NULL) {
        return SDL_FALSE;
    }
    pthread_mutex_lock(&stream->lock);
    stream->paused = 1;
    pthread_mutex_unlock(&stream->lock);
    return SDL_TRUE;
}

SDL_bool SDL_ResumeAudioStreamDevice(SDL_AudioStream *stream)
{
    if (stream == NULL) {
        return SDL_FALSE;
    }
    pthread_mutex_lock(&stream->lock);
    stream->paused = 0;
    pthread_cond_signal(&stream->wake);
    pthread_mutex_unlock(&stream->lock);
    return SDL_TRUE;
}

void SDL_DestroyAudioStream(SDL_AudioStream *stream)
{
    if (stream == NULL) {
        return;
    }
    streams_remove(stream); /* the sound thread's mix never finds it again */
    pthread_mutex_lock(&stream->lock);
    stream->quit = 1;
    pthread_cond_broadcast(&stream->wake);
    pthread_mutex_unlock(&stream->lock);
    if (stream->feeder_up) {
        pthread_join(stream->feeder, NULL); /* past here the callback's thread touches nothing */
        stream->feeder_up = 0;
    }
    free(stream->scratch);
    pthread_cond_destroy(&stream->wake);
    pthread_mutex_destroy(&stream->lock);
    free(stream);
}

/* --- The sound thread (sound_output_switch.c) ------------------------------------------------------- */

void khdays_music_stream_mix(int16_t *out, int frames)
{
    pthread_mutex_lock(&streams_lock);
    for (int i = 0; i < (int)(sizeof(streams) / sizeof(streams[0])); ++i) {
        SDL_AudioStream *s = streams[i];
        float gain;
        if (s == NULL) {
            continue;
        }
        gain = atomic_load(&s->gain);
        /* The sound thread waits for nothing: if the feed's thread holds the stream's lock (it
         * resamples its put under it), this buffer plays without that stream -- a 5 ms gap of
         * music beats a gap of the game's whole sound (the review's trylock). The feed fills on
         * whatever cadence it finds; no wake is sent from here. */
        if (pthread_mutex_trylock(&s->lock) != 0) {
            continue;
        }
        if (!s->paused) {
            int n = 0;
            while (n < frames && s->read != s->write) {
                for (int c = 0; c < 2; ++c) { /* gained and added, saturated (as movie_hd_switch.c's track_mix) */
                    const double v = (double)out[2 * n + c] + (double)s->ring[s->read * 2 + c] * (double)gain * 32767.0;
                    out[2 * n + c] = (int16_t)(v <= -32768.0 ? -32768 : v >= 32767.0 ? 32767 : v);
                }
                s->read = (s->read + 1u) & (RING_FRAMES - 1u);
                ++n;
            }
        }
        pthread_mutex_unlock(&s->lock);
    }
    pthread_mutex_unlock(&streams_lock);
}
