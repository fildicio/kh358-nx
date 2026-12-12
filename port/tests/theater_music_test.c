/* The theater's music over an HD video (host/movies/theater_music.c) on a Mac or Linux: which cue
 * starts at which of the video's frames (music_schedule.c) and where its track is seeked for it --
 * the video clock's own sample, the sync the music keeps -- the pause's hold, a cue that comes
 * while paused, the volume ramps as the streams' gains, the loop a track goes back to, and the
 * music carried from one video into the next (from/to field), or faded out when none takes it.
 * The decoder is the fake one of theater_music_fake/stb_vorbis.c (a tone that records its seeks);
 * the streams are the Switch's own (host/switch/music_stream.c). It runs in a folder of its own,
 * which it creates and leaves behind. Prints "all theater music checks passed" and exits 0, or
 * names each failure.
 *
 *   cc -std=gnu17 -I port/host/switch/include -I port/host/switch -I port/tests/theater_music_fake \
 *      port/host/switch/music_stream.c port/host/movies/theater_music.c port/host/movies/music_schedule.c \
 *      port/tests/theater_music_test.c -lpthread -o theater_music_test && ./theater_music_test */
#include "../host/movies/theater_music.h"
#include "music_stream.h"

#include <SDL3/SDL.h>

#include "stb_vorbis.c" /* the fake above: its implementation, its knobs and its readings */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int failures;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "theater_music_test:%d: failed: %s\n", __LINE__, #c);                                      \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

/* --- The SDL the music and its streams are given (the shim's small surface, over pthreads and
 * the clock, as port/host/switch/sdl3_shim.c has it) -------------------------------------------- */

int SDL_GetAtomicInt(SDL_AtomicInt *a)
{
    return __atomic_load_n(&a->value, __ATOMIC_SEQ_CST);
}

int SDL_SetAtomicInt(SDL_AtomicInt *a, int value)
{
    __atomic_store_n(&a->value, value, __ATOMIC_SEQ_CST);
    return value;
}

SDL_Mutex *SDL_CreateMutex(void)
{
    SDL_Mutex *m = (SDL_Mutex *)calloc(1, sizeof(*m));
    if (m != NULL) {
        pthread_mutex_init(&m->mutex, NULL);
    }
    return m;
}

void SDL_DestroyMutex(SDL_Mutex *mutex)
{
    if (mutex != NULL) {
        pthread_mutex_destroy(&mutex->mutex);
        free(mutex);
    }
}

void SDL_LockMutex(SDL_Mutex *mutex)
{
    pthread_mutex_lock(&mutex->mutex);
}

void SDL_UnlockMutex(SDL_Mutex *mutex)
{
    pthread_mutex_unlock(&mutex->mutex);
}

Uint64 SDL_GetTicks(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (Uint64)now.tv_sec * 1000ull + (Uint64)now.tv_nsec / 1000000ull;
}

void *SDL_LoadFile(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    long length;
    void *data;
    if (file == NULL) {
        return NULL;
    }
    fseek(file, 0, SEEK_END);
    length = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (length < 0) {
        fclose(file);
        return NULL;
    }
    data = malloc((size_t)length + 1);
    if (data == NULL) {
        fclose(file);
        return NULL;
    }
    if (length > 0 && fread(data, 1, (size_t)length, file) != (size_t)length) {
        free(data);
        fclose(file);
        return NULL;
    }
    ((char *)data)[length] = 0;
    fclose(file);
    if (size != NULL) {
        *size = (size_t)length;
    }
    return data;
}

void SDL_free(void *memory)
{
    free(memory);
}

static char sdl_error[128];

const char *SDL_GetError(void)
{
    return sdl_error;
}

SDL_bool SDL_SetError(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vsnprintf(sdl_error, sizeof(sdl_error), fmt, args);
    va_end(args);
    return SDL_FALSE;
}

/* --- What the music says (khdays_theater_music_log_to) ------------------------------------------ */

static char lines[64][256];
static int line_count;

static void capture(const char *line)
{
    if (line_count < (int)(sizeof(lines) / sizeof(lines[0]))) {
        snprintf(lines[line_count], sizeof(lines[0]), "%s", line);
        ++line_count;
    }
}

