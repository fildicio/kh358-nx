#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# pic_fast's host test (tools/tests/pic_fast_test.c): pic_fast.h's rules as the header says them must pass
# their own build, and each sabotage build must be caught -- FAIL, exit 1:
#   -DPIC_FAST_SABOTAGE       (the slim draws piece, animated and flagged tiles: the 9-10 Dec bug classes)
#   -DPIC_SLIM_ANIM_SABOTAGE  (pic_slim_anim: the ab never turns, piece and animated tiles into the slim's
#                             slice even with the lever off -- the byte-identical default broken)
# Expects nothing of the environment but cc.
#     tools/tests/pic_fast_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/pic_fast"
mkdir -p "$out"
cc -std=c11 -O2 -Wall -Wextra -I "$root/port/host/switch" -o "$out/test" "$root/tools/tests/pic_fast_test.c" || exit 1
cc -std=c11 -O2 -Wall -Wextra -I "$root/port/host/switch" -DPIC_FAST_SABOTAGE -o "$out/sab" \
    "$root/tools/tests/pic_fast_test.c" || exit 1
cc -std=c11 -O2 -Wall -Wextra -I "$root/port/host/switch" -DPIC_SLIM_ANIM_SABOTAGE -o "$out/sab_anim" \
    "$root/tools/tests/pic_fast_test.c" || exit 1
if ! "$out/test"; then
    echo "pic_fast_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "pic_fast_test.sh: the PIC_FAST_SABOTAGE build PASSED (the test must catch it)"
    exit 1
fi
if "$out/sab_anim"; then
    echo "pic_fast_test.sh: the PIC_SLIM_ANIM_SABOTAGE build PASSED (the test must catch it)"
    exit 1
fi
echo "pic_fast_test.sh: PASS (plain passes, both sabotages caught)"
