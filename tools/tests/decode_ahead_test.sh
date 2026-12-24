#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# DECODE_AHEAD's host test (tools/tests/decode_ahead_test.c): the pictures decoded at a texture
# file's load must reach the first draw byte for byte as the on-demand decode would, decoded at
# the warm, capped by decode_ahead_mb (falling back to first draw), and nothing runs with the
# lever off -- and the -DDECODE_AHEAD_SABOTAGE build of decode_ahead.cpp (the picture queued
# under its relative name, so the read takes nothing) must be caught: FAIL, exit 1. Expects
# nothing of the environment but cc/c++.
#     tools/tests/decode_ahead_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/decode_ahead"
mkdir -p "$out"
cxx=${CXX:-c++}
cc=${CC:-cc}
cflags="-O2 -std=c11 -I $root/port/host/switch/include -I $root/tools/tests -I $root/tools/tests/decode_ahead_stub"
cxxflags="-O2 -std=c++17 -I $root/port/host/switch/include -I $root/tools/tests -I $root/tools/tests/decode_ahead_stub"

build() {
    dir="$out/$1"
    sab=
    [ "$1" = sab ] && sab=-DDECODE_AHEAD_SABOTAGE
    [ "$1" = names-sab ] && sab=-DDECODE_AHEAD_NAMES_SABOTAGE
    mkdir -p "$dir"
    $cc $cflags -c "$root/port/host/render/png_io.c" -o "$dir/png_io.o" || exit 1
    $cc $cflags -c "$root/tools/tests/decode_ahead_test.c" -o "$dir/test.o" || exit 1
    $cxx $cxxflags $sab -c "$root/port/runtime/mods/decode_ahead.cpp" -o "$dir/decode_ahead.o" || exit 1
    $cxx -o "$dir/test" "$dir/png_io.o" "$dir/test.o" "$dir/decode_ahead.o" || exit 1
}

build plain || exit 1
build sab || exit 1
build names-sab || exit 1
if ! "$out/plain/test"; then
    echo "decode_ahead_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab/test" > "$out/sab.log" 2>&1; then
    echo "decode_ahead_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
if "$out/names-sab/test" > "$out/names-sab.log" 2>&1; then
    echo "decode_ahead_test.sh: the name-form sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "decode_ahead_test.sh: PASS (plain passes, both sabotages caught)"
