#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# alpha_kind.h: the same answer as the texel by texel look; the sabotages must FAIL.   tools/tests/alpha_kind_test.sh [.kbc ...]
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/alpha_kind"
mkdir -p "$out"
cc -std=c11 -O2 -Wall -Wextra -o "$out/t" "$root/tools/tests/alpha_kind_test.c" || exit 1
"$out/t" "$@" || { echo "alpha_kind_test.sh: FAIL"; exit 1; }
for s in ALPHA_KIND_SABOTAGE_EDGE ALPHA_KIND_SABOTAGE_ENDS; do
    cc -std=c11 -O2 -w -D$s -o "$out/s" "$root/tools/tests/alpha_kind_test.c" || exit 1
    "$out/s" > /dev/null && { echo "alpha_kind_test.sh: $s PASSED (it must FAIL)"; exit 1; }
done
echo "alpha_kind_test.sh: PASS (2 sabotages caught)"
