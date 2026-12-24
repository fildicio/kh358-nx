#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests"; mkdir -p "$out"
cc -std=c11 -Wall -Wextra -fsanitize=address,undefined -o "$out/capture_live" "$root/tools/tests/capture_live_test.c" && "$out/capture_live" && echo "capture_live_test.sh: PASS"
