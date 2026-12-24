#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# TAIL2D's gpu2d_slice grep-check (the ab lesson's proofs, no build needed -- only grep and awk).
#  1. gpu2d_slice = ab must advance: its `== 2` sits in the ++lever_turn gate in
#     compose2d_deko3d.c (outside it the lever would stay in one mode forever -- the lesson
#     that cost an agent a hardware run).
#  2. the gpu2d_slice ab line's label is the window that JUST ran (the line prints after the
#     flip: gpu2d_slice_on()'s answer is the next window's, so the label inverts).
#  3. tutorial and movie scenes never slice (the compose's own guard keeps their frames whole).
#  4. settings.ini's gpu2d_slice = ab parses.
#  5. the new gpu2d_slice.c is in the Switch target's CMakeLists (the rule: a .c out of it
#     links only on the host).
#     tools/tests/gpu2d_slice_ab_check.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
compose="$root/port/host/switch/compose2d_deko3d.c"
profile="$root/port/host/switch/profile_switch.c"
cmake="$root/port/switch/CMakeLists.txt"
fail=0

gate=$(awk '/hd_2d_fast == 2/{inside=1} inside{print} inside && /\+\+lever_turn;/{exit}' "$compose")
if ! printf '%s\n' "$gate" | grep -q 'gpu2d_slice == 2'; then
    echo "gpu2d_slice_ab_check.sh: FAIL -- gpu2d_slice == 2 is not in the ++lever_turn gate (its ab lever would never turn)"
    fail=1
fi
if ! printf '%s\n' "$gate" | grep -q '++lever_turn;'; then
    echo "gpu2d_slice_ab_check.sh: FAIL -- the gate block was not found"
    fail=1
fi

if ! grep -q 'gpu2d_slice_on() ? "off" : "on"' "$compose"; then
    echo "gpu2d_slice_ab_check.sh: FAIL -- the gpu2d_slice ab line does not print the window that just ran (the flipped turn's inversion)"
    fail=1
fi

if ! grep -q '!p->situation.tutorial && !p->situation.movie' "$compose"; then
    echo "gpu2d_slice_ab_check.sh: FAIL -- tutorial/movie scenes no longer sit the slice out"
    fail=1
fi

if ! grep -q 'settings.gpu2d_slice = 2' "$profile"; then
    echo "gpu2d_slice_ab_check.sh: FAIL -- settings.ini's gpu2d_slice = ab is not parsed"
    fail=1
fi

if ! grep -q 'gpu2d_slice.c' "$cmake"; then
    echo "gpu2d_slice_ab_check.sh: FAIL -- gpu2d_slice.c is not in port/switch/CMakeLists.txt (the Switch would not link it)"
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "gpu2d_slice_ab_check.sh: PASS (the turn advances, the label is the window that ran, tutorial/movie whole, parsed, linked)"
