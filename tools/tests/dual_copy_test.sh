#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The memories' display captures: (1) which are left out, put on the thread or drawn (dual_copy.h), (2) the thread's
# picture against the direct one, plain and under the address, undefined and thread sanitizers (capture_copy.c),
# (3) the wiring. Each sabotage must be caught.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/dual_copy"; mkdir -p "$out"
t="$root/tools/tests"; p="$root/port"
fail() { echo "dual_copy_test.sh: $1"; exit 1; }
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -o "$out/rules" "$t/dual_copy_test.c" || fail "build"
"$out/rules" || fail "the rules FAILED"
for s in TWO_SCREENS BLEND NO_SETTLE STALE_JOB BUSY; do
    cc -std=c11 -DDUAL_SABOTAGE_$s -o "$out/rules_$s" "$t/dual_copy_test.c" || fail "build $s"
    "$out/rules_$s" >/dev/null && fail "sabotage $s not caught"
done
copy() { # name, flags
    # shellcheck disable=SC2086
    cc -std=gnu11 -O2 -g -Wall -Wextra $2 -o "$out/$1" "$t/capture_copy_test.c" "$p/runtime/display/capture_copy.c" \
        "$p/gpu/gpu3d.c" "$p/gpu/gpu2d.c" "$p/gpu/vram_map.c" "$t/capture_copy_list.c" -lm -lpthread || fail "build $1"
}
copy plain ""
copy asan "-fsanitize=address,undefined"
copy tsan "-fsanitize=thread"
copy live "-DCAPTURE_COPY_SABOTAGE_LIVE"
"$out/plain" 60 || fail "the thread's picture FAILED"
"$out/asan" 8 >/dev/null 2>"$out/asan.txt" || { head -20 "$out/asan.txt"; fail "address/undefined"; }
grep -q 'runtime error' "$out/asan.txt" && { grep 'runtime error' "$out/asan.txt" | sort | uniq -c | head; echo "(undefined: above)"; }
"$out/tsan" 8 >/dev/null 2>"$out/tsan.txt" || { head -30 "$out/tsan.txt"; fail "thread sanitizer"; }
"$out/live" 8 >/dev/null 2>&1 && fail "sabotage LIVE not caught"
d="$p/runtime/display/display.c"; s="$p/host/switch/profile_switch.c"; h="$p/host/switch/include/switch_sys.h"
for k in dual_upper_skip dual_copy_thread; do
    grep -qE "^    int $k;" "$h" || fail "$k: no field"
    grep -qF "1,   /* $k:" "$s" || fail "$k: not on by default"
    grep -qF "read_switch(key, value, &settings.$k)" "$s" || fail "$k: not read"
    grep -qF "\"$k = on" "$s" || fail "$k: not in the template"
    grep -qF "$k=%s" "$s" || fail "$k: not in the log"
done
awk '/^void khdays_display_vblank/{f=1} f&&/dual_step\(\);/{a=NR} f&&/live_capture_step\(frame\);/{b=NR} f&&/draw_frame\(frame/{c=NR} END{exit !(a && a<b && b<c)}' "$d" ||
    fail "the copy owed is not settled before the picture"
grep -qF 'khdays_situation_peek(&now)' "$d" || fail "a take where a peek is needed"
echo "dual_copy_test.sh: PASS (5 + 1 sabotages caught, the thread's pictures bit for bit, sanitizers run)"
