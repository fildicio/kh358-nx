#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# texlru_test: hd_tex_ram_mb's cap/LRU logic and reload-after-evict (plain must PASS, the sabotage must FAIL), and the
# wiring: the setting in all four places of profile_switch.c, the cap set and the texels read under the lock.
#     tools/tests/texlru_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/texlru"
mkdir -p "$out"
fail() { echo "texlru_test.sh: $1"; exit 1; }
build() { cc -O2 -std=c11 -Wall -Wextra $2 -o "$out/$1" "$root/tools/tests/texlru_test.c" || exit 1; }
build test ""
build sab -DTEXLRU_SABOTAGE
build sab2 -DTEXLRU_SABOTAGE_FRESH
build sab3 -DTEXLRU_SABOTAGE_LOW
build sab4 -DTEXLRU_SABOTAGE_SMALL
build sab5 -DTEXLRU_SABOTAGE_CARD
"$out/test" || fail "the plain build FAILED (it must PASS)"
"$out/sab" >/dev/null 2>&1 && fail "the sabotage build PASSED (the test must catch it)"
perl -e 'alarm 20; exec @ARGV' "$out/sab2" >/dev/null 2>&1 && fail "a picture freed before it was placed PASSED (the test must catch it)"
perl -e 'alarm 20; exec @ARGV' "$out/sab3" >/dev/null 2>&1 && fail "low memory not seen PASSED (the test must catch it)"
perl -e 'alarm 20; exec @ARGV' "$out/sab4" >/dev/null 2>&1 && fail "small pictures freed first PASSED (the test must catch it)"
perl -e 'alarm 20; exec @ARGV' "$out/sab5" >/dev/null 2>&1 && fail "the last copy of a picture freed first PASSED (the test must catch it)"
[ "$(grep -c "khdays_textures_gpu_lost((int)id)" "$root/port/host/switch/hd_deko3d.c")" = 2 ] || fail "hd_deko3d.c does not say what left the card (forget_all, off_card)"
ps="$root/port/host/switch/profile_switch.c"
[ "$(grep -c 'hd_tex_ram_mb' "$ps")" -ge 5 ] || fail "profile_switch.c: initializer, ini template, parse, log line (and the setting) missing"
grep -qF 'int hd_tex_ram_mb;' "$root/port/host/switch/include/switch_sys.h" || fail "the setting is missing"
grep -qF 'khdays_textures_set_cpu_cap_mb(' "$root/port/host/switch/hd_deko3d.c" || fail "the cap is never set"
grep -qF 'khdays_textures_gpu_has(' "$root/port/host/switch/hd_deko3d.c" || fail "nothing is ever freed (gpu_has)"
grep -qF 'TryAcquireSRWLockExclusive(&e->lock)' "$root/port/runtime/mods/textures.c" || fail "the free does not take the entry's lock"
echo "texlru_test.sh: PASS (plain passes, sabotage caught)"
grep -q "khdays_textures_memory_free(memory_free)" "$root/port/runtime/mods/models.cpp" || { echo "texlru_test.sh: nobody tells the free memory"; exit 1; }
