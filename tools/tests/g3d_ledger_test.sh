#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# g3d_ledger's tests: the swap notes, the third-swap drop marking the oldest list, the text, the rate limit
# (g3d_ledger_test.c; the NODROP sabotage must FAIL), and the wiring (g3d_geometry.c, models.cpp, native3d_deko3d.c).
#     tools/tests/g3d_ledger_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/g3d_ledger"
mkdir -p "$out"
fail() { echo "g3d_ledger_test.sh: $1"; exit 1; }
build() { cc -O2 -std=c11 -Wall -Wextra -I "$root/port/gfx" $2 -o "$out/$1" "$root/tools/tests/g3d_ledger_test.c" || exit 1; }
build test ""
build sab1 -DG3D_LEDGER_SABOTAGE_NODROP
"$out/test" || fail "the plain build FAILED (it must PASS)"
"$out/sab1" 2>/dev/null && fail "the sabotaged build PASSED (the test must catch it)"
g="$root/port/gfx/g3d_geometry.c"
grep -qF 'g3d_ledger_dropped(&ledger, closed_swap[0]);' "$g" || fail "the drop does not mark the oldest closed list"
grep -qF 'g3d_ledger_shown(&ledger, closed_swap[0]);' "$g" || fail "the VBlank does not mark the list shown"
grep -qF 'g3d_ledger_swap(&ledger, &ledger_live' "$g" || fail "the swap does not take a note"
grep -qF 'khdays_g3d_ledger_shape(eaten, depth);' "$root/port/runtime/mods/models.cpp" || fail "the shape lists are not counted"
grep -qF 'khdays_g3d_ledger_draw(' "$root/port/runtime/mods/models.cpp" || fail "the draws are not counted"
grep -qF 'log_present("flashdiag:' "$root/port/host/switch/native3d_deko3d.c" || fail "the flashdiag line is missing"
echo "g3d_ledger_test.sh: PASS (plain passes, the sabotage caught)"
