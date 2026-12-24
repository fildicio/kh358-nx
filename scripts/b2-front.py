#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Read the front desc words (KD_ELEMENTS etc.) from the B2 desc dumps."""
import struct, sys

KD_ELEMENTS = 897   # gfx/frame.h: KD_WIDE 848 + 1 + 48
KD_LEFT_OUT = KD_ELEMENTS + 1
D = sys.argv[1] if len(sys.argv) > 1 else '/Users/filippo/Desktop/khdays-port/dumps-1129-2200'

import os
for name in sorted(os.listdir(D)):
    if not name.endswith('-desc.bin'):
        continue
    with open(os.path.join(D, name), 'rb') as f:
        d = f.read()
    w = struct.unpack('<900I', d[:3600])
    print('%s: FLAGS=0x%x ELEMENTS=%d LEFT_OUT=%d' % (name, w[0], w[KD_ELEMENTS], w[KD_LEFT_OUT]))
