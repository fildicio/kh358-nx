#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# CPU2's grep-check: the ab lesson's three proofs (no build needed, only grep and awk).
#  1. cpu2 = ab must advance: its `== 2` sits in the ++lever_turn gate in
#     compose2d_deko3d.c (outside it the lever would stay on one mode forever -- the lesson
#     that cost the last agent a hardware run).
#  2. the cpu2 line's ab label is the window that JUST ran (the line prints after the
#     flip: khdays_switch_cpu2_on()'s answer is the next window's, so the label inverts).
#  3. tutorial and movie scenes keep marking as before (kh2_mission_panel.cpp's gate guard).
#     tools/tests/cpu2_ab_check.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
compose="$root/port/host/switch/compose2d_deko3d.c"
panel="$root/port/ui/kh2_mission_panel.cpp"
profile="$root/port/host/switch/profile_switch.c"
fail=0

gate=$(awk '/hd_2d_fast == 2/{inside=1} inside{print} inside && /\+\+lever_turn;/{exit}' "$compose")
if ! printf '%s\n' "$gate" | grep -q 'cpu2 == 2'; then
    echo "cpu2_ab_check.sh: FAIL -- cpu2 == 2 is not in the ++lever_turn gate (its ab lever would never turn)"
    fail=1
fi
if ! printf '%s\n' "$gate" | grep -q '++lever_turn;'; then
    echo "cpu2_ab_check.sh: FAIL -- the gate block was not found"
    fail=1
fi

if ! grep -q 'khdays_switch_cpu2_on() ? "off" : "on"' "$compose"; then
    echo "cpu2_ab_check.sh: FAIL -- the cpu2 ab line does not print the window that just ran (the flipped turn's inversion)"
    fail=1
fi

if ! grep -q 'khdays_switch_cpu2_on() && !context.tutorial && !context.movie' "$panel"; then
    echo "cpu2_ab_check.sh: FAIL -- tutorial/movie scenes no longer keep today's every-frame mark"
    fail=1
fi

if ! grep -q 'settings.cpu2 = 2' "$profile"; then
    echo "cpu2_ab_check.sh: FAIL -- settings.ini's cpu2 = ab is not parsed"
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "cpu2_ab_check.sh: PASS (the turn advances, the label is the window that ran, tutorial/movie as before)"
