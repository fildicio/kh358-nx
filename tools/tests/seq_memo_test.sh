#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# UIFIXES's host test for the sequence programs' partial redraws (port/host/switch/seq_memo.c,
# the draw_3d_job memo the heart counter needs): every partial redraw must PASS bit-for-bit vs
# the whole compose for vanishing and moving quads (the ghost lesson's), and the
# -DUI_FIXES_SABOTAGE build (the changed quads' old boxes left out of the union: a moved quad
# ghosts, a vanished one leaves its blend) must be caught -- FAIL, exit 1. Expects nothing of the
# environment but cc.
#     tools/tests/seq_memo_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/seqmemo"
mkdir -p "$out"
cc -O2 -std=c11 -o "$out/test" "$root/tools/tests/seq_memo_test.c" "$root/port/host/switch/seq_memo.c" || exit 1
cc -O2 -std=c11 -DUI_FIXES_SABOTAGE -o "$out/sab" "$root/tools/tests/seq_memo_test.c" \
    "$root/port/host/switch/seq_memo.c" || exit 1
if ! "$out/test"; then
    echo "seq_memo_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "seq_memo_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "seq_memo_test.sh: PASS (vanishing and moving boxes bit-for-bit vs the whole compose, sabotage caught)"
