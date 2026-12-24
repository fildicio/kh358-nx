#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# FILECACHE's host test (tools/tests/file_cache_test.c): reads through the cache must be the
# straight reads bit for bit and PASS their own build, and the -DFILE_CACHE_SABOTAGE build (a
# write keeps the cached old bytes: a stale read after the source changes) must be caught by it
# -- FAIL, exit 1. Expects nothing of the environment but cc.
#     tools/tests/file_cache_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/file_cache"
mkdir -p "$out"
cc -O2 -std=c11 -o "$out/test" "$root/tools/tests/file_cache_test.c" "$root/port/runtime/core/file_cache.c" || exit 1
cc -O2 -std=c11 -DFILE_CACHE_SABOTAGE -o "$out/sab" "$root/tools/tests/file_cache_test.c" \
    "$root/port/runtime/core/file_cache.c" || exit 1
if ! "$out/test"; then
    echo "file_cache_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "file_cache_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "file_cache_test.sh: PASS (plain passes, sabotage caught)"
