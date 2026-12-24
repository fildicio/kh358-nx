#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# After a Switch build: the decoder the NRO links (func_02004484) must call khdays_unpack_enter and
# khdays_unpack_leave, or the cache is dead code. It also names the usual cause of a miss: the generated
# sources (KHDAYS_GEN, build/port/gen-nx) older than port/hal/sdk_mi.c, which scripts/build-switch.sh used to
# keep when sources.cmake existed.
#     tools/tests/unpack_cache_linked.sh [build-switch/khdays.elf] [gen dir]
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
elf=${1:-$root/build-switch/khdays.elf}
gen=${2:-${GEN_DIR:-$root/build/port/gen-nx}}
objdump=$(xcrun -f llvm-objdump 2>/dev/null || command -v llvm-objdump || command -v aarch64-none-elf-objdump)
[ -n "$objdump" ] || { echo "unpack_cache_linked.sh: no llvm-objdump"; exit 1; }
[ -f "$elf" ] || { echo "unpack_cache_linked.sh: no $elf"; exit 1; }
body=$("$objdump" -d --no-show-raw-insn "$elf" | awk '/^[0-9a-f]+ <func_02004484>:/{p=1;next} p&&/^[0-9a-f]+ <.*>:/{exit} p')
if [ -z "$body" ]; then
    echo "unpack_cache_linked.sh: FAIL func_02004484 is not in $elf"
    exit 1
fi
rc=0
for f in khdays_unpack_enter khdays_unpack_leave; do
    if ! printf '%s\n' "$body" | grep -E '\bbl?\b.*<'"$f"'>' >/dev/null; then
        echo "unpack_cache_linked.sh: FAIL func_02004484 does not call $f"
        rc=1
    fi
done
if [ $rc -ne 0 ]; then
    g="$gen/rewritten/native_hal/sdk_mi.c"
    if [ -f "$g" ] && ! grep -q khdays_unpack_enter "$g"; then
        echo "  cause: $g has no hook: the generated sources are stale; delete $gen/sources.cmake or run scripts/gen-switch-sources.sh, then rebuild"
    fi
    exit 1
fi
echo "unpack_cache_linked.sh: PASS (func_02004484 calls khdays_unpack_enter and khdays_unpack_leave)"
