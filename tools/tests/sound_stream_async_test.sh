#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# sound_stream_async_test.c: a stream file that stalls 40 ms on some reads must not lengthen the sound thread's
# khdays_streams_sample beyond ~2 ms (the feeder's thread takes the reads); the -DSABOTAGE build (streams on demand
# in the sound thread, as before) must FAIL. Also checks sound_bridge.c has the feeder thread started and no
# read of the ROM outside read_stream.
#     tools/tests/sound_stream_async_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/sound_stream_async"
mkdir -p "$out"
src="$root/tools/tests/sound_stream_async_test.c $root/port/sound/stream_reader.c"
cc -O2 -std=gnu11 -Wall -Wextra -o "$out/test" $src -lpthread || exit 1
cc -O2 -std=gnu11 -Wall -Wextra -DSABOTAGE -o "$out/sab" $src -lpthread || exit 1
"$out/test" || { echo "sound_stream_async_test.sh: the plain build FAILED (it must PASS)"; exit 1; }
if "$out/sab" >/dev/null; then
    echo "sound_stream_async_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
cc -O2 -std=gnu11 -Wall -Wextra -DSMALL_READS -o "$out/small" $src -lpthread || exit 1
if "$out/small" >/dev/null; then
    echo "sound_stream_async_test.sh: the small reads PASSED (the test must catch them)"
    exit 1
fi
b="$root/port/runtime/sound/sound_bridge.c"
grep -q "khdays_read_ahead(&stream_ahead" "$b" && [ "$(grep -c 'khdays_rom_reader_read(stream_rom' "$b")" = 1 ] || {
    echo "sound_stream_async_test.sh: sound_bridge.c reads a stream's file without read_ahead.h"
    exit 1
}
grep -q "khdays_streams_set_async(streams" "$b" && grep -q "CreateThread(NULL, 0, stream_feeder" "$b" || {
    echo "sound_stream_async_test.sh: sound_bridge.c does not start the stream feeder in async mode"
    exit 1
}
echo "sound_stream_async_test.sh: PASS (plain passes, both sabotages caught, bridge starts the feeder)"
