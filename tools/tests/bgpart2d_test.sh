#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# BGPART's host test (tools/tests/bgpart2d_test.c): the BG-pages-only compose's runs must hold every
# changed dot of the real compose (plain build: PASS), and the -DBGPART2D_SABOTAGE build (dirty2d.c's
# map entries ignored) must be caught by it -- FAIL, exit 1. The grep checks prove the ab-lever
# lesson's wiring: gpu2d_bgpart == 2 advances the turn, the ab line names the window that ran, and
# the trigger passes the tutorial/movie scenes. Expects nothing of the environment but cc.
#     tools/tests/bgpart2d_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/bgpart2d"
mkdir -p "$out"
incs="-I$root/port/host/switch -I$root/port/host/switch/gl2d -I$root/port"
cc -O2 -g -fsanitize=address,undefined -fno-sanitize-recover=all -std=c11 -o "$out/test" "$root/tools/tests/bgpart2d_test.c" "$root/port/host/switch/dirty2d.c" \
    $incs -lm || exit 1
cc -O2 -g -fsanitize=address,undefined -fno-sanitize-recover=all -std=c11 -DBGPART2D_SABOTAGE -o "$out/sab" "$root/tools/tests/bgpart2d_test.c" \
    "$root/port/host/switch/dirty2d.c" $incs -lm || exit 1
if ! "$out/test"; then
    echo "bgpart2d_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "bgpart2d_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
# the ab-lever lesson: the turn must advance for gpu2d_bgpart = ab, or value 2 never turns on
gate=$(grep -n '++lever_turn' "$root/port/host/switch/compose2d_deko3d.c" | head -1 | cut -d: -f1)
if [ -z "$gate" ]; then
    echo "bgpart2d_test.sh: no ++lever_turn gate found"
    exit 1
fi
if ! awk -v to="$gate" 'NR > to - 60 && NR < to && /gpu2d_bgpart == 2/' \
    "$root/port/host/switch/compose2d_deko3d.c" | grep -q .; then
    echo "bgpart2d_test.sh: gpu2d_bgpart == 2 is not in the ++lever_turn gate (the ab turn never advances)"
    exit 1
fi
# the ab line's label names the window that just ran (printed after the flip)
if ! grep -q 'gpu2d_bgpart ab: %s' "$root/port/host/switch/compose2d_deko3d.c"; then
    echo "bgpart2d_test.sh: no gpu2d_bgpart ab: line"
    exit 1
fi
# the trigger must see the tutorial and the movie scenes (they compose whole)
if ! grep -q 'khdays_bgpart_verdict(fail_mask, p->situation.tutorial, p->situation.movie)' \
    "$root/port/host/switch/compose2d_deko3d.c"; then
    echo "bgpart2d_test.sh: the trigger does not pass the tutorial/movie scenes"
    exit 1
fi
echo "bgpart2d_test.sh: PASS (plain passes, sabotage caught, the ab gate and the scenes' gate wired)"
