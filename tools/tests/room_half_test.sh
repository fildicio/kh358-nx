#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# room_half_test: a cutscene that shows a room's empty second model alone gets the whole room (sabotage must FAIL), and its wiring.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/room_half"; mkdir -p "$out"
fail() { echo "room_half_test.sh: FAIL ($1)"; exit 1; }
c++ -std=c++20 -O1 -g -fsanitize=address,undefined -Wall -Wextra -o "$out/test" "$root/tools/tests/room_half_test.cpp" || exit 1
c++ -std=c++20 -O1 -w -DROOM_HALF_SABOTAGE -o "$out/sab" "$root/tools/tests/room_half_test.cpp" || exit 1
"$out/test" || fail "the plain build"
"$out/sab" >/dev/null 2>&1 && fail "the sabotage passed"
m="$root/port/runtime/mods/models.cpp"
grep -q 'room_halves.whole(world, key' "$m" && grep -q 'room_halves.half(world, key' "$m" && grep -q 'if (drawn_by_half)' "$m" || fail "not wired"
echo "room_half_test.sh: PASS (sabotage caught)"
