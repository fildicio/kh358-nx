/* The sound output on the Switch (sound_output.h): the sound thread runs the sound bridge up to
 * the DS clock every millisecond (as the PC's does), and what it makes goes to the audio output
 * service (audout: PCM16 stereo at 48000). The DS's mixer makes 32728 Hz, so a linear resample
 * covers both that and the clock's rate (the PC's SDL stream does the same with its frequency
 * ratio). A lead of silence ahead as on the PC; the sound itself never waits on the queue. */
#include "../app/sound_output.h"
#include "../app/host.h"
#include "../../runtime/core/clock.h"
#include "../../runtime/sound/sound.h"
#include "../../runtime/sound/sound_bridge.h"

#include "switch_sys.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LEAD_MS 30    /* how much sound the queue keeps ahead of the device */
#define BUFFER_MS 5   /* each audout buffer's span */
#define BUFFERS 8     /* how many are in flight */
#define OUT_RATE 48000
#define OUT_SAMPLES (OUT_RATE * BUFFER_MS / 1000) /* stereo frames in one buffer */

static atomic_int paused;
static atomic_int muted;
static atomic_int closing;

/* The samples the bridge made, handed over by khdays_host_audio. */
static pthread_mutex_t ring_lock = PTHREAD_MUTEX_INITIALIZER;
static int16_t ring[OUT_SAMPLES * BUFFERS * 2];
static unsigned ring_read, ring_write; /* stereo frames: the ring holds one less than its room */

static void ring_put(const int16_t *frames, int count)
{
    pthread_mutex_lock(&ring_lock);
    for (int i = 0; i < count; ++i) {
        const unsigned next = (ring_write + 1) % (unsigned)(OUT_SAMPLES * BUFFERS);
        if (next == ring_read) {
            break; /* full: the feeder is behind (it never is); the oldest is dropped */
        }
        ring[ring_write * 2] = frames[i * 2];
        ring[ring_write * 2 + 1] = frames[i * 2 + 1];
        ring_write = next;
    }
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

void khdays_sound_output_open(void)
{
    /* the device is opened by khdays_host_sound_start's thread */
}

void khdays_sound_output_set(const struct KhdaysSound *settings)
{
    (void)settings; /* the PC's volumes and mixer choices are the settings menu's, not the Switch's yet */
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

/* The resample of one buffer: from the ring's 32728 Hz at the clock's rate to the device's. */
static void resample(int16_t *out)
{
    static int16_t hold[OUT_SAMPLES * 2]; /* what a take found, kept for the next pass */
    static int held;
    static double position; /* where between held samples the device is */
    const double step = KHDAYS_SOUND_RATE * khdays_clock_rate() / (double)OUT_RATE;
    const int muted_now = atomic_load_explicit(&muted, memory_order_relaxed);
    held += ring_take(hold + held * 2, OUT_SAMPLES - held);
    if (held == 0) {
        memset(out, 0, OUT_SAMPLES * 2 * sizeof(out[0]));
        return;
    }
    for (int i = 0; i < OUT_SAMPLES; ++i) {
        const int whole = (int)position, next = whole + 1;
        const double part = position - whole;
        for (int c = 0; c < 2; ++c) {
            const int a = hold[whole * 2 + c];
            const int b = next < held ? hold[next * 2 + c] : a;
            const double mixed = a + (b - a) * part;
            const int value = muted_now ? 0 : (int)mixed;
            out[i * 2 + c] = (int16_t)(value < -32768 ? -32768 : value > 32767 ? 32767 : value);
        }
        position += step;
        if (position >= held - 1) {
            /* the samples past the whole ones are kept for the next pass */
            const int used = (int)position;
            memmove(hold, hold + used * 2, (held - used) * 2 * sizeof(hold[0]));
            held -= used;
            position -= used;
        }
    }
}

/* The sound thread: runs the bridge every millisecond, and keeps the audout queue filled (with
 * KHDAYS_PROFILE reporting once a second, as the PC's does). */
static void *sound_thread(void *unused)
{
    static int16_t frames[BUFFERS][OUT_SAMPLES * 2] __attribute__((aligned(0x1000)));
    int queued = 0, next_buffer = 0;
    (void)unused;
    if (!khdays_switch_sys_audout_open()) {
        fprintf(stderr, "host: the audio output would not open: the game runs without sound\n");
        return NULL;
    }
    put_lead(LEAD_MS / BUFFER_MS);
    for (;;) {
        if (atomic_load_explicit(&closing, memory_order_relaxed)) {
            break;
        }
        khdays_sound_bridge_advance(khdays_clock_cycles());
        if (queued == BUFFERS) {
            if (khdays_switch_sys_audout_wait(2)) {
                --queued;
            }
        }
        if (queued < BUFFERS) {
            resample(frames[next_buffer]);
            if (khdays_switch_sys_audout_append(frames[next_buffer], sizeof(frames[0]))) {
                ++queued;
                next_buffer = (next_buffer + 1) % BUFFERS;
            }
        }
        usleep(1000); /* the bridge's millisecond, as the PC's */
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
