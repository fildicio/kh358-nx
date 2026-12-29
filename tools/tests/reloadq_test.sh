#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# reloadq_test: the texture reload worker's queue (FIFO, dedupe, bounded, frames waited) and a freed file-backed texture
# read again on the worker thread through the real textures.c (plain must PASS, the sabotage must FAIL), plus the wiring.
#     tools/tests/reloadq_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/reloadq"
mkdir -p "$out"
fail() { echo "reloadq_test.sh: $1"; exit 1; }
incs="-I$root/port/host/switch/include -I$root/port/host/switch -I$root/port"
src="$root/tools/tests/reloadq_test.c $root/port/gfx/mips.c"
cc -O2 -std=c11 -D_strdup=strdup $incs -o "$out/test" $src -lpthread -lm || exit 1
cc -O2 -std=c11 -D_strdup=strdup -DRELOADQ_SABOTAGE $incs -o "$out/sab" $src -lpthread -lm || exit 1
"$out/test" || fail "the plain build FAILED (it must PASS)"
"$out/sab" >/dev/null 2>&1 && fail "the sabotage build PASSED (the test must catch it)"
grep -qF 'khdays_textures_try_resident(' "$root/port/host/switch/hd_deko3d.c" || fail "place_wanted does not use the worker"
grep -qF 'khdays_textures_try_resident(' "$root/port/host/switch/native3d_deko3d.c" || fail "the opaque scan does not use the worker"
grep -qF 'khdays_switch_sys_pin(READERS_CORE, "' "$root/port/runtime/mods/textures.c" || fail "the worker is not pinned"
grep -qF 'khdays_textures_reload_stop(' "$root/port/host/switch/window_switch.c" || fail "shutdown does not join"
echo "reloadq_test.sh: PASS (plain passes, sabotage caught)"
