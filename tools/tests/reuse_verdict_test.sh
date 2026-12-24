#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# reuse_verdict's host test (tools/tests/reuse_verdict_test.c): engine_same's decision must PASS its own
# build, and the -DREUSE_VERDICT_SABOTAGE build (the early returns removed, the tail left as it was: a
# page-only change reads "reused whole", a stale 2D picture) must be caught by it -- FAIL, exit 1.
# Expects nothing of the environment but cc.
#     tools/tests/reuse_verdict_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/reuse_verdict"
mkdir -p "$out"
cc -O2 -std=c11 -o "$out/test" "$root/tools/tests/reuse_verdict_test.c" || exit 1
cc -O2 -std=c11 -DREUSE_VERDICT_SABOTAGE -o "$out/sab" "$root/tools/tests/reuse_verdict_test.c" || exit 1
if ! "$out/test"; then
    echo "reuse_verdict_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "reuse_verdict_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "reuse_verdict_test.sh: PASS (plain passes, sabotage caught)"
