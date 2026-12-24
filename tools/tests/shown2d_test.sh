#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# gpu2d_shown's host test (tools/tests/shown2d_test.c): the shown-tile set must cover every engine-B dot the
# one-screen pass reads (3 x 3 margin), never be empty while a shape reads engine B, and its rects must be
# grid-aligned and non-overlapping; the -DSHOWN2D_SABOTAGE build (the edge tiles left out) must be caught by
# it -- FAIL, exit 1. The grep checks prove the ab-lever lesson's wiring: gpu2d_shown == 2 advances the turn
# (look up to 40 lines above ++lever_turn) and the ab line names the window that ran. Needs nothing but cc.
#     tools/tests/shown2d_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/shown2d"
mkdir -p "$out"
src="$root/tools/tests/shown2d_test.c $root/port/host/switch/shown2d.c"
incs="-I$root/port/host/switch -I$root/port"
cc -O2 -std=c11 -o "$out/test" $src $incs -lm || exit 1
cc -O2 -std=c11 -DSHOWN2D_SABOTAGE -o "$out/sab" $src $incs -lm || exit 1
if ! "$out/test"; then
    echo "shown2d_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab" >/dev/null; then
    echo "shown2d_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
gate=$(grep -n '++lever_turn' "$root/port/host/switch/compose2d_deko3d.c" | head -1 | cut -d: -f1)
if [ -z "$gate" ]; then
    echo "shown2d_test.sh: no ++lever_turn gate found"
    exit 1
fi
if ! awk -v to="$gate" 'NR > to - 40 && NR < to && /gpu2d_shown == 2/' \
    "$root/port/host/switch/compose2d_deko3d.c" | grep -q .; then
    echo "shown2d_test.sh: gpu2d_shown == 2 is not in the ++lever_turn gate (the ab turn never advances)"
    exit 1
fi
if ! grep -q 'gpu2d_shown ab: %s' "$root/port/host/switch/compose2d_deko3d.c"; then
    echo "shown2d_test.sh: no gpu2d_shown ab: line"
    exit 1
fi
# the window is set from the one-screen pass's own shapes at every call site, the guess path whole
if ! grep -q 'khdays_compose2d_nx_b_shown(one != NULL' "$root/port/host/switch/onescreen_switch.c"; then
    echo "shown2d_test.sh: onescreen_switch.c does not set the window from the draw's shapes"
    exit 1
fi
echo "shown2d_test.sh: PASS (plain passes, sabotage caught, the ab gate and the ab line wired)"
