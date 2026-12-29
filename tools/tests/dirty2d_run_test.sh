#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# dirty2d_run_test: the kept pixels of hd_2d_dirty / hd_2d_reuse and gpu2d_settle's wait, plain and its three sabotages.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/dirty2d_run"; mkdir -p "$out"
fail() { echo "dirty2d_run_test.sh: $1"; exit 1; }
src="$root/tools/tests/dirty2d_run_test.c $root/port/host/switch/dirty2d.c"
cc -O2 -std=c11 -I "$root/port/host/switch" -o "$out/test" $src -lm || exit 1
cc -O2 -std=c11 -DSETTLE_SABOTAGE -I "$root/port/host/switch" -o "$out/sab" $src -lm || exit 1
"$out/test" || fail "the plain build FAILED"
"$out/test" sabotage >/dev/null || fail "the first sabotage was missed"
"$out/test" sabotage2 >/dev/null || fail "the second sabotage was missed"
"$out/sab" >/dev/null && fail "the owed compose never made PASSED (the test must catch it)"
grep -q 'khdays_dirty2d_idle(&runs\[e\], same)' "$root/port/host/switch/compose2d_deko3d.c" || fail "gpu2d_settle is not wired"
echo "dirty2d_run_test.sh: PASS (plain passes, sabotages caught)"
