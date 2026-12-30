#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/tests/kbc_adapt_test.c under the address and undefined sanitizers, then its four sabotages, each caught.
set -u
cd "$(dirname "$0")/../.."
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
make_it() { cc -std=c11 -O2 -g -Wall -Wextra -Wno-unused-function -I port "$@" tools/tests/kbc_adapt_test.c port/gfx/mips.c; }
make_it -fsanitize=address,undefined -fno-sanitize-recover=all -o "$out/t" || exit 1
"$out/t" || { echo "kbc_adapt_test.sh: FAIL"; exit 1; }
for s in SWAP CUT SMALLER AGREE; do
  make_it -w -DKHDAYS_KBC_SABOTAGE_$s -o "$out/s" || exit 1
  "$out/s" > /dev/null 2>&1 && { echo "kbc_adapt_test.sh: sabotage $s PASSED (it must FAIL)"; exit 1; }
done
echo "kbc_adapt_test.sh: PASS (sanitizers clean, 4 sabotages caught)"
