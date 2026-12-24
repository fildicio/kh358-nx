#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# PICRASTER's host test (tools/tests/pic_raster_test.c): the quad path's CPU model must PASS against
# port/gfx/onescreen.h's walk, and the -DPIC_RASTER_SABOTAGE build (onescreen_raster.h's two hooks:
# the records forwards instead of backwards, an invisible texel drawn instead of the discard) must be
# caught by it -- FAIL, exit 1. Expects nothing of the environment but cc.
#     tools/tests/pic_raster_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/pic_raster"
mkdir -p "$out"
cc -O2 -std=c11 -I "$root/port" -I "$root/port/host/switch" -o "$out/test" "$root/tools/tests/pic_raster_test.c" -lm || exit 1
cc -O2 -std=c11 -DPIC_RASTER_SABOTAGE -I "$root/port" -I "$root/port/host/switch" -o "$out/sab" \
    "$root/tools/tests/pic_raster_test.c" -lm || exit 1
if ! "$out/test"; then
    echo "pic_raster_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "pic_raster_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "pic_raster_test.sh: PASS (plain passes, sabotage caught)"
