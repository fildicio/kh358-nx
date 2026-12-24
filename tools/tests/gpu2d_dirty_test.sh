#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# gpu2d_dirty's host test (tools/tests/gpu2d_dirty_test.c): the rectangle must PASS its own build,
# and the -DGPU2D_DIRTY_SABOTAGE build (the old place of a changed element left out: ghosts) must be
# caught by it -- FAIL, exit 1. Expects nothing of the environment but cc.
#     tools/tests/gpu2d_dirty_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/gpu2d_dirty"
mkdir -p "$out"
cc -O2 -std=c11 -o "$out/test" "$root/tools/tests/gpu2d_dirty_test.c" "$root/port/host/switch/gpu2d_dirty.c" -lm || exit 1
cc -O2 -std=c11 -DGPU2D_DIRTY_SABOTAGE -o "$out/sab" "$root/tools/tests/gpu2d_dirty_test.c" \
    "$root/port/host/switch/gpu2d_dirty.c" -lm || exit 1
if ! "$out/test"; then
    echo "gpu2d_dirty_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "gpu2d_dirty_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "gpu2d_dirty_test.sh: PASS (plain passes, sabotage caught)"
