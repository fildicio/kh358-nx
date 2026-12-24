#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# turns.c, plain and under the thread sanitizer; a window that does not wait for the job's turn is caught; the title uses it.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/turns"; mkdir -p "$out"
fail() { echo "turns_test.sh: FAIL -- $1"; exit 1; }
src="$root/port/host/switch/turns.c"
make() { cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -Wall -Wextra -Werror -O1 $3 -I "$root/port/host/switch" "$root/tools/tests/turns_test.c" "$1" -o "$2" -lpthread || fail "does not build"; }
make "$src" "$out/t" ""; make "$src" "$out/tsan" "-g -fsanitize=thread"
sed 's/while (job_turn) {/while (0) {/' "$src" > "$out/s.c"; cmp -s "$src" "$out/s.c" && fail "the sabotage changed nothing"
make "$out/s.c" "$out/s" "-g -fsanitize=thread"
"$out/t" || fail "plain"; "$out/tsan" || fail "the thread sanitizer"
( "$out/s" > /dev/null 2>&1 & p=$!; ( sleep 20; kill $p 2>/dev/null ) & wait $p ) && fail "the sabotage PASSED"
c="$root/port/host/screens/overhaul_camp_screen.c"
grep -q 'khdays_turns_start(ahead_job' "$c" && grep -q 'load_ahead_on(1)' "$c" && grep -q 'khdays_turns_out()' "$root/port/host/screens/layout_screen.c" || fail "the title does not use it"
echo "turns_test.sh: PASS (never together, the window not held, the sabotage caught)"
