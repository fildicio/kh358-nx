#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/tests/tasks_test.c on port/runtime/core/split.c, with the thread sanitizer; the old rule (a ticket over when a
# later one is) must be caught.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/tasks"; mkdir -p "$out"
build() { ${CC:-cc} -std=gnu11 -O1 -g -w $2 -DKHDAYS_SWITCH -I"$root/port/runtime/core" -o "$out/$1" "$root/tools/tests/tasks_test.c" \
    "$root/port/runtime/core/split.c" -lpthread || { echo "tasks_test.sh: FAIL ($1 did not compile)"; exit 1; }; }
build test -fsanitize=thread
build sab -DTASKS_SABOTAGE
"$out/test" || { echo "tasks_test.sh: FAIL"; exit 1; }
"$out/sab" > /dev/null && { echo "tasks_test.sh: FAIL (the old rule passed)"; exit 1; }
echo "tasks_test.sh: PASS (thread sanitizer clean, the old rule caught)"
