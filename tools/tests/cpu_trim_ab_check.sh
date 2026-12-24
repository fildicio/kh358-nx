#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# CPU_TRIM's grep-check: the ab lesson's proofs (no build needed, only grep and awk).
#  1. cpu_trim = ab must advance: its `== 2` sits in the ++lever_turn gate in
#     compose2d_deko3d.c (outside it the lever would stay on one mode forever -- the lesson
#     that cost the last agent a hardware run).
#  2. the cpu_trim lines' ab label is the window that JUST ran (the lines print after the
#     flip: khdays_switch_cpu_trim_on()'s answer is the next window's, so the label inverts).
#  3. tutorial and movie scenes keep today's behaviour (display.c's ui_frame tells the parts'
#     collects which situation they run in; the cuts only keep anything in a plain one).
#     tools/tests/cpu_trim_ab_check.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
compose="$root/port/host/switch/compose2d_deko3d.c"
display="$root/port/runtime/display/display.c"
profile="$root/port/host/switch/profile_switch.c"
fail=0

gate=$(awk '/hd_2d_fast == 2/{inside=1} inside{print} inside && /\+\+lever_turn;/{exit}' "$compose")
if ! printf '%s\n' "$gate" | grep -q 'cpu_trim == 2'; then
    echo "cpu_trim_ab_check.sh: FAIL -- cpu_trim == 2 is not in the ++lever_turn gate (its ab lever would never turn)"
    fail=1
fi
if ! printf '%s\n' "$gate" | grep -q '++lever_turn;'; then
    echo "cpu_trim_ab_check.sh: FAIL -- the gate block was not found"
    fail=1
fi

if ! grep -q 'khdays_switch_cpu_trim_on() ? "off" : "on"' "$compose"; then
    echo "cpu_trim_ab_check.sh: FAIL -- the cpu_trim lines do not print the window that just ran (the flipped turn's inversion)"
    fail=1
fi

if ! grep -q 'khdays_ui_situation(p->situation.tutorial' "$display"; then
    echo "cpu_trim_ab_check.sh: FAIL -- ui_frame no longer tells the collects which situation they run in (tutorial/movie keep today's behaviour)"
    fail=1
fi

if ! grep -q 'settings.cpu_trim = 2' "$profile"; then
    echo "cpu_trim_ab_check.sh: FAIL -- settings.ini's cpu_trim = ab is not parsed"
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "cpu_trim_ab_check.sh: PASS (the turn advances, the label is the window that ran, tutorial/movie plain)"
