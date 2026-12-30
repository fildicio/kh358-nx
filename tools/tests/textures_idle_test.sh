#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The UI's unused pictures freed (textures_idle_test.c): plain, address and thread sanitizers; three sabotages must be caught.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/textures_idle"; rm -rf "$out"; mkdir -p "$out"; T="$root/port/runtime/mods/textures.c"
opt="-O1 -g -std=gnu11 -D_strdup=strdup -include $root/tools/tests/textures_idle_test.h -I$root/port/host/switch/include -I$root/port/host/switch -I$root/port -I$root/port/runtime/mods -I$root/tools/tests"
b() { cc $opt $3 -o "$out/$1" "$root/tools/tests/textures_idle_test.c" "$2" "$root/port/gfx/mips.c" -lpthread -lm > "$out/$1.cc" 2>&1 || { cat "$out/$1.cc"; echo "$1 did not build"; }; }
sed 's/if (!khdays_textures_idle(id) || e->version == 0 ||/if (e->version == 0 ||/; s/InterlockedExchange(&entry(id)->let_go, 0);$/;/' "$T" > "$out/s1.c"
sed 's/^        texels_again(e);.*/        ;/' "$T" > "$out/s2.c"
sed 's/^        free(old);$/        ;/; s/&kept_changing, -(LONG64)bytes/\&kept_changing, 0/' "$T" > "$out/s3.c"
for n in 1 2 3; do cmp -s "$T" "$out/s$n.c" && { echo "sabotage $n changed nothing"; exit 1; }; done
b t "$T" "" & b asan "$T" "-fsanitize=address,undefined" & b tsan "$T" "-fsanitize=thread" & for n in 1 2 3; do b s$n "$out/s$n.c" "" & done; wait
export ASAN_OPTIONS=detect_leaks=0
# read_begin's look at the version before it takes the lock: a word, as it always was; the texels' own races are not hidden
echo 'race_top:khdays_textures_read_begin' > "$out/known"; echo 'race_top:khdays_textures_change_end_rows' >> "$out/known"
export TSAN_OPTIONS=suppressions="$out/known"
for x in t asan tsan; do "$out/$x" "$out" > "$out/$x.log" 2>&1 || { tail -30 "$out/$x.log"; echo "textures_idle_test.sh: FAIL ($x)"; exit 1; }; done
for n in 1 2 3; do "$out/s$n" "$out" > /dev/null 2>&1 && { echo "sabotage $n not caught"; exit 1; }; done
grep -q "khdays_textures_let_go((int)id)" "$root/port/host/switch/hd_deko3d.c" && grep -q "khdays_textures_release_idle();" "$root/port/runtime/display/display.c" || { echo "not wired in"; exit 1; }
echo "textures_idle_test.sh: PASS (sanitizers clean, 3 sabotages caught)"
