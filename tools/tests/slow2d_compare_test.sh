#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# slow2d_compare's check (no build needed): the analysis tool's parsed totals must equal
# what plain grep/awk count in the same logs, and its sabotage mode must be caught.
# SLOW2D_SABOTAGE=1 makes tools/analysis/slow2d_compare.py drop every 10th `2d spikes`
# window (the parser bug this test exists to catch): the totals must then disagree with
# the logs and this test must FAIL on it.
#     tools/tests/slow2d_compare_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
tool="$root/tools/analysis/slow2d_compare.py"
run47="$root/sd-1214-run47.log"
run48="$root/sd-1214-run48.log"
fail=0

out=$(python3 "$tool" "$run47" "$run48" 2>&1) || {
    echo "slow2d_compare_test.sh: FAIL -- the tool did not run"
    echo "$out"
    exit 1
}

for log in "$run47" "$run48"; do
    name=$(basename "$log")
    wins=$(grep -c "^2d spikes:" "$log")
    slow=$(grep "^2d spikes:" "$log" | awk '{s+=$3} END{print s+0}')
    total=$(grep "^2d spikes:" "$log" | awk '{n=split($0,a,"of "); split(a[2],b,","); s+=b[1]} END{print s+0}')
    clean=$(grep "^2d spikes:" "$log" | awk '{n=split($0,a,"HD MB uploaded "); split(a[2],b,"/"); if (b[1]+0<1000000 && b[2]+0<1000000) c++} END{print c+0}')
    garbage=$((wins - clean))
    line=$(printf '%s\n' "$out" | grep "== totals $name:")
    if [ -z "$line" ]; then
        echo "slow2d_compare_test.sh: FAIL -- no totals line for $name"
        fail=1
        continue
    fi
    if ! printf '%s\n' "$line" | grep -q "slow $slow of $total ="; then
        echo "slow2d_compare_test.sh: FAIL -- $name: totals disagree with grep/awk ($slow of $total)"
        echo "  tool: $line"
        fail=1
    fi
    if ! printf '%s\n' "$line" | grep -q "garbage \`HD MB uploaded\` $garbage/$wins;"; then
        echo "slow2d_compare_test.sh: FAIL -- $name: garbage count disagrees ($garbage of $wins)"
        echo "  tool: $line"
        fail=1
    fi
    if ! printf '%s\n' "$out" | grep -q "$name: $wins windows of 300 composes"; then
        echo "slow2d_compare_test.sh: FAIL -- $name: the window count disagrees ($wins)"
        fail=1
    fi
done

if ! printf '%s\n' "$out" | grep -q "battle  |"; then
    echo "slow2d_compare_test.sh: FAIL -- the like-for-like scene table is missing"
    fail=1
fi

s47=$(grep "^2d spikes:" "$run47" | awk '{s+=$3} END{print s+0}')
t47=$(grep "^2d spikes:" "$run47" | awk '{n=split($0,a,"of "); split(a[2],b,","); s+=b[1]} END{print s+0}')
sab=$(SLOW2D_SABOTAGE=1 python3 "$tool" "$run47" "$run48" 2>&1)
if printf '%s\n' "$sab" | grep -q "slow $s47 of $t47 ="; then
    echo "slow2d_compare_test.sh: FAIL -- SLOW2D_SABOTAGE=1 was not caught (the totals still match the logs)"
    fail=1
else
    echo "slow2d_compare_test.sh: PASS -- sabotage caught (SLOW2D_SABOTAGE=1 changes the totals and this check notices)"
fi

if [ "$fail" -eq 0 ]; then
    echo "slow2d_compare_test.sh: PASS -- the tool's totals match grep/awk on both logs"
fi
exit $fail
