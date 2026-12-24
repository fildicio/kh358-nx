#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The 15 Dec diagnostics' tests: (1) the two gates (slow_watch_test.c; four sabotages must FAIL), (2) the wiring
# (models.cpp's absent_note on the Roxas models, onescreen_switch.c's slow frame line, no setting or game C touched).
#     tools/tests/slow_watch_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/slow_watch"
mkdir -p "$out"
fail() { echo "slow_watch_test.sh: $1"; exit 1; }
build() { cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" $2 -o "$out/$1" "$root/tools/tests/slow_watch_test.c" || exit 1; }
build test ""
build sab1 -DSLOW_WATCH_SABOTAGE_EARLY
build sab2 -DSLOW_WATCH_SABOTAGE_NOBACK
build sab3 -DSLOW_WATCH_SABOTAGE_NOCAP
build sab4 -DSLOW_WATCH_SABOTAGE_NOGAP
"$out/test" || fail "the plain build FAILED (it must PASS)"
for s in sab1 sab2 sab3 sab4; do
    "$out/$s" 2>/dev/null && fail "the $s build PASSED (the test must catch it)"
done
m="$root/port/runtime/mods/models.cpp"
o="$root/port/host/switch/onescreen_switch.c"
grep -qF '#include "../../host/switch/slow_watch.h"' "$m" || fail "models.cpp does not include slow_watch.h"
grep -qF 'khdays_absent_step(&absent_runs[at]' "$m" || fail "absent_note does not use the gate"
grep -qF 'std::strstr(name, "rox")' "$m" || fail "absent_note does not watch the Roxas models"
grep -qF 'absent_note(m.name.c_str()' "$m" || fail "the mesh loop's end does not call absent_note"
awk '/absent_note\(m.name.c_str\(\)/{c=NR} /khdays_g3d_set_clip_owner\(0\);/{if(c&&NR>c)ok=1} END{exit !ok}' "$m" || fail "absent_note is not called after the mesh loop"
grep -qF 'khdays_slow_say(&slow_limiter' "$o" || fail "the slow frame line does not use the gate"
grep -qF 'hd: slow window frame' "$o" || fail "the slow frame line is missing"
grep -qF 'slow_cpu_ms[1] += ' "$o" || fail "the CPU compose is not timed"
if git -C "$root" diff --name-only --ignore-submodules HEAD | grep -qE '^(external/|port/shaders/)'; then fail "a shader or game C was edited (diagnostics only)"; fi
echo "slow_watch_test.sh: PASS (plain passes, all four sabotages caught)"
