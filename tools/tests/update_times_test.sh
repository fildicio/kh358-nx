#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# update_times_test: a late frame's object updates timed (port/runtime/core/update_times.h); the sabotage counts a wait.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/update_times"; mkdir -p "$out"
fail() { echo "update_times_test.sh: $1"; exit 1; }
cc -O2 -std=c11 -Wall -fsanitize=address,undefined -o "$out/test" "$root/tools/tests/update_times_test.c" || exit 1
cc -O2 -std=c11 -DUPDATE_TIMES_SABOTAGE -o "$out/sab" "$root/tools/tests/update_times_test.c" || exit 1
"$out/test" || fail "the plain build FAILED"
"$out/sab" >/dev/null 2>&1 && fail "the sabotage build PASSED (the test must catch it)"
grep -q 'khdays_update_ended(native)' "$root/port/host/switch/diag_stub.c" || fail "the update hook is not wired"
grep -q 'khdays_updates_begin()' "$root/port/runtime/core/runtime.c" || fail "the pass's begin is not wired"
echo "update_times_test.sh: PASS (plain passes, sabotage caught)"
