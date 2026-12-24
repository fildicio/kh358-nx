#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# arm7_fast's host test (tools/tests/arm7_test.c): the routing must PASS its own build, and the
# -DARM7_FAST_SABOTAGE build (the lever ignored: command lists run at once even when off, so the
# default is no longer byte for byte) must be caught by it -- FAIL, exit 1. Expects nothing of
# the environment but cc.
#     tools/tests/arm7_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/arm7"
mkdir -p "$out"
cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" -o "$out/test" \
    "$root/tools/tests/arm7_test.c" -lm || exit 1
cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" -DARM7_FAST_SABOTAGE -o "$out/sab" \
    "$root/tools/tests/arm7_test.c" -lm || exit 1
if ! "$out/test"; then
    echo "arm7_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "arm7_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "arm7_test.sh: PASS (plain passes, sabotage caught)"
