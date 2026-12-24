#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# kept_bytes_test: the replacement byte count (plain must PASS, the sabotage must FAIL), and the wiring of the
# 5-minute memory line's counters.
#     tools/tests/kept_bytes_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/kept_bytes"
mkdir -p "$out"
fail() { echo "kept_bytes_test.sh: $1"; exit 1; }
build() { cc -O2 -std=c11 -Wall -Wextra $2 -o "$out/$1" "$root/tools/tests/kept_bytes_test.c" "$root/port/gfx/mips.c" || exit 1; }
build test ""
build sab -DKEPT_BYTES_SABOTAGE
"$out/test" || fail "the plain build FAILED (it must PASS)"
"$out/sab" >/dev/null 2>&1 && fail "the sabotage build PASSED (the test must catch it)"
grep -qF 'khdays_replacement_bytes(' "$root/port/runtime/mods/textures.c" || fail "textures.c does not count"
grep -qF 'consumers2:' "$root/port/host/switch/memory_switch.c" || fail "the log line is missing"
grep -qF 'khdays_sound_mods_kept(' "$root/port/runtime/sound/sound_mods.c" || fail "sound counter missing"
grep -qF 'khdays_models_kept(' "$root/port/runtime/mods/models.cpp" || fail "models counter missing"
echo "kept_bytes_test.sh: PASS (plain passes, sabotage caught)"
