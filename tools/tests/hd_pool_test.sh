#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# hd_pool_smart's tests: (1) the rule (hd_pool_test.c; both sabotages must FAIL), (2) the wiring (the setting
# appended after raster2d in the struct, initializer, parse, ini template, settings log; hd_deko3d.c uses the
# rule and places the drawn pictures first; the log line; nothing else of the picture touched).
#     tools/tests/hd_pool_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/hd_pool"
mkdir -p "$out"
fail() { echo "hd_pool_test.sh: $1"; exit 1; }
build() { cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" $2 -o "$out/$1" "$root/tools/tests/hd_pool_test.c" || exit 1; }
build test ""
build sab1 -DHD_POOL_SABOTAGE_EVERY
build sab2 -DHD_POOL_SABOTAGE_NOQUIET
build sab3 -DHD_POOL_SABOTAGE_NEWEST
build sab4 -DHD_POOL_SABOTAGE_NOPROTECT
build sab5 -DHD_POOL_SABOTAGE_YOUNG
"$out/test" || fail "the plain build FAILED (it must PASS)"
for s in sab1 sab2 sab3 sab4 sab5; do
    "$out/$s" 2>/dev/null && fail "the $s build PASSED (the test must catch it)"
done
h="$root/port/host/switch/include/switch_sys.h"
p="$root/port/host/switch/profile_switch.c"
d="$root/port/host/switch/hd_deko3d.c"
grep -qE '^    int hd_pool_smart;' "$h" || fail "the struct field is missing"
awk '/^    int raster2d;/{r=NR} /^    int hd_pool_smart;/{m=NR} END{exit !(r && m > r)}' "$h" || fail "not after raster2d in the struct"
awk '/^    int hd_pool_smart;/{m=NR} /^} KhdaysSwitchSettings;/{e=NR} END{exit !(m && e && e > m)}' "$h" || fail "not before the struct's end"
awk '/0,   \/\* raster2d:/{r=NR} /0,   \/\* hd_pool_smart:/{m=NR} END{exit !(r && m > r)}' "$p" || fail "initializer order"
awk '/strcasecmp\(key, "raster2d"\)/{r=NR} /strcasecmp\(key, "hd_pool_smart"\)/{m=NR} END{exit !(r && m > r)}' "$p" || fail "parse order"
grep -qF 'read_switch(key, value, &settings.hd_pool_smart)' "$p" || fail "the parse does not read off|on"
awk '/"raster2d = off/{r=NR} /"hd_pool_smart = off/{m=NR} END{exit !(r && m > r)}' "$p" || fail "ini template order"
awk '/settings: raster2d=/{r=NR} /settings: hd_pool_smart=/{m=NR} END{exit !(r && m > r)}' "$p" || fail "settings log order"
grep -qF 'khdays_hd_pool_empty_now(&smart_state' "$d" || fail "hd_deko3d.c does not use the rule"
grep -qF 'place_only_drawn = 1;' "$d" || fail "the drawn pictures are not placed first"
grep -qF 'hd: pool emptied (#' "$d" || fail "the diagnostic line is missing"
grep -qF 'hd: evicted %u pictures' "$d" || fail "the eviction line is missing"
grep -qE '^    int hd_pool_lru;' "$h" || fail "hd_pool_lru field is missing"
awk '/^    int hd_pool_smart;/{m=NR} /^    int hd_pool_lru;/{l=NR} END{exit !(m && l > m)}' "$h" || fail "hd_pool_lru not after hd_pool_smart"
awk '/0,   \/\* hd_pool_smart:/{m=NR} /0,   \/\* hd_pool_lru:/{l=NR} END{exit !(m && l > m)}' "$p" || fail "lru initializer order"
awk '/strcasecmp\(key, "hd_pool_smart"\)/{m=NR} /strcasecmp\(key, "hd_pool_lru"\)/{l=NR} END{exit !(m && l > m)}' "$p" || fail "lru parse order"
awk '/"hd_pool_smart = off/{m=NR} /"hd_pool_lru = off/{l=NR} END{exit !(m && l > m)}' "$p" || fail "lru ini template order"
awk '/settings: hd_pool_smart=/{m=NR} /settings: hd_pool_lru=/{l=NR} END{exit !(m && l > m)}' "$p" || fail "lru settings log order"
grep -qE '^    int hd_pool_ahead;' "$h" || fail "hd_pool_ahead field is missing"
[ "$(grep -c 'hd_pool_ahead' "$p")" -ge 5 ] || fail "hd_pool_ahead: initializer, template, parse or log line missing"
awk '/make_room_ahead\(entries, most\);/{a=NR} /^    left = place_wanted\(entries\);/{if(!l)l=NR} END{exit !(a && l > a)}' "$d" || fail "the room is not made before the pictures are placed"
echo "hd_pool_test.sh: PASS (plain passes, all five sabotages caught)"
