#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# DECODE_AHEAD's grep-check: the ab lesson's proofs (no build needed, only grep and awk).
#  1. decode_ahead = ab must advance: its `== 2` sits in the ++lever_turn gate in
#     compose2d_deko3d.c (outside it the lever would stay on one mode forever -- the lesson
#     that cost a hardware run).
#  2. the decode_ahead line's ab label is the window that JUST ran (the line prints after the
#     flip: khdays_switch_decode_ahead_on()'s answer is the next window's, so the label inverts).
#  3. settings.ini's decode_ahead = ab is parsed (and the byte cap with it).
#  4. the new file is in the Switch target's list (port/switch/CMakeLists.txt).
#     tools/tests/decode_ahead_ab_check.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
compose="$root/port/host/switch/compose2d_deko3d.c"
profile="$root/port/host/switch/profile_switch.c"
switch_cmakelists="$root/port/switch/CMakeLists.txt"
fail=0

gate=$(awk '/hd_2d_fast == 2/{inside=1} inside{print} inside && /\+\+lever_turn;/{exit}' "$compose")
if ! printf '%s\n' "$gate" | grep -q 'decode_ahead == 2'; then
    echo "decode_ahead_ab_check.sh: FAIL -- decode_ahead == 2 is not in the ++lever_turn gate (its ab lever would never turn)"
    fail=1
fi
if ! printf '%s\n' "$gate" | grep -q '++lever_turn;'; then
    echo "decode_ahead_ab_check.sh: FAIL -- the gate block was not found"
    fail=1
fi

if ! grep -q 'khdays_switch_decode_ahead_on() ? "off" : "on"' "$compose"; then
    echo "decode_ahead_ab_check.sh: FAIL -- the decode_ahead ab line does not print the window that just ran (the flipped turn's inversion)"
    fail=1
fi

if ! grep -q 'settings.decode_ahead = 2' "$profile"; then
    echo "decode_ahead_ab_check.sh: FAIL -- settings.ini's decode_ahead = ab is not parsed"
    fail=1
fi
if ! grep -q 'strcasecmp(key, "decode_ahead_mb")' "$profile"; then
    echo "decode_ahead_ab_check.sh: FAIL -- settings.ini's decode_ahead_mb is not parsed"
    fail=1
fi

if ! grep -q 'runtime/mods/decode_ahead.cpp' "$switch_cmakelists"; then
    echo "decode_ahead_ab_check.sh: FAIL -- runtime/mods/decode_ahead.cpp is not in port/switch/CMakeLists.txt (the Switch would not build it)"
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "decode_ahead_ab_check.sh: PASS (the turn advances, the label is the window that ran, the settings parse, the Switch target lists the file)"
