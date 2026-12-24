#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# CPU2's host test (tools/tests/cpu_census_test.c): the census math must PASS its own build,
# and the -DCPU_CENSUS_SABOTAGE build (the frame count + 1, the frame 33.0 ms: every per-frame
# number in the census would be wrong) must be caught by it -- FAIL, exit 1.
# Expects nothing of the environment but cc.
#     tools/tests/cpu_census_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/cpucensus"
mkdir -p "$out"
cc -O2 -std=c11 -Wall -Wextra -I"$root/port/host/switch/include" -o "$out/test" \
    "$root/tools/tests/cpu_census_test.c" -lm || exit 1
cc -O2 -std=c11 -DCPU_CENSUS_SABOTAGE -I"$root/port/host/switch/include" -o "$out/sab" \
    "$root/tools/tests/cpu_census_test.c" -lm || exit 1
if ! "$out/test"; then
    echo "cpu_census_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "cpu_census_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "cpu_census_test.sh: PASS (plain passes, sabotage caught)"
