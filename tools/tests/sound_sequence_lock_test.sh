#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# sound_sequence_lock_test.c: an 80 ms file lookup on the game's thread must not block the sound thread's advance
# over 2 ms; the -DLOCK_SABOTAGE build (lookup inside the lock) must FAIL. Also checks the real sources: the
# lookups run before the lock is taken for the sequence, the room and the stream, and every bridge lock holder
# but the sound thread's advance goes through lock_enter/lock_leave (timed, logged).
#     tools/tests/sound_sequence_lock_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/sound_sequence_lock"
mkdir -p "$out"
cc -O2 -std=gnu11 -Wall -Wextra -o "$out/test" "$root/tools/tests/sound_sequence_lock_test.c" -lpthread || exit 1
cc -O2 -std=gnu11 -Wall -Wextra -DLOCK_SABOTAGE -o "$out/sab" "$root/tools/tests/sound_sequence_lock_test.c" -lpthread || exit 1
"$out/test" || { echo "sound_sequence_lock_test.sh: the plain build FAILED (it must PASS)"; exit 1; }
if "$out/sab"; then
    echo "sound_sequence_lock_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
b="$root/port/runtime/sound/sound_bridge.c"
for pair in "khdays_sound_mods_sequence(a|khdays_sound_mods_lookup(a, kind" \
            "khdays_sound_mods_room(world|khdays_sound_mods_room_scan(" \
            "khdays_sound_mods_stream(a|khdays_sound_mods_lookup(a, KHDAYS_SOUND_STREAM"; do
    call=${pair%%|*}; scan=${pair##*|}
    line=$(grep -n "^ *$call" "$b" | head -1 | cut -d: -f1)
    s=$(head -n "$line" "$b" | grep -n "$scan" | tail -1 | cut -d: -f1)
    l=$(head -n "$line" "$b" | grep -n "lock_enter();" | tail -1 | cut -d: -f1)
    if [ -z "$line" ] || [ -z "$s" ] || [ "$s" -ge "$l" ]; then
        echo "sound_sequence_lock_test.sh: $call is not preceded by $scan before the lock"
        exit 1
    fi
done
if [ "$(grep -c "AcquireSRWLockExclusive(&lock)" "$b")" -ne 2 ]; then
    echo "sound_sequence_lock_test.sh: a bridge lock holder bypasses lock_enter (only lock_enter and the advance may)"
    exit 1
fi
echo "sound_sequence_lock_test.sh: PASS (plain passes, sabotage caught, order and coverage kept)"