/* 1 when a line of the music's said `part` (any of them, since the last reset). */
static int said(const char *part)
{
    for (int i = 0; i < line_count; ++i) {
        if (strstr(lines[i], part) != NULL) {
            return 1;
        }
    }
    fprintf(stderr, "theater_music_test: no line says \"%s\" of:\n", part);
    for (int i = 0; i < line_count; ++i) {
        fprintf(stderr, "  %s\n", lines[i]);
    }
    return 0;
}

/* --- The test's own files ---------------------------------------------------------------------- */

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        fprintf(stderr, "theater_music_test: cannot write %s\n", path);
        exit(2);
    }
    fputs(text, f);
    fclose(f);
}

/* `frames` mixed out of the streams into `out`, the loudest sample of them (0: silence). */
static int mixed_peak(int frames)
{
    static int16_t out[480 * 2];
    int peak = 0;
    if (frames > 480) {
        frames = 480;
    }
    memset(out, 0, sizeof(out));
    khdays_music_stream_mix(out, frames);
    for (int i = 0; i < frames * 2; ++i) {
        const int v = out[i] < 0 ? -out[i] : out[i];
        if (v > peak) {
            peak = v;
        }
    }
    return peak;
}

/* --- The streams' own shape (host/switch/music_stream.c): what is put is what is mixed, in the
 * same frames -- even where a put is cut into two (the frames the resample keeps between them).
 * On an identity rate (48 kHz stereo) the resample is a pass-through, so every sample can be
 * looked for exactly. Nothing else must be playing here: the mix's streams are all there are. */
static void stream_identity_check(void)
{
    SDL_AudioSpec spec = {SDL_AUDIO_F32, 2, 48000};
    SDL_AudioStream *s = SDL_OpenAudioDeviceStream(0, &spec, NULL, NULL);
    static float in[12 * 2];
    static int16_t out[12 * 2];
    int seen = 0;
    CHECK(s != NULL);
    if (s == NULL) {
        return;
    }
    SDL_SetAudioStreamGain(s, 1.0f);
    SDL_ResumeAudioStreamDevice(s);
    for (int i = 0; i < 12; ++i) {
        in[i * 2] = (float)(i + 1) / 64.0f; /* 1/64 .. 12/64: distinct, exact in int16 */
        in[i * 2 + 1] = -(float)(i + 1) / 64.0f;
    }
    CHECK(SDL_PutAudioStreamData(s, in, 5 * 2 * (int)sizeof(float))); /* cut mid-way ... */
    CHECK(SDL_PutAudioStreamData(s, in + 5 * 2, 7 * 2 * (int)sizeof(float)));
    { /* one more put, only to flush the frame the last put left between them (the keep) */
        float dummy[2] = {0.0f, 0.0f};
        CHECK(SDL_PutAudioStreamData(s, dummy, 2 * (int)sizeof(float)));
    }
    memset(out, 0, sizeof(out));
    khdays_music_stream_mix(out, 12);
    for (int i = 0; i < 12; ++i) {
        const int want_l = (int)((double)in[i * 2] * 32767.0); /* the mix's own way of rounding */
        if (out[i * 2] == want_l && out[i * 2 + 1] == -want_l) {
            ++seen;
        }
    }
    CHECK(seen == 12);
    SDL_DestroyAudioStream(s);
}

