#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# RAM_PRELOAD's grep-check: the ab lesson's proofs (no build needed, only grep and awk).
#  1. ram_preload = ab must advance: its `== 2` sits in the ++lever_turn gate in
#     compose2d_deko3d.c (outside it the lever would stay on one mode forever -- the lesson
#     that cost an agent a hardware run).
#  2. the ram_preload line's ab label is the window that JUST ran (the line prints after the
#     flip: khdays_switch_ram_preload_on()'s answer is the next window's, so the label inverts).
#  3. settings.ini's ram_preload = ab is parsed.
#  4. the new source is in the Switch build's list (port/switch/CMakeLists.txt): the rule the
#     last agent got wrong.
#     tools/tests/ram_preload_ab_check.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
compose="$root/port/host/switch/compose2d_deko3d.c"
profile="$root/port/host/switch/profile_switch.c"
switch_cmake="$root/port/switch/CMakeLists.txt"
fail=0

gate=$(awk '/hd_2d_fast == 2/{inside=1} inside{print} inside && /\+\+lever_turn;/{exit}' "$compose")
if ! printf '%s\n' "$gate" | grep -q 'ram_preload == 2'; then
    echo "ram_preload_ab_check.sh: FAIL -- ram_preload == 2 is not in the ++lever_turn gate (its ab lever would never turn)"
    fail=1
fi
if ! printf '%s\n' "$gate" | grep -q '++lever_turn;'; then
    echo "ram_preload_ab_check.sh: FAIL -- the gate block was not found"
    fail=1
fi

if ! grep -q 'khdays_switch_ram_preload_on() ? "off" : "on"' "$compose"; then
    echo "ram_preload_ab_check.sh: FAIL -- the ram_preload ab line does not print the window that just ran (the flipped turn's inversion)"
    fail=1
fi

if ! grep -q 'settings.ram_preload = 2' "$profile"; then
    echo "ram_preload_ab_check.sh: FAIL -- settings.ini's ram_preload = ab is not parsed"
    fail=1
fi

if ! grep -q 'runtime/core/ram_preload.c' "$switch_cmake"; then
    echo "ram_preload_ab_check.sh: FAIL -- ram_preload.c is not in port/switch/CMakeLists.txt (the Switch build would not compile it)"
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "ram_preload_ab_check.sh: PASS (the turn advances, the label is the window that ran, the settings parse, the source is listed)"
