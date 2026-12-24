#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# sound_stream_late_test.c; the channel that lets its stream go at the first miss (as before 21 Dec) must FAIL.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/sound_stream_late"
mkdir -p "$out"
t="$root/tools/tests/sound_stream_late_test.c"
cc -O2 -std=gnu11 -Wall -Wextra -I"$root/port/sound" -o "$out/test" "$t" "$root/port/sound/stream_reader.c" "$root/port/sound/channels.c" -lm || exit 1
"$out/test" || exit 1
sed 's/if (got == 0) {/if (got <= 0) {/' "$root/port/sound/channels.c" > "$out/channels_sab.c"
cmp -s "$out/channels_sab.c" "$root/port/sound/channels.c" && { echo "the sabotage changed nothing"; exit 1; }
cc -O2 -std=gnu11 -I"$root/port/sound" -o "$out/sab" "$t" "$root/port/sound/stream_reader.c" "$out/channels_sab.c" -lm || exit 1
"$out/sab" > /dev/null && { echo "sound_stream_late_test.sh: the sabotage PASSED (the test must catch it)"; exit 1; }
echo "sound_stream_late_test.sh: PASS (the sabotage caught)"
