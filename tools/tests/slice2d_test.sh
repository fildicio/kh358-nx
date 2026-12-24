#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# gpu2d_slice's host test (tools/tests/slice2d_test.c): the bands and the state machine must PASS
# their own build, and the -DSLICE_SABOTAGE build (the inputs drift ignored: the slice composes its
# second band from newer inputs than its first, seaming the picture) must be caught by it -- FAIL,
# exit 1. Expects nothing of the environment but cc.
#     tools/tests/slice2d_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/slice2d"
mkdir -p "$out"
cc -O2 -g -fsanitize=address,undefined -fno-sanitize-recover=all -std=c11 -I "$root/port" -I "$root/port/host/switch/gl2d" -o "$out/test" \
    "$root/tools/tests/slice2d_test.c" "$root/port/host/switch/gpu2d_slice.c" -lm || exit 1
cc -O2 -g -fsanitize=address,undefined -fno-sanitize-recover=all -std=c11 -DSLICE_SABOTAGE -I "$root/port" -I "$root/port/host/switch/gl2d" -o "$out/sab" \
    "$root/tools/tests/slice2d_test.c" "$root/port/host/switch/gpu2d_slice.c" -lm || exit 1
if ! "$out/test"; then
    echo "slice2d_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "slice2d_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "slice2d_test.sh: PASS (plain passes, sabotage caught)"
