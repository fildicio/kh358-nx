#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# the theater's music over an HD video (port/tests/theater_music_test.c): the cues at the video's
# clock must PASS its own build, and the -DMUSIC_SABOTAGE build (the frame the resample keeps
# between puts dropped: one frame short at every cut) must be caught by it -- FAIL, exit 1.
# Expects nothing of the environment but cc.
#     tools/tests/theater_music_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/theater_music"
mkdir -p "$out"
incs="-I $root/port/host/switch/include -I $root/port/host/switch -I $root/port/tests/theater_music_fake"
srcs="$root/port/host/switch/music_stream.c $root/port/host/movies/theater_music.c \
      $root/port/host/movies/music_schedule.c $root/port/tests/theater_music_test.c"
cc -O2 -std=gnu17 $incs -o "$out/test" $srcs -lpthread || exit 1
cc -O2 -std=gnu17 -DMUSIC_SABOTAGE $incs -o "$out/sab" $srcs -lpthread || exit 1
# the test keeps its own folder beside itself: run it in its own place, fresh each time
if ! (cd "$out" && rm -rf theater_music_test_dir && ./test); then
    echo "theater_music_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if (cd "$out" && rm -rf theater_music_test_dir && ./sab); then
    echo "theater_music_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "theater_music_test.sh: PASS (plain passes, sabotage caught)"
