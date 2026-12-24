#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# LOAD_FREEZE's host test (tools/tests/load_freeze_test.c): the read-ahead bytes must be the
# on-demand bytes bit for bit and PASS their own build, and the -DLOAD_FREEZE_SABOTAGE build
# (the bytes kept under a name no load asks for, the budget thrown away) must be caught by it --
# FAIL, exit 1. Expects nothing of the environment but cc.
#     tools/tests/load_freeze_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/load_freeze"
mkdir -p "$out"
src="$root/tools/tests/load_freeze_test.c $root/port/runtime/core/load_freeze.c \
     $root/port/runtime/core/ram_preload.c $root/port/runtime/core/file_cache.c"
cc -O2 -std=c11 -o "$out/test" $src || exit 1
cc -O2 -std=c11 -DLOAD_FREEZE_SABOTAGE -o "$out/sab" $src || exit 1
if ! "$out/test"; then
    echo "load_freeze_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "load_freeze_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "load_freeze_test.sh: PASS (plain passes, sabotage caught)"
