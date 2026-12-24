#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# CUT3D's host test (tools/tests/gpu3d_trim_test.c): the gpu3d_trim guard must PASS its own
# build, and the -DGPU3D_TRIM_SABOTAGE build (the pre vertices' compare weakened: a mutation
# there slips through and the kept pixels go stale) must be caught by it -- FAIL, exit 1.
# Expects nothing of the environment but cc.
#     tools/tests/gpu3d_trim_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/gpu3dtrim"
mkdir -p "$out"
cc -O2 -std=c11 -I"$root/port/host/switch/include" -o "$out/test" "$root/tools/tests/gpu3d_trim_test.c" \
    "$root/port/host/switch/gpu3d_trim.c" -lm || exit 1
cc -O2 -std=c11 -DGPU3D_TRIM_SABOTAGE -I"$root/port/host/switch/include" -o "$out/sab" \
    "$root/tools/tests/gpu3d_trim_test.c" "$root/port/host/switch/gpu3d_trim.c" -lm || exit 1
if ! "$out/test"; then
    echo "gpu3d_trim_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "gpu3d_trim_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "gpu3d_trim_test.sh: PASS (plain passes, sabotage caught)"
