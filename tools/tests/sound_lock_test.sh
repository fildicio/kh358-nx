#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# sound_lock_test.c: a 400 ms fake scan must not hold the bridge's lock or block the sound thread's advance; the
# -DLOCK_SABOTAGE build (the scan inside the lock) must FAIL. Also checks the real sources keep the order:
# the scan hooks run before the lock in sound_bridge.c, and sound_mods.c's locked functions never call the scan.
#     tools/tests/sound_lock_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/sound_lock"
mkdir -p "$out"
cc -O2 -std=gnu11 -Wall -Wextra -o "$out/test" "$root/tools/tests/sound_lock_test.c" -lpthread || exit 1
cc -O2 -std=gnu11 -Wall -Wextra -DLOCK_SABOTAGE -o "$out/sab" "$root/tools/tests/sound_lock_test.c" -lpthread || exit 1
"$out/test" || { echo "sound_lock_test.sh: the plain build FAILED (it must PASS)"; exit 1; }
if "$out/sab"; then
    echo "sound_lock_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
b="$root/port/runtime/sound/sound_bridge.c"
m="$root/port/runtime/sound/sound_mods.c"
for call in khdays_sound_mods_sequence khdays_sound_mods_wave_archive\( ; do
    line=$(grep -n "^ *$call" "$b" | head -1 | cut -d: -f1)
    prev=$(head -n "$line" "$b" | grep -n "khdays_sound_mods_prepare" | tail -1 | cut -d: -f1)
    lock=$(head -n "$line" "$b" | grep -n "lock_enter();" | tail -1 | cut -d: -f1)
    if [ -z "$prev" ] || [ "$prev" -ge "$lock" ]; then
        echo "sound_lock_test.sh: $call is not preceded by the prepare outside the lock"
        exit 1
    fi
done
if [ "$(grep -c "decode_entries_ahead(archive)" "$m")" -ne 1 ]; then
    echo "sound_lock_test.sh: decode_entries_ahead is called from a locked path again"
    exit 1
fi
echo "sound_lock_test.sh: PASS (plain passes, sabotage caught, call order kept)"
