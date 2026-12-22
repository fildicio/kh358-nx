#!/usr/bin/env python3
"""Reads a portal-N.bin (port/host/switch/portal_log.h): every kind of polygon drawn, its box and its picture's name."""
import struct, sys
POLY, VERT, PIC = struct.Struct('<3I2i2f4i'), struct.Struct('<10f'), struct.Struct('<i9I')
def read(path):
    d = open(path, 'rb').read(); h = struct.unpack_from('<9I', d); assert h[0] == 0x314c504b, 'not a portal file'
    at = 36; take = lambda s, n: [s.unpack_from(d, at + i * s.size) for i in range(n)]
    polys = take(POLY, h[1]); at += h[1] * POLY.size
    verts = take(VERT, h[2]); at += h[2] * VERT.size
    mem = []
    for n in h[3:6]: mem.append(d[at:at + n]); at += n
    pics = {}
    while at < len(d):
        p = PIC.unpack_from(d, at); at += PIC.size; pics[p[0]] = p[1:9] + (d[at:at + p[9]].decode(),); at += p[9]
    return dict(polys=polys, verts=verts, tex=mem[0], pal=mem[1], io=mem[2], pics=pics, seen=h[8], disp=h[7])
if __name__ == '__main__':
    r = read(sys.argv[1]); g = {}
    for p in r['polys']:
        k = (p[0], p[1], p[2], p[8], p[9]); e = g.setdefault(k, [0, 1e9, 1e9, -1e9, -1e9]); e[0] += 1
        if p[8] & 0x10000000: continue
        for v in r['verts'][p[3]:p[3] + p[4]]:
            e[1:] = min(e[1], v[0]), min(e[2], v[1]), max(e[3], v[0]), max(e[4], v[1])
    print('seen', r['seen'], 'polygons', len(r['polys']))
    for (a, t, pl, f, i), e in g.items():
        print(f"{e[0]:5} x{e[1]:.0f}..{e[3]:.0f} y{e[2]:.0f}..{e[4]:.0f} attr {a:x} tex {t:x} pal {pl:x} flags {f:x}", r['pics'].get(i, i))
