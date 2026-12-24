#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# clear_skip's host test (tools/tests/clear_skip_test.c): the decision must PASS its own build,
# and the -DKH_CS_SABOTAGE build (a draw that does not disarm: a repeat clear over drawn pixels
# passes) must be caught by it -- FAIL, exit 1. Expects nothing of the environment but cc.
#     tools/tests/clear_skip_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/clear_skip"
mkdir -p "$out"
cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" -o "$out/test" \
    "$root/tools/tests/clear_skip_test.c" || exit 1
cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" -DKH_CS_SABOTAGE -o "$out/sab" \
    "$root/tools/tests/clear_skip_test.c" || exit 1
if ! "$out/test"; then
    echo "clear_skip_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "clear_skip_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "clear_skip_test.sh: PASS (plain passes, sabotage caught)"
