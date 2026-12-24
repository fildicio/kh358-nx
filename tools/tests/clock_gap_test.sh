#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# clock_gap's host test (tools/tests/clock_gap_test.c): the gap decision must PASS its own build,
# and the -DCLOCK_GAP_SABOTAGE build (the gap forgotten: the DS's time jumps) must be caught -- FAIL, exit 1.
#     tools/tests/clock_gap_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/clock_gap"
mkdir -p "$out"
cc -O2 -std=c11 -Wall -Wextra -I "$root/port" -o "$out/test" \
    "$root/tools/tests/clock_gap_test.c" -lm || exit 1
cc -O2 -std=c11 -Wall -Wextra -I "$root/port" -DCLOCK_GAP_SABOTAGE -o "$out/sab" \
    "$root/tools/tests/clock_gap_test.c" -lm || exit 1
if ! "$out/test"; then
    echo "clock_gap_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "clock_gap_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "clock_gap_test.sh: PASS (plain passes, sabotage caught)"
