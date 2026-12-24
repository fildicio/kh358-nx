#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# mem_roxas_only's tests: (1) the decision (roxas_only_test.c; both sabotages must FAIL), (2) the wiring
# (the setting appended after raster2d_probe in the struct, initializer, parse, ini template, settings log;
# events.c's call; the swap history fed for pictures not captured; the log line; no game C touched).
#     tools/tests/roxas_only_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/roxas_only"
mkdir -p "$out"
fail() { echo "roxas_only_test.sh: $1"; exit 1; }
build() { cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" $2 -o "$out/$1" "$root/tools/tests/roxas_only_test.c" || exit 1; }
build test ""
build sab1 -DROXAS_ONLY_SABOTAGE_ROXAS
build sab2 -DROXAS_ONLY_SABOTAGE_NOCAP
build sab3 -DROXAS_ONLY_SABOTAGE_LOOSE
"$out/test" || fail "the plain build FAILED (it must PASS)"
for s in sab1 sab2 sab3; do
    "$out/$s" 2>/dev/null && fail "the $s build PASSED (the test must catch it)"
done
h="$root/port/host/switch/include/switch_sys.h"
p="$root/port/host/switch/profile_switch.c"
e="$root/port/runtime/core/events.c"
d="$root/port/runtime/display/display.c"
grep -qE '^    int mem_roxas_only;' "$h" || fail "the struct field is missing"
awk '/^    int raster2d_probe;/{r=NR} /^    int mem_roxas_only;/{m=NR} END{exit !(r && m > r)}' "$h" || fail "not after raster2d_probe in the struct"
grep -qF '0,   /* mem_roxas_only:' "$p" || fail "the initializer is missing"
awk '/0,   \/\* raster2d_probe:/{r=NR} /0,   \/\* mem_roxas_only:/{m=NR} END{exit !(r && m > r)}' "$p" || fail "initializer order"
awk '/strcasecmp\(key, "raster2d_probe"\)/{r=NR} /strcasecmp\(key, "mem_roxas_only"\)/{m=NR} END{exit !(r && m > r)}' "$p" || fail "parse order"
grep -qF 'read_switch(key, value, &settings.mem_roxas_only)' "$p" || fail "the parse does not read off|on"
awk '/"raster2d_probe = off/{r=NR} /"mem_roxas_only = off/{m=NR} END{exit !(r && m > r)}' "$p" || fail "ini template order"
awk '/settings: raster2d_probe=/{r=NR} /settings: mem_roxas_only=/{m=NR} END{exit !(r && m > r)}' "$p" || fail "settings log order"
grep -qF 'khdays_roxas_only_step(&switch_roxas_only, khdays_switch_mem_roxas_only()' "$e" || fail "events.c does not call the decision"
grep -qF 'KHDAYS_ST_MEM_ONESCREEN' "$e" || fail "the engaged state is not read"
grep -qF 'khdays_display_note_swap(); /* this picture is not captured' "$e" || fail "the swap history is not fed for dropped pictures"
grep -qF 'log_present("mem_roxas_only: %s' "$e" || fail "the engage log line is missing"
grep -qF 'void khdays_display_note_swap(void)' "$d" || fail "display.c lacks note_swap"
awk '/^void khdays_display_vblank/{f=1} f&&/khdays_display_note_swap\(\);/{ok=1} END{exit !ok}' "$d" || fail "display_vblank no longer notes the swap"
if git -C "$root" diff --name-only --ignore-submodules HEAD | grep -qE '^(external/|port/shaders/|port/gfx/onescreen)'; then fail "game C or a shader was edited (this lever changes none)"; fi
echo "roxas_only_test.sh: PASS (plain passes, both sabotages caught)"
