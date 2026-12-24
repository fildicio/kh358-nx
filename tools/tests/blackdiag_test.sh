#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# blackdiag's tests: (1) the rule and the rate limits (blackdiag_test.c; the NEVER sabotage must FAIL), (2) the
# wiring (native3d_deko3d.c summarises every picture and says the line).   tools/tests/blackdiag_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/blackdiag"
mkdir -p "$out"
fail() { echo "blackdiag_test.sh: $1"; exit 1; }
build() { cc -O2 -std=c11 -Wall -Wextra -I "$root/port/host/switch" $2 -o "$out/$1" "$root/tools/tests/blackdiag_test.c" || exit 1; }
build test ""
build sab1 -DBLACKDIAG_SABOTAGE_NEVER
build sab2 -DBLACKDIAG_SABOTAGE_INSIDE
"$out/test" || fail "the plain build FAILED (it must PASS)"
"$out/sab1" 2>/dev/null && fail "the sabotaged build PASSED (the test must catch it)"
"$out/sab2" 2>/dev/null && fail "the placement sabotage PASSED (the test must catch it)"
d="$root/port/host/switch/native3d_deko3d.c"
grep -qF '#include "blackdiag.h"' "$d" || fail "native3d_deko3d.c does not include it"
grep -qF 'khdays_blackdiag_step(&bd, &bs)' "$d" || fail "the step is not called every picture"
grep -qF 'log_present("blackdiag:' "$d" || fail "the line is missing"
echo "blackdiag_test.sh: PASS (plain passes, the sabotage caught)"
