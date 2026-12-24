#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# textures_stale's host test (tools/tests/textures_stale_test.c): a mod texture must not stay attached to a
# VRAM slot after the game overwrites it -- shown() re-resolves the slot in place (nseen unchanged) and mark()'s
# answer memo must drop its stale answers then. The -DTEXTURES_STALE_SABOTAGE build (the memo kept across a
# re-resolution) must be caught by it -- FAIL, exit 1. Needs nothing but cc.
#     tools/tests/textures_stale_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/textures_stale"
mkdir -p "$out"
src="$root/tools/tests/textures_stale_test.c $root/port/runtime/mods/textures.c $root/port/gfx/mips.c"
incs="-I$root/port/host/switch/include -I$root/port/host/switch -I$root/port"
defs="-D_strdup=strdup"
libs="-lpthread -lm"
cc -O2 -std=c11 $defs -o "$out/test" $src $incs $libs || exit 1
cc -O2 -std=c11 $defs -DTEXTURES_STALE_SABOTAGE -o "$out/sab" $src $incs $libs || exit 1
if ! "$out/test"; then
    echo "textures_stale_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab" >/dev/null; then
    echo "textures_stale_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "textures_stale_test.sh: PASS (plain passes, the stale-memo sabotage caught)"
