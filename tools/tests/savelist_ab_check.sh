#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# SAVELIST's grep-check: the ab lesson's proofs (no build needed, only grep and awk).
#  1. hd_save_list = ab must advance: its `== 2` sits in the ++lever_turn gate in
#     compose2d_deko3d.c (outside it the lever would stay on one mode forever -- the lesson
#     that cost the last agent a hardware run).
#  2. the save list line's ab label is the window that JUST ran (the line prints after the
#     flip: khdays_switch_hd_save_list_on()'s answer is the next window's, so the label inverts).
#  3. settings.ini's hd_save_list = ab is parsed (2), and the Switch guard sits behind the
#     helper (off: the guard stays, byte-identical today).
#     tools/tests/savelist_ab_check.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
compose="$root/port/host/switch/compose2d_deko3d.c"
profile="$root/port/host/switch/profile_switch.c"
savelist="$root/port/runtime/menus/savelist.c"
fail=0

gate=$(awk '/hd_2d_fast == 2/{inside=1} inside{print} inside && /\+\+lever_turn;/{exit}' "$compose")
if ! printf '%s\n' "$gate" | grep -q 'hd_save_list == 2'; then
    echo "savelist_ab_check.sh: FAIL -- hd_save_list == 2 is not in the ++lever_turn gate (its ab lever would never turn)"
    fail=1
fi
if ! printf '%s\n' "$gate" | grep -q '++lever_turn;'; then
    echo "savelist_ab_check.sh: FAIL -- the gate block was not found"
    fail=1
fi

if ! grep -q 'khdays_switch_hd_save_list_on() ? "off" : "on"' "$compose"; then
    echo "savelist_ab_check.sh: FAIL -- the save list ab line does not print the window that just ran (the flipped turn's inversion)"
    fail=1
fi

if ! grep -q 'settings.hd_save_list = 2' "$profile"; then
    echo "savelist_ab_check.sh: FAIL -- settings.ini's hd_save_list = ab is not parsed"
    fail=1
fi

if ! grep -q 'khdays_switch_hd_save_list_on()' "$savelist"; then
    echo "savelist_ab_check.sh: FAIL -- the Switch guard is not behind khdays_switch_hd_save_list_on()"
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "savelist_ab_check.sh: PASS (the turn advances, the label is the window that ran, ab parsed, the guard gated)"
