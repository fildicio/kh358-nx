#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# dksh_check's host test (tools/tests/dksh_check_test.c): the decision must PASS its own build,
# and the -DKH_DKSH_SABOTAGE build (the sum wrapping and the tail forgotten: a lying module and a
# too-small block pass) must be caught by it -- FAIL, exit 1. Expects nothing of the environment but cc.
#     tools/tests/dksh_check_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/dksh_check"
mkdir -p "$out"
cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" -o "$out/test" \
    "$root/tools/tests/dksh_check_test.c" || exit 1
cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" -DKH_DKSH_SABOTAGE -o "$out/sab" \
    "$root/tools/tests/dksh_check_test.c" || exit 1
if ! "$out/test"; then
    echo "dksh_check_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "dksh_check_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "dksh_check_test.sh: PASS (plain passes, sabotage caught)"
