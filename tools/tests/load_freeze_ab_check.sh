#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# LOAD_FREEZE's grep-check: the ab lesson's proofs (no build needed, only grep and awk).
#  1. load_freeze = ab must advance: its `== 2` sits in the ++lever_turn gate in
#     compose2d_deko3d.c (outside it the lever would stay on one mode forever -- the lesson
#     that cost an agent a hardware run).
#  2. the load_freeze line's ab label is the window that JUST ran (the line prints after the
#     flip: khdays_switch_load_freeze_on()'s answer is the next window's, so the label inverts).
#  3. settings.ini's load_freeze = ab is parsed.
#  4. the new source is in the Switch build's list (port/switch/CMakeLists.txt): the rule the
#     last agent got wrong.
#     tools/tests/load_freeze_ab_check.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
compose="$root/port/host/switch/compose2d_deko3d.c"
profile="$root/port/host/switch/profile_switch.c"
switch_cmake="$root/port/switch/CMakeLists.txt"
fail=0

gate=$(awk '/hd_2d_fast == 2/{inside=1} inside{print} inside && /\+\+lever_turn;/{exit}' "$compose")
if ! printf '%s\n' "$gate" | grep -q 'load_freeze == 2'; then
    echo "load_freeze_ab_check.sh: FAIL -- load_freeze == 2 is not in the ++lever_turn gate (its ab lever would never turn)"
    fail=1
fi
if ! printf '%s\n' "$gate" | grep -q '++lever_turn;'; then
    echo "load_freeze_ab_check.sh: FAIL -- the gate block was not found"
    fail=1
fi

if ! grep -q 'khdays_switch_load_freeze_on() ? "off" : "on"' "$compose"; then
    echo "load_freeze_ab_check.sh: FAIL -- the load_freeze ab line does not print the window that just ran (the flipped turn's inversion)"
    fail=1
fi

if ! grep -q 'settings.load_freeze = 2' "$profile"; then
    echo "load_freeze_ab_check.sh: FAIL -- settings.ini's load_freeze = ab is not parsed"
    fail=1
fi

if ! grep -q 'runtime/core/load_freeze.c' "$switch_cmake"; then
    echo "load_freeze_ab_check.sh: FAIL -- load_freeze.c is not in port/switch/CMakeLists.txt (the Switch build would not compile it)"
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "load_freeze_ab_check.sh: PASS (the turn advances, the label is the window that ran, the settings parse, the source is listed)"
