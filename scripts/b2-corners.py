#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""B2 echo readout: the four 16x16 corner squares of every kept out BMP (both orientations).

Square s (0..3, left to right) = the compose's own bands.Load at slot s's head-rect centre,
or a marker: grey 808080 part bit 28 clear, red ff0000 no band base, blue 0000ff slot keeps the
walk (not named), cyan 00ffff named but empty rect; else the loaded texel (magenta ff00ff/ff40ff
= canary present, black = the atlas empty there).
"""
import struct, sys, os
from collections import Counter

D = sys.argv[1] if len(sys.argv) > 1 else '/Users/filippo/Desktop/khdays-port/dumps-1130-2313'

MARKERS = {
    'grey':  (0x80, 0x80, 0x80),
    'red':   (0xff, 0x00, 0x00),
    'blue':  (0x00, 0x00, 0xff),
    'cyan':  (0x00, 0xff, 0xff),
    'black': (0x00, 0x00, 0x00),
}

def close(a, b, tol=8):
    return all(abs(x - y) <= tol for x, y in zip(a, b))

def classify(rgb):
    for name, m in MARKERS.items():
        if close(rgb, m):
            return name
    r, g, b = rgb
    if r >= 250 and b >= 250 and g <= 70:
        return 'MAGENTA(canary)'
    return 'other'

def block_stats(px, row, w, x0, y0, size=16):
    cnt = Counter()
    for y in range(y0, y0 + size):
        base = y * row + 3 * x0
        for x in range(size):
            b = px[base + 3 * x]; g = px[base + 3 * x + 1]; r = px[base + 3 * x + 2]
            cnt[classify((r, g, b))] += 1
    return cnt

for name in sorted(os.listdir(D)):
    if not name.endswith('-out.bmp'):
        continue
    with open(os.path.join(D, name), 'rb') as f:
        data = f.read()
    w = struct.unpack_from('<I', data, 18)[0]
    h = struct.unpack_from('<i', data, 22)[0]
    bottom_up = h > 0
    h = abs(h)
    row = (w * 3 + 3) & ~3
    px = data[54:54 + row * h]
    if len(px) < row * h:
        print('%s: truncated BMP' % name)
        continue
    # find a 16-row band, at the image top or bottom, where the 4 marker/echo blocks live
    print('%s: %dx%d' % (name, w, h))
    for tag, band in (('image-bottom', (h - 16, h)), ('image-top', (0, 16))):
        y0 = band[0]
        for s in range(4):
            x0 = w - 64 + 16 * s
            cnt = block_stats(px, row, w, x0, y0)
            top, n = cnt.most_common(1)[0]
            if top != 'other' and n >= 16 * 16 * 0.9:
                print('  %-13s slot %d: %-16s (%d/%d px)' % (tag, s, top, n, 16 * 16))
            else:
                other = cnt.most_common(2)
                print('  %-13s slot %d: mixed %s' % (tag, s, other))
