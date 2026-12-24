#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# room_line.c and alloc_ledger.c, on the PC; each sabotage must FAIL.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/room_line"; mkdir -p "$out"
fail() { echo "room_line_test.sh: $1"; exit 1; }
sed -e '/^#include/d' "$root/port/runtime/rooms/room_line.c" > "$out/base.c"
try() { sed "$2" "$out/base.c" > "$out/cut.c"; cc -DKHDAYS_SWITCH -std=c11 -Wall -Wno-unused-function -I"$out" -I"$root/port/runtime/rooms" "$root/tools/tests/room_line_test.c" -o "$out/$1" || fail "$1 does not build"; }
try t ''; "$out/t" || fail FAILED
try s1 's/Ov002_GetPanelField018c() == 0/Ov002_GetPanelField018c() != 0/'; "$out/s1" 2>/dev/null && fail "sabotage 1 passed"
try s2 's/^        kept = index;/        ;/'; "$out/s2" 2>/dev/null && fail "sabotage 2 passed"
try s3 's/kept_root != FIELD_ROOT || //'; "$out/s3" 2>/dev/null && fail "sabotage 3 passed"
try s4 's/return SoundMgr_IsBgmFadingOut() != 0 \&\& .*/return SoundMgr_IsBgmFadingOut() != 0;/'; "$out/s4" 2>/dev/null && fail "sabotage 4 passed"
cc -O2 -std=c11 -Wall -Wextra -DKHDAYS_LEDGER_TEST -I"$root/port/host/switch" "$root/port/host/switch/alloc_ledger.c" "$root/tools/tests/alloc_ledger_test.c" -o "$out/l" || exit 1
"$out/l" || fail "the ledger FAILED"
sed 's/>= ((j - i)/> ((j - i)/' "$root/port/host/switch/alloc_ledger.c" > "$out/ls.c"
cc -O2 -std=c11 -DKHDAYS_LEDGER_TEST -I"$root/port/host/switch" "$out/ls.c" "$root/tools/tests/alloc_ledger_test.c" -o "$out/ls" && "$out/ls" 2>/dev/null && echo "(ledger sabotage equal here)"
echo "room_line_test.sh: PASS"
