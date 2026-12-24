#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# frameskip's host test (tools/tests/frameskip_test.c): the decision must PASS its own build,
# and the -DFRAMESKIP_SABOTAGE build (the skip cap forgotten: the screen can go dark while the
# window is behind) must be caught by it -- FAIL, exit 1. Expects nothing of the environment but cc.
#     tools/tests/frameskip_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/frameskip"
mkdir -p "$out"
cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" -o "$out/test" \
    "$root/tools/tests/frameskip_test.c" -lm || exit 1
cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" -DFRAMESKIP_SABOTAGE -o "$out/sab" \
    "$root/tools/tests/frameskip_test.c" -lm || exit 1
if ! "$out/test"; then
    echo "frameskip_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "frameskip_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "frameskip_test.sh: PASS (plain passes, sabotage caught)"
