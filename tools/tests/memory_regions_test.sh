#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# memory_regions's host test (tools/tests/memory_regions_test.c): kinds, sums and the growth rule must
# PASS their own build, and the -DMEMORY_REGIONS_SABOTAGE build (every wobble counts as growth) must be
# caught by it
#     tools/tests/memory_regions_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/memory_regions"
mkdir -p "$out"
cc -O2 -std=c11 -o "$out/test" "$root/tools/tests/memory_regions_test.c" "$root/port/runtime/core/memory_regions.c" || exit 1
cc -O2 -std=c11 -DMEMORY_REGIONS_SABOTAGE -o "$out/sab" "$root/tools/tests/memory_regions_test.c" \
    "$root/port/runtime/core/memory_regions.c" || exit 1
if ! "$out/test"; then
    echo "memory_regions_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "memory_regions_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "memory_regions_test.sh: PASS (plain passes, sabotage caught)"
