#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# PIC2's grep-check: the ab lesson's proofs (no build needed, only grep and awk).
#  1. pic_fast = ab must advance: its `== 2` sits in the ++lever_turn gate in
#     compose2d_deko3d.c (outside it the lever would stay on one mode forever -- the lesson
#     that cost the last agent a hardware run).
#  2. the pic_fast ab line's label is the window that JUST ran: the line prints AFTER the flip
#     (its call sits after ++lever_turn in the boundary block) and the label is the inversion
#     of the lever's post-flip answer (pic_fast.h's khdays_pic_fast_ab_says, host-tested in
#     tools/tests/pic_fast_test.c -- its -DPIC_FAST_SABOTAGE build turns the label into the
#     ab lesson's lie and the test catches it).
#  3. pic_fast's ab turn is the lever turn (khdays_switch_pic_fast_on() -- lever_turn's bit 0),
#     the turn every picture's routing decision reads.
#  4. settings.ini's pic_fast = off|on|ab is parsed (ab = 2).
#     tools/tests/pic_ab_check.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
compose="$root/port/host/switch/compose2d_deko3d.c"
screen="$root/port/host/switch/onescreen_deko3d.c"
profile="$root/port/host/switch/profile_switch.c"
fast="$root/port/host/switch/pic_fast.h"
fail=0

gate=$(awk '/hd_2d_fast == 2/{inside=1} inside{print} inside && /\+\+lever_turn;/{exit}' "$compose")
if ! printf '%s\n' "$gate" | grep -q 'pic_fast == 2'; then
    echo "pic_ab_check.sh: FAIL -- pic_fast == 2 is not in the ++lever_turn gate (its ab lever would never turn)"
    fail=1
fi
if ! printf '%s\n' "$gate" | grep -q '++lever_turn;'; then
    echo "pic_ab_check.sh: FAIL -- the gate block was not found"
    fail=1
fi

if ! grep -q 'khdays_pic_fast_ab_says(khdays_switch_pic_fast_on())' "$compose"; then
    echo "pic_ab_check.sh: FAIL -- the pic_fast ab line does not label from the flipped turn (the inversion of it)"
    fail=1
fi
flip=$(grep -n '++lever_turn;' "$compose" | head -1 | cut -d: -f1)
line=$(grep -n 'khdays_onescreen_nx_fast_log' "$compose" | head -1 | cut -d: -f1)
if [ -z "$flip" ] || [ -z "$line" ] || [ "$line" -le "$flip" ]; then
    echo "pic_ab_check.sh: FAIL -- the pic_fast ab line does not print AFTER the flip (the label would name the wrong window)"
    fail=1
fi

if ! grep -q 'return turn_on ? "off" : "on";' "$fast"; then
    echo "pic_ab_check.sh: FAIL -- khdays_pic_fast_ab_says no longer inverts (the label names the window that starts, not the one that ran)"
    fail=1
fi

if ! grep -q 'khdays_pic_fast_active(khdays_switch_settings()->pic_fast, khdays_switch_pic_fast_on()' "$screen"; then
    echo "pic_ab_check.sh: FAIL -- the picture's routing no longer reads the lever turn (khdays_switch_pic_fast_on)"
    fail=1
fi
if ! grep -q 'return setting == 2 ? (int)(lever_turn & 1u) : setting;' "$compose"; then
    echo "pic_ab_check.sh: FAIL -- the ab turns do not come from lever_turn's bit 0"
    fail=1
fi

if ! grep -q 'settings.pic_fast = 2' "$profile"; then
    echo "pic_ab_check.sh: FAIL -- settings.ini's pic_fast = ab is not parsed"
    fail=1
fi

# PICSLIM: pic_slim_anim = ab follows the same lesson (the turn gate, the just-ran label, the parse).
if ! printf '%s\n' "$gate" | grep -q 'pic_slim_anim == 2'; then
    echo "pic_ab_check.sh: FAIL -- pic_slim_anim == 2 is not in the ++lever_turn gate (its ab lever would never turn)"
    fail=1
fi
if ! grep -q 'khdays_pic_fast_ab_says(khdays_switch_pic_slim_anim_on())' "$compose"; then
    echo "pic_ab_check.sh: FAIL -- the pic_slim_anim ab line does not label from the flipped turn (the inversion of it)"
    fail=1
fi
sanim=$(grep -n 'khdays_onescreen_nx_sanim_log' "$compose" | head -1 | cut -d: -f1)
if [ -z "$sanim" ] || [ "$sanim" -le "$flip" ]; then
    echo "pic_ab_check.sh: FAIL -- the pic_slim_anim ab line does not print AFTER the flip (the label would name the wrong window)"
    fail=1
fi
if ! grep -q 'khdays_pic_rest_full_anim' "$screen"; then
    echo "pic_ab_check.sh: FAIL -- the picture's routing does not use pic_slim_anim's rule (khdays_pic_rest_full_anim)"
    fail=1
fi
if ! grep -q 'khdays_pic_slim_anim_active(khdays_switch_settings()->pic_slim_anim, khdays_switch_pic_slim_anim_on())' "$screen"; then
    echo "pic_ab_check.sh: FAIL -- the picture's routing no longer reads the lever turn (khdays_switch_pic_slim_anim_on)"
    fail=1
fi
if ! grep -q 'settings.pic_slim_anim = 2' "$profile"; then
    echo "pic_ab_check.sh: FAIL -- settings.ini's pic_slim_anim = ab is not parsed"
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "pic_ab_check.sh: PASS (the turn advances, the label is the window that ran, the lever turn drives the routing)"
