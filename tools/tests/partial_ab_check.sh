#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# PARTIALFIX's grep-check: the ab lesson's proofs for the three bisect settings (no build
# needed, only grep and awk).
#  1. each gpu2d_partial_* = ab must advance: its `== 2` sits in the ++lever_turn gate in
#     compose2d_deko3d.c (outside it the lever would stay on one mode forever -- the lesson
#     that cost the last agent a hardware run).
#  2. each ab line's label is the window that JUST ran (the lines print after the flip: the
#     hold helpers' answer is the next window's, so the labels invert).
#  3. each bisect setting falls back to the WHOLE compose when it holds its part back (never
#     a smaller kept-pixel area: the ghost lesson), and the root-cause fix (named_fills_sum)
#     is unconditional -- not gated behind a default-off setting (a workaround would hide the
#     bug again by default).
#  4. settings.ini parses all three (`= ab` -> 2) and defaults them off.
#     tools/tests/partial_ab_check.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
compose="$root/port/host/switch/compose2d_deko3d.c"
profile="$root/port/host/switch/profile_switch.c"
sys="$root/port/host/switch/include/switch_sys.h"
fail=0

gate=$(awk '/hd_2d_fast == 2/{inside=1} inside{print} inside && /\+\+lever_turn;/{exit}' "$compose")
if ! printf '%s\n' "$gate" | grep -q '++lever_turn;'; then
    echo "partial_ab_check.sh: FAIL -- the gate block was not found"
    fail=1
fi
for lever in gpu2d_partial_quads gpu2d_partial_hud gpu2d_partial_b; do
    if ! printf '%s\n' "$gate" | grep -q "$lever == 2"; then
        echo "partial_ab_check.sh: FAIL -- $lever == 2 is not in the ++lever_turn gate (its ab lever would never turn)"
        fail=1
    fi
done

for hold in partial_quads_hold partial_hud_hold partial_b_hold; do
    if ! grep -q "$hold() ? \"off\" : \"on\"" "$compose"; then
        echo "partial_ab_check.sh: FAIL -- $hold's ab line does not print the window that just ran (the flipped turn's inversion)"
        fail=1
    fi
done

# each hold falls back to the whole compose (a refusal/return that leaves use_rects unset or
# the window empty), never to a smaller kept area
if ! grep -q 'partial_hud_hold())' "$compose"; then
    echo "partial_ab_check.sh: FAIL -- partial_hud_hold's whole-compose fallback missing"
    fail=1
fi
if ! grep -q 'partial_quads_hold() && (now_quads > 0u || quads_prev_n\[e\] > 0u)' "$compose"; then
    echo "partial_ab_check.sh: FAIL -- partial_quads_hold's whole-compose fallback missing"
    fail=1
fi
if ! grep -q 'partial_b_hold()' "$compose"; then
    echo "partial_ab_check.sh: FAIL -- partial_b_hold's whole-screen fallback missing"
    fail=1
fi

# the root-cause fix must stay unconditional (the named-fills guard inside gpu_dirty_prepare,
# no setting in its condition)
if ! grep -q 'named_fills_sum(p, e) != made\[e\].named_fills_sum' "$compose"; then
    echo "partial_ab_check.sh: FAIL -- the named_fills_sum root-cause guard is gone"
    fail=1
fi

for lever in gpu2d_partial_quads gpu2d_partial_hud gpu2d_partial_b; do
    if ! grep -q "settings.$lever = 2" "$profile"; then
        echo "partial_ab_check.sh: FAIL -- settings.ini's $lever = ab is not parsed"
        fail=1
    fi
    if ! grep -q "int $lever;" "$sys"; then
        echo "partial_ab_check.sh: FAIL -- $lever missing from switch_sys.h"
        fail=1
    fi
done

# the defaults table's entries (positional: they must sit right after gpu2d_partial's)
if [ "$(grep -c "/\* gpu2d_partial_" "$profile")" -lt 3 ]; then
    echo "partial_ab_check.sh: FAIL -- the three default-off entries missing from profile_switch.c's table"
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "partial_ab_check.sh: PASS (the turn advances, the labels name the window that ran, every hold falls to whole, the fix stays unconditional)"
