#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# core/split.c's cpu_trim cut host test (tools/tests/cpu_split_test.c): the condvar wait behind
# cpu_trim must return only when every chunk is done (the plain build PASSes), and the
# -DCPU_TRIM_SPLIT_SABOTAGE build (the wait skipped) must be caught (FAIL, exit 1) without hanging.
# Expects nothing of the environment but cc.
#     tools/tests/cpu_split_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/cpu_split"
mkdir -p "$out"
cc -O2 -std=c11 -Wall -Wextra -DKHDAYS_SWITCH -I "$root/port/runtime/core" -o "$out/test" \
    "$root/tools/tests/cpu_split_test.c" "$root/tools/tests/cpu_split_stubs.c" \
    "$root/port/runtime/core/split.c" || exit 1
cc -O2 -std=c11 -DKHDAYS_SWITCH -DCPU_TRIM_SPLIT_SABOTAGE -I "$root/port/runtime/core" -o "$out/sab" \
    "$root/tools/tests/cpu_split_test.c" "$root/tools/tests/cpu_split_stubs.c" \
    "$root/port/runtime/core/split.c" || exit 1
if ! "$out/test"; then
    echo "cpu_split_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "cpu_split_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "cpu_split_test.sh: PASS (plain passes, sabotage caught)"
