#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# UIFIXES's grep-check: the ab lesson's proofs (no build needed, only grep and awk).
#  1. ui_fixes = ab must advance: its `== 2` sits in the ++lever_turn gate in
#     compose2d_deko3d.c (outside it the lever would stay on one mode forever -- the lesson
#     that cost the last agent a hardware run).
#  2. the ui_fixes line's ab label is the window that JUST ran (the line prints after the
#     flip: khdays_switch_ui_fixes_on()'s answer is the next window's, so the label inverts).
#  3. tutorial and movie scenes keep today's behaviour: the lever asks the situation
#     (khdays_situation_tutorial_or_movie) and the partial composes still guard theirs.
#  4. settings.ini's ui_fixes = ab is parsed.
#     tools/tests/ui_fixes_ab_check.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
compose="$root/port/host/switch/compose2d_deko3d.c"
screen="$root/port/host/switch/onescreen_switch.c"
profile="$root/port/host/switch/profile_switch.c"
fail=0

gate=$(awk '/hd_2d_fast == 2/{inside=1} inside{print} inside && /\+\+lever_turn;/{exit}' "$compose")
if ! printf '%s\n' "$gate" | grep -q 'ui_fixes == 2'; then
    echo "ui_fixes_ab_check.sh: FAIL -- ui_fixes == 2 is not in the ++lever_turn gate (its ab lever would never turn)"
    fail=1
fi
if ! printf '%s\n' "$gate" | grep -q '++lever_turn;'; then
    echo "ui_fixes_ab_check.sh: FAIL -- the gate block was not found"
    fail=1
fi

if ! grep -q 'khdays_switch_ui_fixes_on() ? "off" : "on"' "$compose"; then
    echo "ui_fixes_ab_check.sh: FAIL -- the ui_fixes ab line does not print the window that just ran (the flipped turn's inversion)"
    fail=1
fi

if ! grep -q 'khdays_situation_tutorial_or_movie()' "$compose"; then
    echo "ui_fixes_ab_check.sh: FAIL -- the ui_fixes lever no longer keeps today's behaviour in tutorial/movie scenes"
    fail=1
fi
if ! grep -q '!p->situation.tutorial && !p->situation.movie' "$screen"; then
    echo "ui_fixes_ab_check.sh: FAIL -- tutorial/movie scenes no longer keep the whole compose"
    fail=1
fi

if ! grep -q 'settings.ui_fixes = 2' "$profile"; then
    echo "ui_fixes_ab_check.sh: FAIL -- settings.ini's ui_fixes = ab is not parsed"
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "ui_fixes_ab_check.sh: PASS (the turn advances, the label is the window that ran, tutorial/movie kept, ab parsed)"
