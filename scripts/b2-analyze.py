#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""B2 dump analysis, bytes only (no image rendering): desc.bin record walk + BMP pixel stats."""
import struct, sys, os
from collections import Counter

D = sys.argv[1] if len(sys.argv) > 1 else '/Users/filippo/Desktop/khdays-port/dumps-1129-2200'
QUAD_AT = 63488; QUAD_HEAD = 2; QUAD_WORDS = 9

def analyze_desc(path, label):
    with open(path, 'rb') as f:
        d = f.read()
    nwords = len(d) // 4
    nrec = (nwords - QUAD_AT - QUAD_HEAD) // QUAD_WORDS
    words = struct.unpack('<%dI' % nwords, d)
    print('%s: %d words, records=%d' % (label, nwords, nrec))
    nb = nq = 0
    for i in range(nrec):
        b = QUAD_AT + QUAD_HEAD + i * QUAD_WORDS
        ex, ey, rt, bt = struct.unpack('<4f', struct.pack('<4I', *words[b:b + 4]))
        iw = words[b + 6] & 0xffff; ih = words[b + 6] >> 16
        base = words[b + 7]; kind = words[b + 8]
        marked = (kind & 0x80) != 0
        if marked: nb += 1
        else: nq += 1
        print('  rec%-3d %s rect=(%7.1f,%7.1f)-(%7.1f,%7.1f) i=%4dx%-4d base=0x%08x texels=%8d kind=0x%x'
              % (i, 'BAND' if marked else 'quad', ex, ey, rt, bt, iw, ih, base, iw * ih, kind))
    print('  -> marked(band)=%d unmarked(quad)=%d' % (nb, nq))

def analyze_bmp(path, label, topn=10):
    with open(path, 'rb') as f:
        data = f.read()
    w = struct.unpack_from('<I', data, 18)[0]
    h = struct.unpack_from('<I', data, 22)[0]
    row = (w * 3 + 3) & ~3
    n = w * h
    can_hi = can_lo = nonzero = 0
    cnt = Counter()
    px = data[54:54 + row * h]
    for y in range(h):
        base = y * row
        for x in range(w):
            b = px[base + 3 * x]; g = px[base + 3 * x + 1]; r = px[base + 3 * x + 2]
            if r or g or b:
                nonzero += 1
            if r >= 250 and b >= 250 and g <= 70:
                if g >= 20: can_hi += 1
                else: can_lo += 1
            cnt[(r, g, b)] += 1
    print('%s: %dx%d px=%d nonzero=%d (%.1f%%) canaryG64=%d canaryG0=%d (%.2f%%)'
          % (label, w, h, n, nonzero, 100.0 * nonzero / n, can_hi, can_lo, 100.0 * (can_hi + can_lo) / n))
    print('   top RGB:', [('%02x%02x%02x' % c, k) for c, k in cnt.most_common(topn)])

# auto-discover: whatever this run's writer actually kept (dropped BMPs are skipped, not fatal)
for name in sorted(os.listdir(D)):
    if name.endswith('-desc.bin'):
        analyze_desc(os.path.join(D, name), name)
        print()
for name in sorted(os.listdir(D)):
    if name.endswith('-band.bmp'):
        analyze_bmp(os.path.join(D, name), name)
print()
for name in sorted(os.listdir(D)):
    if name.endswith('-out.bmp'):
        analyze_bmp(os.path.join(D, name), name)
