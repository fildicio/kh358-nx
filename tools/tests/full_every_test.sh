#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# FULL_EVERY's host test (tools/tests/full_every_test.c): the true whole compose's interval must PASS
# its own build, and the -DFULL_EVERY_SABOTAGE build (the setting ignored: the constant's interval
# wins) must be caught by it -- FAIL, exit 1. Expects nothing of the environment but cc.
#     tools/tests/full_every_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/full_every"
mkdir -p "$out"
cc -O2 -std=c11 -I "$root/port" -I "$root/port/host/switch/gl2d" -o "$out/test" \
    "$root/tools/tests/full_every_test.c" "$root/port/host/switch/dirty2d.c" -lm || exit 1
cc -O2 -std=c11 -DFULL_EVERY_SABOTAGE -I "$root/port" -I "$root/port/host/switch/gl2d" -o "$out/sab" \
    "$root/tools/tests/full_every_test.c" "$root/port/host/switch/dirty2d.c" -lm || exit 1
if ! "$out/test"; then
    echo "full_every_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "full_every_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "full_every_test.sh: PASS (plain passes, sabotage caught)"
