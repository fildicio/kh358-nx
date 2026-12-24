#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# gpu2d_empty's offline proof (gpu2d_empty_proof.c): every captured frame, both engines, the capture and
# synthetic trials, composed with and without compose.h's KD_EMPTY_MAP -- the pixels the pixels pass writes
# must be byte-identical. Then both sabotages must make it FAIL.
#     tools/tests/gpu2d_empty_proof.sh <dump-dir> [<dump-dir> ...]
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/gpu2d_empty"
mkdir -p "$out"
build() { # name, flags
    cc -std=c11 -O2 -ffp-contract=off -DKD_GPU2D_SPLIT $2 -I "$root/port" -I "$root/port/host/switch" \
        -I "$root/port/host/switch/gl2d" -o "$out/$1" "$root/tools/tests/gpu2d_empty_proof.c" -lm || exit 1
}
build ref ""
build map "-DKD_EMPTY_MAP"
build sab1 "-DKD_EMPTY_MAP -DKHDAYS_EMPTY_SABOTAGE=1"
build sab2 "-DKD_EMPTY_MAP -DKHDAYS_EMPTY_SABOTAGE=2"

# run <build>: 0 when every frame matches the reference
run() {
    bad=0 frames=0 each_ref=0 each_map=0
    for dir in "$@"; do
        for params in "$dir"/dump*-params.bin; do
            seq=$(basename "$params" -params.bin)
            for e in 0 1; do
                [ -f "$dir/$seq-e$e-desc.bin" ] || continue
                for trial in 0 1 2 3; do
                    "$out/ref" "$dir" "$seq" $e $trial > "$out/ref.bin" 2> "$out/ref.txt" || continue
                    "$out/$build" "$dir" "$seq" $e $trial > "$out/try.bin" 2> "$out/try.txt" || { bad=$((bad + 1)); continue; }
                    frames=$((frames + 1))
                    each_ref=$((each_ref + $(sed -n 's/.*PRE_EACH dots \([0-9]*\).*/\1/p' "$out/ref.txt")))
                    each_map=$((each_map + $(sed -n 's/.*PRE_EACH dots \([0-9]*\).*/\1/p' "$out/try.txt")))
                    if ! cmp -s "$out/ref.bin" "$out/try.bin"; then
                        bad=$((bad + 1))
                        [ "$quiet" = 1 ] || echo "  DIFFER: $dir $seq e$e trial $trial"
                    fi
                done
            done
        done
    done
    echo "$build: $frames frames, $bad differ; PRE_EACH dots $each_ref -> $each_map"
    [ "$bad" = 0 ] && [ "$frames" -gt 0 ]
}

quiet=0
build=map
run "$@" || { echo "gpu2d_empty_proof: FAIL"; exit 1; }
quiet=1
for build in sab1 sab2; do
    if run "$@"; then
        echo "gpu2d_empty_proof: FAIL (sabotage $build passed)"
        exit 1
    fi
done
echo "gpu2d_empty_proof: PASS (the sabotages fail)"
