#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# thread_prio's host test (tools/tests/thread_prio_test.c): the decision must PASS its own build,
# and the -DKH_PRIO_SABOTAGE build (the helpers raised to the render priority: a helper that
# outranks the present) must be caught by it -- FAIL, exit 1. Expects nothing of the environment but cc.
#     tools/tests/thread_prio_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/thread_prio"
mkdir -p "$out"
cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" -o "$out/test" \
    "$root/tools/tests/thread_prio_test.c" || exit 1
cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" -DKH_PRIO_SABOTAGE -o "$out/sab" \
    "$root/tools/tests/thread_prio_test.c" || exit 1
if ! "$out/test"; then
    echo "thread_prio_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "thread_prio_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "thread_prio_test.sh: PASS (plain passes, sabotage caught)"
