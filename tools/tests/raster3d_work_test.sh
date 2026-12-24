#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# raster3d.comp's boxes (port/host/switch/raster3d_work.h): the test passes, plain and under the sanitizers, and
# both sabotages (a box a column short; a box a row too tall) are caught.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d) || exit 1
trap 'rm -rf "$work"' EXIT
build() { cc -std=c11 -O1 -Wall -Wextra -Werror -I "$root/port/host/switch" "$@" "$root/tools/tests/raster3d_work_test.c"; }
build -o "$work/ok" && build -fsanitize=address,undefined -fno-sanitize-recover=all -o "$work/san" &&
    build -DKHDAYS_WORK_SABOTAGE -o "$work/s1" && build -DKHDAYS_BOXES_SABOTAGE -o "$work/s2" ||
    { echo "raster3d_work_test.sh: FAIL (build)"; exit 1; }
"$work/ok" && "$work/san" || { echo "raster3d_work_test.sh: FAIL"; exit 1; }
for s in s1 s2; do
    if "$work/$s" >/dev/null 2>&1; then echo "raster3d_work_test.sh: sabotage $s was NOT caught"; exit 1; fi
done
echo "raster3d_work_test.sh: PASS (both sabotages caught)"
