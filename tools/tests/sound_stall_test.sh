#!/bin/sh
# sound_stall's host test (tools/tests/sound_stall_test.c): the stall (400 ms of sound in one burst) must PASS its own build,
# and the -DSTALL_SABOTAGE build (the ring back at 40 ms) must be caught -- FAIL, exit 1.
#     tools/tests/sound_stall_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/sound_stall"
mkdir -p "$out"
cc -O2 -std=c11 -Wall -Wextra -I "$root/port" -o "$out/test" \
    "$root/tools/tests/sound_stall_test.c" -lm || exit 1
cc -O2 -std=c11 -Wall -Wextra -I "$root/port" -DSTALL_SABOTAGE -o "$out/sab" \
    "$root/tools/tests/sound_stall_test.c" -lm || exit 1
if ! "$out/test"; then
    echo "sound_stall_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "sound_stall_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "sound_stall_test.sh: PASS (plain passes, sabotage caught)"
