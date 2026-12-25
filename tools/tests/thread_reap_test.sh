#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# thread_reap_test: ended threads are freed (plain and under the thread sanitizer), the sabotage FAILS, and nothing
# in the Switch's code relies on libnx's missing detach.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/thread_reap"
mkdir -p "$out"
fail() { echo "thread_reap_test.sh: $1"; exit 1; }
src="$root/tools/tests/thread_reap_test.c $root/port/runtime/core/thread_reap.c"
cc -std=c11 -O1 -Wall -Wextra -pthread -o "$out/test" $src || exit 1
cc -std=c11 -O1 -g -fsanitize=thread -pthread -o "$out/tsan" $src || exit 1
cc -std=c11 -O1 -w -pthread -DTHREAD_REAP_SABOTAGE -o "$out/sab" $src || exit 1
"$out/test" || fail "the plain build FAILED"
"$out/tsan" || fail "the thread sanitizer's build FAILED"
"$out/sab" >/dev/null 2>&1 && fail "the sabotage build PASSED"
grep -rn 'setdetachstate' "$root/port/runtime" "$root/port/ui" "$root/port/host/switch" --include='*.c' --include='*.cpp' &&
    fail "a thread is started detached: libnx never frees it (thread_reap.h)"
echo "thread_reap_test.sh: PASS (plain and tsan pass, sabotage caught)"