int main(void)
{
    mkdir("theater_music_test_dir", 0777);
    mkdir("theater_music_test_dir/music", 0777);

    stream_identity_check();

    /* hd001.mp4's music: one cue at the frames 30 to 300 (30 a second), its track looping back to
     * its sample 1000, the level ramped from 100% to 50% over the frames 30 to 60 */
    write_text("theater_music_test_dir/music/hd001.txt",
               "# hd001.mp4's music\n"
               "rate 30\n"
               "from stop\n"
               "to field\n"
               "cue 30 300 bgm_test 1000\n"
               "volume 30 60 50\n");
    write_text("theater_music_test_dir/music/bgm_test.ogg", "not an ogg: the fake decoder reads any file");
    khdays_theater_music_log_to(capture);

    /* the video opens: its schedule is read, and no cue plays before the video starts */
    khdays_theater_music_open("theater_music_test_dir/hd001.mp4");
    CHECK(said("hd001: opened, its music schedule read"));
    CHECK(fake_opened == 0);
    khdays_theater_music_tick(0.0, 1, 0);          /* the video's first frame: before the cue */
    khdays_theater_music_tick(29.0 / 30.0, 1, 0);  /* its frame 29 */
    CHECK(fake_opened == 0);

    /* a cue that comes while the video is paused starts on the resume -- at the resume's own
     * frame, its track seeked to the sample that frame stands at (4410 of 44100 a second): the
     * music and the video's clock stay together */
    khdays_theater_music_tick(30.0 / 30.0, 1, 1);
    CHECK(fake_opened == 0);
    khdays_theater_music_tick(33.0 / 30.0, 1, 0);
    CHECK(fake_opened == 1);
    CHECK(fake_seek_count == 1 && fake_seeks[0] == 4410);
    CHECK(said("hd001 cue bgm_test at frame 33"));

    /* the sound thread hears it (the stream's ring filled by its own feed): at the frame 45 the
     * ramp to 50% is half way (0.75 of the level before), so of the fake's 0.5 tone, 12287 */
    {
        int peak = 0;
        for (int tries = 0; tries < 500 && peak == 0; ++tries) {
            peak = mixed_peak(240);
            if (peak == 0) {
                usleep(2 * 1000);
            }
        }
        CHECK(peak != 0);
        khdays_theater_music_tick(45.0 / 30.0, 1, 0);
        peak = mixed_peak(240);
        CHECK(peak > 11500 && peak < 13000);
    }

    /* the pause menu holds the music (the ring stands still), and the resume plays it on */
    khdays_theater_music_tick(50.0 / 30.0, 1, 1);
    CHECK(mixed_peak(240) == 0);
    {
        int peak = 0;
        khdays_theater_music_tick(50.0 / 30.0, 1, 0);
        for (int tries = 0; tries < 500 && peak == 0; ++tries) {
            peak = mixed_peak(240);
            if (peak == 0) {
                usleep(2 * 1000);
            }
        }
        CHECK(peak != 0);
    }

    /* the track plays out to its end and goes back to its loop's sample (1000): the cue's loop */
    {
        int wrapped = 0;
        for (int tries = 0; tries < 2000 && !wrapped; ++tries) {
            for (int i = 0; i < fake_seek_count; ++i) {
                if (fake_seeks[i] == 1000) {
                    wrapped = 1;
                }
            }
            if (!wrapped) {
                (void)mixed_peak(240);
                usleep(1 * 1000);
            }
        }
        CHECK(wrapped);
    }

    /* the video closes with another to follow and `to field`: the music is kept, and the next
     * video's `from field` carries it on -- the same track, no new start, no new seek */
    {
        const int seeks_before = fake_seek_count;
        khdays_theater_music_close(1);
        CHECK(said("hd001: closed (a video follows"));
        write_text("theater_music_test_dir/music/hd002.txt",
                   "# hd002.mp4's music\n"
                   "rate 30\n"
                   "from field\n"
                   "to stop\n"
                   "cue 0 300 bgm_test 1000\n");
        khdays_theater_music_open("theater_music_test_dir/hd002.mp4");
        CHECK(said("hd002: the music bgm_test goes on from the video before"));
        khdays_theater_music_tick(0.0, 1, 0);
        CHECK(fake_opened == 1);
        CHECK(fake_seek_count == seeks_before);
    }

    /* the end (`to stop`): the music fades out */
    khdays_theater_music_close(0);
    CHECK(said("hd002: closed (the end"));
    CHECK(said("fades out"));

    /* a video with no music of its own: nothing scheduled, nothing played (the default unchanged) */
    khdays_theater_music_open("theater_music_test_dir/hd003.mp4");
    CHECK(said("hd003: opened, no music schedule"));
    khdays_theater_music_tick(10.0, 1, 0);
    CHECK(fake_opened == 1);

    if (failures == 0) {
        printf("theater_music_test: all checks passed\n");
    }
    return failures != 0;
}
