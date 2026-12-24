#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Locate the nonzero pixels in an out BMP: bounding box + per-region counts."""
import struct, sys

path = sys.argv[1]
with open(path, 'rb') as f:
    data = f.read()
w = struct.unpack_from('<I', data, 18)[0]
h = struct.unpack_from('<I', data, 22)[0]
row = (w * 3 + 3) & ~3
px = data[54:54 + row * h]
xs, ys = [], []
for y in range(h):
    base = y * row
    for x in range(w):
        b = px[base + 3 * x]; g = px[base + 3 * x + 1]; r = px[base + 3 * x + 2]
        if r or g or b:
            xs.append(x); ys.append(y)
print('%s %dx%d nonzero=%d' % (path, w, h, len(xs)))
if xs:
    print('  bbox x[%d..%d] y[%d..%d]' % (min(xs), max(xs), min(ys), max(ys)))
    # row histogram (bottom-up file rows -> picture rows: row 0 in file = picture's bottom y=h-1)
    from collections import Counter
    rows = Counter(h - 1 - y for y in ys)
    print('  picture-row bands:', sorted(set(r // 32 * 32 for r in rows)))
    cols = Counter(xs)
    print('  picture-col bands:', sorted(set(c // 64 * 64 for c in cols)))
