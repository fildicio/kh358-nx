#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# PARTIAL2D's host test (tools/tests/partial2d_test.c): the partial compose's model must PASS its
# own build, and the -DPARTIAL2D_SABOTAGE build (the compose before's quads' rectangles left out of
# the union: a moved quad ghosts, a vanished one leaves its blend) must be caught by it -- FAIL,
# exit 1. Expects nothing of the environment but cc.
#     tools/tests/partial2d_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/partial2d"
mkdir -p "$out"
cc -O2 -std=c11 -o "$out/test" "$root/tools/tests/partial2d_test.c" "$root/port/host/switch/gpu2d_dirty.c" -lm || exit 1
cc -O2 -std=c11 -DPARTIAL2D_SABOTAGE -o "$out/sab" "$root/tools/tests/partial2d_test.c" \
    "$root/port/host/switch/gpu2d_dirty.c" -lm || exit 1
if ! "$out/test"; then
    echo "partial2d_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "partial2d_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "partial2d_test.sh: PASS (plain passes, sabotage caught)"
