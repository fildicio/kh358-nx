#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The see-through triangles' empty solid draw: the test passes; leaving out a mixed triangle's too is caught.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d) || exit 1
trap 'rm -rf "$work"' EXIT
src="$root/tools/tests/faint_skin_test.c"
cc -std=c11 -O2 -Wall -Wextra -o "$work/ok" "$src" && cc -std=c11 -O2 -DKHDAYS_FAINT_SABOTAGE -o "$work/s" "$src" ||
    { echo "faint_skin_test.sh: FAIL (build)"; exit 1; }
"$work/ok" || exit 1
if "$work/s" >/dev/null 2>&1; then echo "faint_skin_test.sh: the sabotage was NOT caught"; exit 1; fi
echo "faint_skin_test.sh: PASS (sabotage caught)"
