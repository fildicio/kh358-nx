#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# HITCH_IO's host test (tools/tests/hitch_io_save_test.c): the save queue's ordering, coalescing and flush
# (plain build: PASS); the -DSAVEQUEUE_SABOTAGE build (a newer write put before an older) must be caught
# (FAIL, exit 1). The grep checks prove the ab-lever lesson's wiring for hitch_io == 2. Needs only cc.
#     tools/tests/hitch_io_save_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/hitch_io"
mkdir -p "$out"
src="$root/port/runtime/core/savequeue.c"
cc -O2 -std=gnu11 -o "$out/test" "$root/tools/tests/hitch_io_save_test.c" "$src" -pthread || exit 1
cc -O2 -std=gnu11 -DSAVEQUEUE_SABOTAGE -o "$out/sab" "$root/tools/tests/hitch_io_save_test.c" "$src" -pthread || exit 1
if ! "$out/test" "$out"; then
    echo "hitch_io_save_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab" "$out" >/dev/null 2>&1; then
    echo "hitch_io_save_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "PASS: hitch_io sabotage build caught"
c="$root/port/host/switch/compose2d_deko3d.c"
gate=$(grep -n '++lever_turn' "$c" | head -1 | cut -d: -f1)
if ! awk -v to="$gate" 'NR > to - 60 && NR < to && /hitch_io == 2/' "$c" | grep -q .; then
    echo "hitch_io_save_test.sh: hitch_io == 2 is not in the ++lever_turn gate (the ab turn never advances)"
    exit 1
fi
if ! grep -q 'hitch_io ab: %s' "$c"; then
    echo "hitch_io_save_test.sh: no hitch_io ab: line"
    exit 1
fi
echo "PASS: hitch_io ab wiring (turn gate, ab line)"
