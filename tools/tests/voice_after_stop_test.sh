#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# A voice played after one that was stopped early must be as far ahead of the device as the first (the crackle in Roxas's thoughts, 1221r).
# The track's own code out of movie_hd_switch.c, a decoder and a device played over it. -DOLD counts as before the fix: it must fail.
set -e
cd "$(dirname "$0")/../.."
src=port/host/switch/movie_hd_switch.c; out=build/tests/voice_after_stop; mkdir -p "$out"
cut_() { awk -v a="$1" 'index($0,a)==1{on=1} on{print} on&&/^}/{exit}' "$src"; }
grep -q 'voice_track.put) - voice_place(&voice_track)' "$src" || { echo "voice_after_stop: the voice does not count the frames passed over"; exit 1; }
! grep -q 'track_played(&voice_track)' "$src" || { echo "voice_after_stop: a voice still counts without them"; exit 1; }
{
  printf '#include <stdatomic.h>\n#include <stdio.h>\n#include <stdint.h>\n#include <string.h>\n#include <stdlib.h>\n'
  cut_ 'typedef struct Track {'; cut_ 'static long long track_played('; cut_ 'static long long voice_place('
  cut_ 'static int track_mix('; cut_ 'static void track_put('; cut_ 'static long long track_room('
  cat <<'C'
static Track t;
#ifdef OLD
#define PLACE track_played(&t)
#else
#define PLACE voice_place(&t)
#endif
/* one voice of `total' frames, 5 ms a turn, stopped after `stop' turns: the buffers it left short once begun */
static int voice(int total, int stop)
{
    static float pcm[2 * 1024];
    static unsigned held[8];
    static int h;
    int left = total, dry = 0;
    atomic_store(&t.flush_to, (unsigned)atomic_load(&t.write));
    atomic_store(&t.flush_set, 1);
    for (int turn = 0; turn < stop; ++turn) {
        int16_t buffer[480] = {0};
        if (turn % 2 == 0) { /* the decoder wakes every 10 ms */
            while (left >= 1024 && (double)(atomic_load(&t.put) - PLACE) / 48000.0 < 0.30 && track_room(&t) >= 4096) {
                track_put(&t, pcm, 1024);
                left -= 1024;
            }
        }
        const unsigned got = (unsigned)track_mix(&t, buffer, 240, 1.0f);
        atomic_fetch_sub(&t.inflight, (long long)held[h]);
        atomic_fetch_add(&t.pushed, (long long)got);
        atomic_fetch_add(&t.inflight, (long long)got);
        held[h] = got;
        h = (h + 1) % 8;
        dry += turn > 20 && got < 240 && left >= 1024;
    }
    for (int k = 0; k < 8; ++k) { /* the device plays what it still holds */
        atomic_fetch_sub(&t.inflight, (long long)held[k]);
        held[k] = 0;
    }
    return dry;
}
int main(void)
{
    int bad = 0;
    t.frames = 32768; t.mask = 32767; t.ring = calloc(32768 * 2, sizeof(float));
    for (int k = 0; k < 40; ++k) { /* skipped at any moment, again and again, past many laps of the ring */
        const int dry = voice(48000 * 19, 700 + 137 * k % 2900);
        if (dry) { if (bad++ < 3) printf("voice %d after a skipped one ran dry %d times\n", k, dry); }
    }
    voice(48000, 4000); /* one heard to its end: nothing left to wait for */
    if (atomic_load(&t.put) - PLACE != 0) { ++bad; printf("a finished voice still has %lld frames to play\n", (long long)(atomic_load(&t.put) - PLACE)); }
    puts(bad ? "voice_after_stop: FAIL" : "voice_after_stop: PASS");
    return bad != 0;
}
C
} | sed 's/^} Track;$/} Track;/' > "$out/t.c"
cc -std=gnu11 -Wall -Wno-unused-function -fsanitize=address,undefined -o "$out/t" "$out/t.c" && "$out/t"
cc -std=gnu11 -DOLD -Wno-unused-function -o "$out/old" "$out/t.c"
if "$out/old"; then echo "voice_after_stop: the old counting was NOT caught"; exit 1; else echo "voice_after_stop: the old counting caught"; fi
