#!/bin/sh
# portal_log.h: saves at the right pictures, and its file reads back whole.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/portal_log"; mkdir -p "$out"
cc -std=c11 -g -Wall -Wextra -fsanitize=address,undefined -I "$root/port/host/switch" "$root/tools/tests/portal_log_test.c" -o "$out/t"
"$out/t" "$out/p.bin"; python3 "$root/tools/portal_read.py" "$out/p.bin" > "$out/p.txt"
grep -q "mo#46/tex/uzu" "$out/p.txt" && grep -q "^seen 3 polygons 4" "$out/p.txt" || { cat "$out/p.txt"; exit 1; }
echo "portal_log_test.sh: PASS"
