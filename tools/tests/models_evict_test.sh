#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# models_evict's tests: (1) the rule (models_evict_test.c; both sabotages must FAIL), (2) the wiring (the setting
# appended LAST in the struct, initializer, parse, ini template, settings log; models.cpp uses the rule, forgets
# the GPU registrations and the pointers to the model, and logs the batch).
#     tools/tests/models_evict_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/models_evict"
mkdir -p "$out"
fail() { echo "models_evict_test.sh: $1"; exit 1; }
build() { cc -O2 -std=c11 -Wall -Wextra -I "$root/port/runtime/mods" $2 -o "$out/$1" "$root/tools/tests/models_evict_test.c" || exit 1; }
build test ""
build sab1 -DMODELS_EVICT_SABOTAGE_EARLY
build sab2 -DMODELS_EVICT_SABOTAGE_NOFLOOR
build sab3 -DMODELS_EVICT_SABOTAGE_SAMEFLOOR
build sab4 -DMODELS_EVICT_SABOTAGE_KEEP
"$out/test" || fail "the plain build FAILED (it must PASS)"
for s in sab1 sab2 sab3 sab4; do
    "$out/$s" 2>/dev/null && fail "the $s build PASSED (the test must catch it)"
done
h="$root/port/host/switch/include/switch_sys.h"
p="$root/port/host/switch/profile_switch.c"
m="$root/port/runtime/mods/models.cpp"
grep -qE '^    int models_evict;' "$h" || fail "the struct field is missing"
awk '/^    int hd_pool_lru;/{l=NR} /^    int models_evict;/{m=NR} /^} KhdaysSwitchSettings;/{e=NR} END{exit !(l && m > l && e > m)}' "$h" || fail "not last in the struct"
awk '/0,   \/\* hd_pool_lru:/{l=NR} /1,   \/\* models_evict:/{m=NR} END{exit !(l && m > l)}' "$p" || fail "initializer order"
awk '/strcasecmp\(key, "hd_pool_lru"\)/{l=NR} /strcasecmp\(key, "models_evict"\)/{m=NR} END{exit !(l && m > l)}' "$p" || fail "parse order"
grep -qF 'read_switch(key, value, &settings.models_evict)' "$p" || fail "the parse does not read off|on"
awk '/"hd_pool_lru = off/{l=NR} /"models_evict = on/{m=NR} END{exit !(l && m > l)}' "$p" || fail "ini template order"
awk '/settings: hd_pool_lru=/{l=NR} /settings: models_evict=/{m=NR} END{exit !(l && m > l)}' "$p" || fail "settings log order"
grep -qF 'khdays_models_evict_pick(' "$m" || fail "models.cpp does not use the rule"
grep -qF 'khdays_host_gpu_skin_forget(&mesh)' "$m" || fail "the GPU registrations are not forgotten"
grep -qF 'khdays_models_keep_small(small_bytes, memory_free)' "$m" || fail "models_keep's rule is not used"
grep -qF 'models: freed %u unused models' "$m" || fail "the log line is missing"
echo "models_evict_test.sh: PASS (plain passes, four sabotages caught)"
