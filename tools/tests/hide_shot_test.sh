#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# hide_shot_test: a room's piece hidden from a cutscene's camera (plain must PASS, the sabotage must FAIL) and its wiring.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/hide_shot"
mkdir -p "$out"
fail() { echo "hide_shot_test.sh: $1"; exit 1; }
c++ -std=c++20 -O1 -Wall -Wextra -o "$out/test" "$root/tools/tests/hide_shot_test.cpp" || exit 1
c++ -std=c++20 -O1 -w -DHIDE_SHOT_SABOTAGE -o "$out/sab" "$root/tools/tests/hide_shot_test.cpp" || exit 1
"$out/test" || fail "the plain build FAILED"
"$out/sab" >/dev/null 2>&1 && fail "the sabotage build PASSED"
grep -q 'hide_shot_of(in.material_name)' "$root/port/runtime/mods/model_load.cpp" || fail "the loader does not read it"
grep -q 'mesh.cutscene_only && !event_shot' "$root/port/runtime/mods/models.cpp" || fail "a cutscene's piece is always drawn"
grep -q 'risen(\*mesh.room_rise' "$root/port/runtime/mods/models.cpp" || fail "the room is never raised"
grep -q 'in_shot(\*mesh.hide_shot' "$root/port/runtime/mods/models.cpp" || fail "the draw does not ask it"
echo "hide_shot_test.sh: PASS (plain passes, sabotage caught)"
