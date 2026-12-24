#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# hd_load_late's host test (tools/tests/textures_late_test.c), plain and under the thread and address sanitizers; the
# build with the setting off must FAIL.   tools/tests/textures_late_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/textures_late"; mkdir -p "$out"
src="$root/tools/tests/textures_late_test.c $root/port/runtime/mods/textures.c $root/port/gfx/mips.c"
opt="-O2 -g -std=gnu11 -D_strdup=strdup -DTEXTURES_LATE_TEST -I$root/port/host/switch/include -I$root/port/host/switch -I$root/port -I$root/tools/tests"
cc $opt -o "$out/t" $src -lpthread -lm || exit 1
cc $opt -fsanitize=address,undefined -o "$out/asan" $src -lpthread -lm || exit 1
cc $opt -fsanitize=thread -o "$out/tsan" $src -lpthread -lm || exit 1
cc $opt -DTEXTURES_LATE_SABOTAGE -o "$out/s" $src -lpthread -lm || exit 1
for b in t asan tsan; do "$out/$b" > "$out/$b.log" 2>&1 || { tail -40 "$out/$b.log"; echo "textures_late_test.sh: FAIL ($b)"; exit 1; }; done
"$out/s" > /dev/null 2>&1 && { echo "textures_late_test.sh: the sabotage PASSED (it must FAIL)"; exit 1; }
echo "textures_late_test.sh: PASS (sanitizers clean, sabotage caught)"
