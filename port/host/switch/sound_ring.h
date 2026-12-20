/* The sound thread's ring (sound_output_switch.c), kept apart so a host test can run it.
 *
 * The bridge makes sound in whole bursts: when the game's thread holds the bridge's lock for a
 * long start-up step (a directory scan, the sound archive's reads), the sound thread waits, then
 * catches the DS's clock up in one call -- hundreds of ms of samples at once. A ring of the
 * device's 40 ms threw the rest away (the crackle at start-up). The ring now holds a second, and
 * the resample reads a little faster while it holds more than the lead, so the backlog drains
 * (a 2% rise in pitch, no jump) instead of staying as latency. */
#ifndef KHDAYS_SOUND_RING_H
#define KHDAYS_SOUND_RING_H

#include <stdint.h>

#ifndef RING_FRAMES_MAX
#define RING_FRAMES_MAX 49152 /* a second at 48 kHz, and some */
#endif

typedef struct SoundRing {
    int16_t data[RING_FRAMES_MAX * 2];
    unsigned read, write;
    unsigned made, took, dropped;
} SoundRing;

static inline unsigned sound_ring_fill(const SoundRing *r)
{
    return (r->write + RING_FRAMES_MAX - r->read) % RING_FRAMES_MAX;
}

static inline void sound_ring_put(SoundRing *r, const int16_t *frames, int count)
{
    for (int i = 0; i < count; ++i) {
        const unsigned next = (r->write + 1) % RING_FRAMES_MAX;
        if (next == r->read) {
            r->dropped += (unsigned)(count - i);
            break;
        }
        r->data[r->write * 2] = frames[i * 2];
        r->data[r->write * 2 + 1] = frames[i * 2 + 1];
        r->write = next;
    }
    r->made += (unsigned)count;
}

static inline int sound_ring_take(SoundRing *r, int16_t *out, int count)
{
    int taken = 0;
    while (taken < count && r->read != r->write) {
        out[taken * 2] = r->data[r->read * 2];
        out[taken * 2 + 1] = r->data[r->read * 2 + 1];
        r->read = (r->read + 1) % RING_FRAMES_MAX;
        ++taken;
    }
    r->took += (unsigned)taken;
    return taken;
}

/* The resample's speed-up for a ring holding `fill` frames when `lead` is what it should keep:
 * 1 within a 5 ms buffer of the lead, else 1.005 rising to 1.02 as a backlog of a quarter second
 * builds (a floor, so the last of it drains too instead of fading out). */
static inline double sound_ring_catchup(unsigned fill, unsigned lead)
{
    const unsigned over = fill > lead ? fill - lead : 0;
    double part;
    if (over < 240u) {
        return 1.0;
    }
    part = 0.25 + (double)over / 16000.0;
    return 1.0 + 0.02 * (part > 1.0 ? 1.0 : part);
}

#endif
