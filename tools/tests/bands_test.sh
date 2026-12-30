#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/tests/bands_test.c, plain and under the thread sanitizer; without the wait it must fail.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/bands"; mkdir -p "$out"
cc -std=gnu11 -O2 -Wall -Wextra -o "$out/t" "$root/tools/tests/bands_test.c" -lpthread || exit 1
cc -std=gnu11 -O1 -g -fsanitize=thread -o "$out/tsan" "$root/tools/tests/bands_test.c" -lpthread || exit 1
cc -std=gnu11 -O1 -g -fsanitize=thread -DBANDS_SABOTAGE -o "$out/s" "$root/tools/tests/bands_test.c" -lpthread || exit 1
for b in t tsan; do "$out/$b" > "$out/$b.log" 2>&1 || { tail -5 "$out/$b.log"; echo "bands_test.sh: FAIL ($b)"; exit 1; }; done
"$out/s" > /dev/null 2>&1 && { echo "bands_test.sh: the sabotage PASSED (it must FAIL)"; exit 1; }
echo "bands_test.sh: PASS"
