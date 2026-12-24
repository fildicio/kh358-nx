#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# cpu_trim's HUD cut host test (tools/tests/cpu_trim_hud_test.c): the window-limited probe compare
# must PASS its own build, and the -DHUD_WINDOW_SABOTAGE build (the window compared at the screen's
# corner instead of the layer's scroll, the tiles left out: two stale-HUD ghosts) must be caught by
# it -- FAIL, exit 1. Expects nothing of the environment but cc.
#     tools/tests/cpu_trim_hud_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/cpu_trim_hud"
mkdir -p "$out"
cc -O2 -std=c11 -Wall -Wextra -o "$out/test" "$root/tools/tests/cpu_trim_hud_test.c" || exit 1
cc -O2 -std=c11 -DHUD_WINDOW_SABOTAGE -o "$out/sab" "$root/tools/tests/cpu_trim_hud_test.c" || exit 1
if ! "$out/test"; then
    echo "cpu_trim_hud_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "cpu_trim_hud_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "cpu_trim_hud_test.sh: PASS (plain passes, sabotage caught)"
