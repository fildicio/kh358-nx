/* A 400 ms stall of the sound thread (the game's thread holding the bridge's lock at start-up), after
 * which the bridge makes the whole gap in one call: the ring must keep all of it (dropped == 0), the
 * sound made must be the clock's (made == frames of time passed), and the backlog must drain back to
 * the lead at the resample's gentle speed-up. -DSTALL_SABOTAGE shrinks the ring to the old 40 ms. */
#include <stdio.h>
#include <string.h>

#ifdef STALL_SABOTAGE
#define RING_FRAMES_MAX 1920
#endif
#include "host/switch/sound_ring.h"

#define PER_MS 48
#define BUFFER 240
#define LEAD (BUFFER * 6)

static SoundRing ring;
static int failures;
#define CHECK(c, what)                                                                                                 \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL: %s\n", what);                                                                                \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

int main(void)
{
    static int16_t burst[PER_MS * 1000 * 2], out[BUFFER * 4 * 2];
    unsigned long long clock_frames = 0;
    double owed = 0;
    unsigned peak = 0;
    int ms;
    memset(burst, 1, sizeof(burst));
    for (int i = 0; i < LEAD / PER_MS * PER_MS / 1; i += BUFFER) {
        sound_ring_put(&ring, burst, BUFFER); /* the 30 ms of lead */
    }
    for (ms = 1; ms <= 40000; ++ms) {
        const int stalled = ms >= 1000 && ms < 1400; /* the thread waits 400 ms on the lock */
        if (!stalled) {
            const int made = (ms == 1400 ? 401 : 1) * PER_MS; /* then the clock's catch-up, in one call */
            int at = 0;
            clock_frames += (unsigned)made;
            while (at < made) {
                const int piece = made - at < 512 ? made - at : 512;
                sound_ring_put(&ring, burst, piece);
                at += piece;
            }
            if (ms % 5 == 0) { /* a buffer a pass: the device takes it at its rate, owed by the step */
                const double step = sound_ring_catchup(sound_ring_fill(&ring), LEAD);
                owed += BUFFER * step;
                const int n = (int)owed;
                owed -= n;
                sound_ring_take(&ring, out, n < BUFFER * 4 ? n : BUFFER * 4);
            }
        } else if (ms == 1000) {
            clock_frames += 0;
        }
        if (ms == 1399) { /* the stall's frames belong to the clock: counted at the catch-up */
        }
        if (sound_ring_fill(&ring) > peak) {
            peak = sound_ring_fill(&ring);
        }
    }
    CHECK(ring.made == clock_frames + LEAD, "the sound made is the clock's time (in step: none lost, none added)");
    CHECK(ring.dropped == 0, "no sound made is thrown away across a 400 ms stall");
    CHECK(peak > 19200u / 2, "the burst really arrived (the test's stall is real)");
    CHECK(sound_ring_fill(&ring) <= LEAD + BUFFER, "the backlog drained back to the lead");
    CHECK(ring.made == ring.took + sound_ring_fill(&ring) + ring.dropped, "made = taken + held + dropped");
    if (failures == 0) {
        printf("sound_stall_test: all checks passed (peak %u frames)\n", peak);
    }
    return failures == 0 ? 0 : 1;
}
