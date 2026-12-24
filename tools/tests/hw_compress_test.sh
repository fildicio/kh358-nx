#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# hw_compress: the flag chooser on the host; the load/store sabotage must FAIL; the wiring is in the struct, ini and log.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/hw_compress"; mkdir -p "$out"
cc -O1 -Wall -o "$out/t" "$root/tools/tests/hw_compress_test.c" || exit 1
"$out/t" || exit 1
cc -O1 -DHWC_SABOTAGE=1 -o "$out/sab" "$root/tools/tests/hw_compress_test.c" || exit 1
if "$out/sab" >/dev/null; then echo "hw_compress_test.sh: sabotage did not fail"; exit 1; fi
sw="$root/port/host/switch"
for pat in "hw_compress" ; do
  for f in include/switch_sys.h profile_switch.c; do grep -q "$pat" "$sw/$f" || { echo "missing $pat in $f"; exit 1; }; done
done
grep -q "khdays_hwc_flags" "$sw/native3d_deko3d.c" && grep -q "khdays_hwc_flags" "$sw/compose2d_deko3d.c" || { echo "host wiring missing"; exit 1; }
echo "hw_compress_test.sh: ok (sabotage fails as it must)"
