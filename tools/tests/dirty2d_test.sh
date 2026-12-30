#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# dirty2d_test: every dot a change reaches lies in dirty2d.c's rectangle (gpu2d_follow's too), against compose_host.c's
# whole compose; plain, under ASan/UBSan, and its sabotages (the inputs' and the finder's own), which must be caught.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/dirty2d"; mkdir -p "$out"
sw="$root/port/host/switch"
fail() { echo "dirty2d_test.sh: $1"; exit 1; }
build() { cc -O2 -std=c11 $3 -I "$root/port" -I "$sw" -I "$sw/gl2d" -o "$out/$1" "$root/tools/tests/dirty2d_test.c" "$2" -lm || exit 1; }
build test "$sw/dirty2d.c" ""
build san "$sw/dirty2d.c" "-g -fsanitize=address,undefined -fno-sanitize=float-cast-overflow -fno-sanitize-recover=undefined"
"$out/test" || fail "the plain build FAILED"
DIRTY2D_TRIALS=60 "$out/san" >/dev/null || fail "the sanitizers' build FAILED"
DIRTY2D_TRIALS=400 "$out/test" sabotage || fail "a sabotage was missed"
# the finder's own: each line spoiled must let a changed dot out
n=0
spoil() {
    n=$((n + 1))
    sed "$2" "$sw/dirty2d.c" > "$out/dirty2d_s$n.c"
    cmp -s "$sw/dirty2d.c" "$out/dirty2d_s$n.c" && fail "sabotage '$1' changed nothing"
    build "sab$n" "$out/dirty2d_s$n.c" "-w"
    DIRTY2D_TRIALS=300 "$out/sab$n" >/dev/null && fail "sabotage '$1' PASSED (the test must catch it)"
    echo "  sabotage \"$1\": CAUGHT"
}
spoil "the layer's old place forgotten" 's/if (!layer_box(&b, was, l, in->bg_was.*||/if (/'
spoil "a changed layer's elements forgotten" 's/== l \&\& !element_box/== 9u \&\& !element_box/'
spoil "the elements taken out forgotten" 's/k < was_count - tail; ++k/k < 0u; ++k/'
spoil "HD tiles taken as clear" 's/ | hd\[((tile_at + k) & mask) >> 5\]//'
grep -q 'KD_MASTER\] = 0u;' "$sw/compose2d_deko3d.c" || fail "the split description keeps the master brightness"
grep -q 'khdays_pic_marks_tiles(m' "$sw/compose2d_deko3d.c" || fail "pic_marks is not wired"
echo "dirty2d_test.sh: PASS"
