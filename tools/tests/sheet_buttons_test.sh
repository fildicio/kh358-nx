#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# sheet_buttons: the "HUD" mod's PlayStation discs get the player's buttons (port/ui/sheet_buttons.c).
# Plain must PASS; the sabotage (the symbols not painted out) must FAIL.
set -e
cd "$(dirname "$0")/../.."
mkdir -p build
cc -std=c11 -O2 -Wall -Wextra -I port/ui -o build/sheet_buttons_test tools/tests/sheet_buttons_test.c port/ui/sheet_buttons.c
build/sheet_buttons_test
cc -std=c11 -O2 -DSHEET_BUTTONS_SABOTAGE -I port/ui -o build/sheet_buttons_sabotage tools/tests/sheet_buttons_test.c port/ui/sheet_buttons.c
if build/sheet_buttons_sabotage >/dev/null; then
    echo "sheet_buttons_test.sh: FAIL -- the sabotage was not caught"
    exit 1
fi
echo "sheet_buttons_test.sh: PASS (plain passes, sabotage caught)"
