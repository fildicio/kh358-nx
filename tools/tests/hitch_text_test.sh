#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# hitch_text's host test (tools/tests/hitch_text_test.c): the painted-tile cache keys (same key -> same
# pixels, any differing input -> miss, LRU bounds) -- plain build: PASS; the -DTILECACHE_SABOTAGE build
# (keys compared on eight bytes only) must be caught -- FAIL, exit 1. The grep checks prove the wiring: the
# ab turn advances for hitch_text = 2, the ab line names the window that ran, and the tile key holds every
# input paint_op reads. Needs nothing of the environment but cc.
#     tools/tests/hitch_text_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/hitch_text"
mkdir -p "$out"
incs="-I$root/port/ui"
src="$root/tools/tests/hitch_text_test.c $root/port/ui/hitch_text.c"
cc -O2 -std=c11 -DHITCH_TEXT_TEST -o "$out/test" $src $incs || exit 1
cc -O2 -std=c11 -DHITCH_TEXT_TEST -DTILECACHE_SABOTAGE -o "$out/sab" $src $incs || exit 1
if ! "$out/test"; then
    echo "hitch_text_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab" >/dev/null; then
    echo "hitch_text_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
c="$root/port/host/switch/compose2d_deko3d.c"
gate=$(grep -n '++lever_turn' "$c" | head -1 | cut -d: -f1)
if [ -z "$gate" ]; then
    echo "hitch_text_test.sh: no ++lever_turn gate found"
    exit 1
fi
if ! awk -v to="$gate" 'NR > to - 45 && NR < to && /hitch_text == 2/' "$c" | grep -q .; then
    echo "hitch_text_test.sh: hitch_text == 2 is not in the ++lever_turn gate (the ab turn never advances)"
    exit 1
fi
if ! grep -q 'hitch_text ab: %s (the window that just ran' "$c"; then
    echo "hitch_text_test.sh: no hitch_text ab: line"
    exit 1
fi
# the tile key must hold what paint_op reads: the glyph, its place, size, colour, the fit, the clip, the scale
for f in 'PUT(scale)' 'PUT(op->glyph)' 'PUT(op->x)' 'PUT(op->y)' 'PUT(op->w)' 'PUT(op->h)' 'PUT(colour)' \
    'PUT(factor)' 'PUT(cl)' 'PUT(ct)' 'PUT(cr)' 'PUT(cb)' 'PUT(resource)'; do
    if ! grep -qF "$f" "$root/port/ui/text.c"; then
        echo "hitch_text_test.sh: tile_key lacks $f"
        exit 1
    fi
done
echo "hitch_text_test.sh: PASS (plain passes, sabotage caught, the ab gate, the ab line and the tile key wired)"
