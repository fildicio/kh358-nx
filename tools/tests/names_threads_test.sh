#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# names.cpp under several threads: plain and with the thread sanitizer must PASS; without its lock around the table, or
# with two threads reading one file twice, it must FAIL.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests"; mkdir -p "$out"
objs=""
for f in "$root"/assets/src/*.cpp; do
    case $f in */gltf.cpp|*/fbx.cpp|*/image.cpp|*/dds.cpp) continue;; esac
    o="$out/names_$(basename "$f" .cpp).o"; objs="$objs $o"
    [ "$o" -nt "$f" ] || c++ -std=c++20 -O1 -ffunction-sections -I "$root/assets/include" -c "$f" -o "$o"
done
build() { # name, source, flags...
    n=$1; from=$2; shift 2
    c++ -std=c++20 -O1 "$@" -I "$root/assets/include" -I "$root/port" -I "$root/port/runtime/mods" -I "$root/port/host/switch/include" \
        -include khdays_gcc.h -o "$out/$n" "$root/tools/tests/names_threads_test.cpp" "$from" "$out/names_stubs.cpp" $objs -Wl,-dead_strip
}
cat > "$out/names_stubs.cpp" <<'C'
#include "runtime/mods/fonts.h"
#include <cstdint>
extern "C" void khdays_textures_decode(uint32_t, const uint8_t *, uint32_t, const uint8_t *, uint32_t, const uint8_t *, uint32_t, uint8_t *) {}
C
# a broken copy may loop for ever in its damaged table: a minute, then it counts as caught
src="$root/port/runtime/mods/names.cpp"
build names_threads "$src" && "$out/names_threads"
build names_threads_t "$src" -g -fsanitize=thread && "$out/names_threads_t"
sed -e 's|"\.\./core/|"runtime/core/|; s|"\.\./sound/|"runtime/sound/|; s|"\.\./\.\./|"|; s/if (reading.insert(file).second)/reading.insert(file);/' "$src" > "$out/names_twice.cpp"
build names_twice "$out/names_twice.cpp"
if perl -e 'alarm 60; exec @ARGV' "$out/names_twice" > /dev/null 2>&1; then echo "FAIL: a file read twice was not caught"; exit 1; fi
sed -e 's|"\.\./core/|"runtime/core/|; s|"\.\./sound/|"runtime/sound/|; s|"\.\./\.\./|"|; s/    hold.lock();/    ;/' "$src" > "$out/names_nolock.cpp"
build names_nolock "$out/names_nolock.cpp" -g -fsanitize=thread
if perl -e 'alarm 60; exec @ARGV' "$out/names_nolock" > /dev/null 2>&1; then echo "FAIL: the table without its lock was not caught"; exit 1; fi
echo "names_threads_test.sh: PASS (plain and thread sanitizer; 2 sabotages caught)"
