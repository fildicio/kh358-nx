#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# CUT3D's grep-check: the ab lesson's proofs (no build needed, only grep and awk).
#  1. gpu3d_trim = ab must advance: its `== 2` sits in the ++lever_turn gate in
#     compose2d_deko3d.c (outside it the lever would stay on one mode forever -- the lesson
#     that cost the last agent a hardware run).
#  2. the gpu3d_trim line's ab label is the window that JUST ran (the line prints after the
#     flip: khdays_switch_gpu3d_trim_on()'s answer is the next window's, so the label inverts).
#  3. tutorial and movie scenes keep today's behaviour (gpu3d_trim.c's guard, both passes).
#  4. settings.ini's gpu3d_trim = off|on|ab is parsed (ab = 2).
#     tools/tests/gpu3d_trim_ab_check.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
compose="$root/port/host/switch/compose2d_deko3d.c"
trim="$root/port/host/switch/gpu3d_trim.c"
profile="$root/port/host/switch/profile_switch.c"
fail=0

gate=$(awk '/hd_2d_fast == 2/{inside=1} inside{print} inside && /\+\+lever_turn;/{exit}' "$compose")
if ! printf '%s\n' "$gate" | grep -q 'gpu3d_trim == 2'; then
    echo "gpu3d_trim_ab_check.sh: FAIL -- gpu3d_trim == 2 is not in the ++lever_turn gate (its ab lever would never turn)"
    fail=1
fi
if ! printf '%s\n' "$gate" | grep -q '++lever_turn;'; then
    echo "gpu3d_trim_ab_check.sh: FAIL -- the gate block was not found"
    fail=1
fi

if ! grep -q 'khdays_switch_gpu3d_trim_on() ? "off" : "on"' "$compose"; then
    echo "gpu3d_trim_ab_check.sh: FAIL -- the gpu3d_trim ab line does not print the window that just ran (the flipped turn's inversion)"
    fail=1
fi

if ! grep -q 'situation.tutorial != 0 || ' "$trim" || ! grep -q 'situation.movie != 0' "$trim"; then
    echo "gpu3d_trim_ab_check.sh: FAIL -- tutorial/movie scenes no longer keep today's behaviour in gpu3d_trim.c"
    fail=1
fi

if ! grep -q 'settings.gpu3d_trim = 2' "$profile"; then
    echo "gpu3d_trim_ab_check.sh: FAIL -- settings.ini's gpu3d_trim = ab is not parsed"
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "gpu3d_trim_ab_check.sh: PASS (the turn advances, the label is the window that ran, tutorial/movie as before)"
