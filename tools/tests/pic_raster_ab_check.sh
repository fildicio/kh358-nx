#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# PICRASTER's grep-check: the ab lesson's four proofs (no build needed, only grep and awk).
#  1. pic_raster = ab must advance: its `== 2` sits in the ++lever_turn gate in
#     compose2d_deko3d.c (outside it the lever would stay on one mode forever -- the lesson
#     that cost the last agent a hardware run).
#  2. the pic_raster line's ab label is the window that JUST ran (the line prints after the
#     flip: khdays_switch_pic_raster_on()'s answer is the next window's, so the label inverts
#     through pic_fast.h's khdays_pic_fast_ab_says).
#  3. tutorial and movie scenes keep today's picture pass (onescreen_switch.c's no_quads guard,
#     onescreen_deko3d.c's raster gate).
#  4. settings.ini's pic_raster = ab is parsed (profile_switch.c).
#     tools/tests/pic_raster_ab_check.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
compose="$root/port/host/switch/compose2d_deko3d.c"
screen="$root/port/host/switch/onescreen_switch.c"
deko="$root/port/host/switch/onescreen_deko3d.c"
profile="$root/port/host/switch/profile_switch.c"
fail=0

gate=$(awk '/pic_fast == 2/{inside=1} inside{print} inside && /\+\+lever_turn;/{exit}' "$compose")
if ! printf '%s\n' "$gate" | grep -q 'pic_raster == 2'; then
    echo "pic_raster_ab_check.sh: FAIL -- pic_raster == 2 is not in the ++lever_turn gate (its ab lever would never turn)"
    fail=1
fi
if ! printf '%s\n' "$gate" | grep -q '++lever_turn;'; then
    echo "pic_raster_ab_check.sh: FAIL -- the gate block was not found"
    fail=1
fi

if ! grep -q 'khdays_onescreen_nx_raster_log(khdays_pic_fast_ab_says(khdays_switch_pic_raster_on()))' "$compose"; then
    echo "pic_raster_ab_check.sh: FAIL -- the pic_raster ab line does not label the window that just ran (the flipped turn's inversion)"
    fail=1
fi

if ! grep -q 'draw.no_quads = p->situation.tutorial || p->situation.movie' "$screen"; then
    echo "pic_raster_ab_check.sh: FAIL -- tutorial/movie scenes no longer keep today's picture pass"
    fail=1
fi

if ! grep -q '!one->no_quads' "$deko"; then
    echo "pic_raster_ab_check.sh: FAIL -- the raster gate no longer holds tutorial/movie scenes back"
    fail=1
fi

if ! grep -q 'settings.pic_raster = 2' "$profile"; then
    echo "pic_raster_ab_check.sh: FAIL -- settings.ini's pic_raster = ab is not parsed"
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "pic_raster_ab_check.sh: PASS (the turn advances, the label is the window that ran, tutorial/movie whole)"
