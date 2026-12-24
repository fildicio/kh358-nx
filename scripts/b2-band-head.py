#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Parse the B2 band head (BAND_AT = word 32768, 18 words) from the desc.bin dumps."""
import struct, sys, os

D = sys.argv[1] if len(sys.argv) > 1 else '/Users/filippo/Desktop/khdays-port/dumps-1129-2200'
BAND_AT = 32768

for name in sorted(os.listdir(D)):
    if not name.endswith('-desc.bin'):
        continue
    with open(os.path.join(D, name), 'rb') as f:
        d = f.read()
    head = d[BAND_AT * 4:BAND_AT * 4 + 18 * 4]
    words = struct.unpack('<18I', head)
    bh = words
    n = bh[0]
    nib = bh[1]
    print('%s: n=%d nibbles=0x%08x' % (name, n, nib))
    for s in range(4):
        block = (nib >> (4 * s)) & 0xf
        if block == 0xf:
            print('  slot %d: no band' % s)
            continue
        x0, y0, x1, y1 = bh[2 + 4 * s], bh[3 + 4 * s], bh[4 + 4 * s], bh[5 + 4 * s]
        print('  slot %d: block=%d  x[%4d..%4d) y[%4d..%4d)  w=%d h=%d  block-base=%d  local-y[%d..%d)'
              % (s, block, x0, x1, y0, y1, x1 - x0, y1 - y0, block * 192 * n,
                 y0 - block * 192 * n, y1 - block * 192 * n))
    print('  spare words: %s' % ['0x%x' % w for w in bh[18 - 2:]])
