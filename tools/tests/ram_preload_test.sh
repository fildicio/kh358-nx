#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# RAM_PRELOAD's host test (tools/tests/ram_preload_test.c): the primed bytes must be the
# on-demand bytes bit for bit and PASS their own build, and the -DRAM_PRELOAD_SABOTAGE build
# (the bytes primed under a name no load asks for, the budget thrown away) must be caught by it
# -- FAIL, exit 1. Expects nothing of the environment but cc.
#     tools/tests/ram_preload_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/ram_preload"
mkdir -p "$out"
cc -O2 -std=c11 -o "$out/test" "$root/tools/tests/ram_preload_test.c" \
    "$root/port/runtime/core/ram_preload.c" "$root/port/runtime/core/file_cache.c" || exit 1
cc -O2 -std=c11 -DRAM_PRELOAD_SABOTAGE -o "$out/sab" "$root/tools/tests/ram_preload_test.c" \
    "$root/port/runtime/core/ram_preload.c" "$root/port/runtime/core/file_cache.c" || exit 1
if ! "$out/test"; then
    echo "ram_preload_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "ram_preload_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "ram_preload_test.sh: PASS (plain passes, sabotage caught)"
