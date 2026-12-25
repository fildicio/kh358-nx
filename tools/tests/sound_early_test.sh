#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# A song heard while it is decoded (sound_early_test.c), plain and under the thread and address sanitizers; the build
# that decodes whole songs must FAIL. dr_libs and stb come from a Switch or PC build's _deps (DEPS=folder); without
# them it is skipped.   tools/tests/sound_early_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/sound_early"; mkdir -p "$out"
deps=${DEPS:-}
for d in "$root/build-switch/_deps" "$root/../khdays-port-arm7/build-switch/_deps" "$HOME/Desktop/khdays-port-arm7/build-switch/_deps"; do
    [ -z "$deps" ] && [ -f "$d/dr_libs-src/dr_flac.h" ] && deps=$d
done
[ -n "$deps" ] || { echo "sound_early_test.sh: SKIPPED (no dr_libs)"; exit 0; }
src="$root/tools/tests/sound_early_test.c $root/port/sound/replace.c $root/port/sound/third_party_decoders.c"
opt="-O1 -g -std=gnu11 -w -I$root/port/host/switch/include -I$root/port/host/switch -I$root/port -I$deps/dr_libs-src -I$deps/stb-src"
case $(uname) in Darwin) link="-Wl,-undefined,dynamic_lookup";; *) link="-Wl,--unresolved-symbols=ignore-all";; esac
cc $opt -o "$out/t" $src $link -lpthread -lm || exit 1
cc $opt -fsanitize=address,undefined -o "$out/asan" $src $link -lpthread -lm || exit 1
cc $opt -fsanitize=thread -o "$out/tsan" $src $link -lpthread -lm || exit 1
cc $opt -DSOUND_EARLY_SABOTAGE -o "$out/s" $src $link -lpthread -lm || exit 1
for b in t asan tsan; do "$out/$b" "$out" > "$out/$b.log" 2>&1 || { tail -40 "$out/$b.log"; echo "sound_early_test.sh: FAIL ($b)"; exit 1; }; done
"$out/s" "$out" > /dev/null 2>&1 && { echo "sound_early_test.sh: the sabotage PASSED (it must FAIL)"; exit 1; }
rm -f "$out/song.flac" "$out/blip.flac"
echo "sound_early_test.sh: PASS (sanitizers clean, sabotage caught)"
