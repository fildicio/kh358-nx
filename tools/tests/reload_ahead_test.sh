#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# reload_ahead_test: hd_reload_ahead, plain, under the address sanitizer, and its sabotage (must FAIL); under the thread
# sanitizer with RELOAD_AHEAD_TSAN=1 (its report is read by hand: textures.c reads `state' without a lock by design).
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/reload_ahead"; mkdir -p "$out"
fail() { echo "reload_ahead_test.sh: $1"; exit 1; }
incs="-I$root/port/host/switch/include -I$root/port/host/switch -I$root/port"
src="$root/tools/tests/reload_ahead_test.c $root/port/gfx/mips.c"
build() { o=$1; shift; cc -std=c11 -D_strdup=strdup $incs "$@" -o "$out/$o" $src -lpthread -lm || exit 1; }
build test -O2; build asan -O1 -g -fsanitize=address,undefined; build sab -O2 -DRELOAD_AHEAD_SABOTAGE
"$out/test" || fail "the plain build FAILED"
"$out/asan" || fail "the address sanitizer's build FAILED"
"$out/sab" >/dev/null 2>&1 && fail "the sabotage build PASSED (the test must catch it)"
if [ "${RELOAD_AHEAD_TSAN:-0}" = 1 ]; then build tsan -O1 -g -fsanitize=thread; "$out/tsan"; fi
grep -q 'khdays_reload_ahead(id, entries' "$root/port/host/switch/hd_deko3d.c" || fail "place_wanted does not share"
echo "reload_ahead_test.sh: PASS (plain passes, sabotage caught)"
