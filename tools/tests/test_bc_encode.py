#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""tests scripts/bc_encode.py (the .kbc writer stage-switch-mods.py runs): the same input always
gives the same blocks, the pure Python encoder and the numpy one agree block for block, and what the
blocks decode back to matches the PNG (PSNR > 38 dB for opaque textures, the bar the HD textures set;
alpha textures are reported, their colour bar the same). Synthetic textures always; the real mod
PNGs (data/mods/Twilight Town/graphics, gitignored) when the mod data is in place.

    python3 tools/tests/test_bc_encode.py
"""
import importlib.util
import math
import random
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("bc_encode", ROOT / "scripts" / "bc_encode.py")
bc = importlib.util.module_from_spec(spec)
sys.modules["bc_encode"] = bc
spec.loader.exec_module(bc)

if bc.np is None:
    if __name__ != "__main__":  # `unittest discover` imports it: skipped there, not an error (GitHub's machines have no numpy)
        raise unittest.SkipTest("numpy not found (pip install numpy)")
    sys.exit("test_bc_encode: numpy not found (pip install numpy)")

fails = 0


def check(ok, what):
    global fails
    print(("PASS " if ok else "FAIL ") + what)
    fails += 0 if ok else 1


def psnr(rgba, dec, alpha=False):
    """The RGB (or alpha) peak signal to noise ratio of a decode against its source, in dB."""
    se = n = 0
    for i in range(0, len(rgba), 4):
        for c in (range(4) if alpha else range(3)):
            d = rgba[i + c] - dec[i + c]
            se += d * d
            n += 1
    return 10 * math.log10(255 * 255 / (se / n)) if se else 99.0


def gradient(w, h, alpha):
    out = bytearray()
    for y in range(h):
        for x in range(w):
            out += bytes([(x * 4) & 255, (y * 4) & 255, ((x + y) * 2) & 255, 128 if alpha and x > w // 2 else 255])
    return out


def main():
    # determinism: the same texture twice, and a re-read of the written .kbc
    w = h = 32
    rgba = bytes(gradient(w, h, False))
    a = bc.encode_rgba(rgba, w, h)
    b = bc.encode_rgba(rgba, w, h)
    check(a == b, "deterministic: two encodes of one texture are identical")
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "t.kbc"
        bc.write_kbc(path, w, h, a[0], a[1], a[2])
        back = bc.read_kbc(path)
        check(back == (w, h, a[0], a[1], a[2]), ".kbc round trip: write_kbc/read_kbc keep every field")

    # the pure and numpy encoders agree, block for block, edge cases included
    random.seed(7)
    bad = 0
    for _ in range(400):
        block = [(random.randrange(256), random.randrange(256), random.randrange(256)) for _ in range(16)]
        if _ % 10 == 0:  # constants and half-constants (the modes' own cases)
            block = [block[0]] * 16 if _ % 20 == 0 else [block[0]] * 8 + [block[1]] * 8
        p = bc.encode_block_rgb_pure(block)
        n = bc._np_encode_rgb(bc.np.array([block], dtype=bc.np.uint8), bc.ROUNDS)[0]
        bad += (p[0], p[1]) != (int(n[0]), int(n[1]))
    check(bad == 0, f"pure vs numpy BC1 colour blocks: {bad} mismatches of 400")
    bad = 0
    for _ in range(400):
        alphas = [random.randrange(256) for _ in range(16)]
        if _ % 10 == 0:
            alphas = [alphas[0]] * 16 if _ % 20 == 0 else [alphas[0]] * 8 + [alphas[1]] * 8
        p = bc.encode_block_alpha_pure(alphas)
        n = bc._np_encode_alpha(bc.np.array([alphas], dtype=bc.np.uint8), bc.ROUNDS)[0]
        bad += (p[0], p[1]) != (int(n[0]), int(n[1]))
    check(bad == 0, f"pure vs numpy BC3 alpha blocks: {bad} mismatches of 400")

    # the decode matches the source: opaque BC1 and transparent BC3 synthetic textures
    opaque = bytes(gradient(w, h, False))
    fmt, flags, words = bc.encode_rgba(opaque, w, h)
    check(fmt == bc.BC1, "opaque texture takes BC1")
    dec = bc.decode_blocks(words, w, h, fmt)
    check(psnr(opaque, dec) > 38.0, f"synthetic opaque BC1 PSNR {psnr(opaque, dec):.2f} dB > 38")
    trans = bytes(gradient(w, h, True))
    fmt, flags, words = bc.encode_rgba(trans, w, h)
    check(fmt == bc.BC3, "a texture with alpha takes BC3")
    dec = bc.decode_blocks(words, w, h, fmt)
    check(psnr(trans, dec) > 38.0, f"synthetic alpha BC3 colour PSNR {psnr(trans, dec):.2f} dB > 38")
    print(f"     synthetic alpha BC3 alpha PSNR {psnr(trans, dec, alpha=True):.2f} dB (reported)")

    # the real mod PNGs, when the mod data is in place: the opaque ones must clear 38 dB too
    root = ROOT / "data/mods/Twilight Town/graphics"
    pngs = sorted(root.rglob("*.png")) if root.is_dir() else []
    if not pngs:
        print("SKIP data/mods/Twilight Town/graphics not in place: the real PNGs not measured")
    else:
        random.seed(3)
        sample = random.sample(pngs, min(40, len(pngs)))
        worst = 99.0
        alpha_worst = 99.0
        for path in sample:
            w, h, rgba = bc.read_png_rgba(path)
            opaque = all(rgba[i] == 255 for i in range(3, len(rgba), 4))
            fmt, flags, words = bc.encode_rgba(bytes(rgba), w, h)
            dec = bc.decode_blocks(words, w, h, fmt)
            p = psnr(bytes(rgba), dec)
            if opaque:
                worst = min(worst, p)
            else:
                alpha_worst = min(alpha_worst, p)
        check(worst > 38.0, f"real PNGs, opaque colour PSNR {worst:.2f} dB > 38 (n={len(sample)})")
        print(f"     real PNGs, alpha colour PSNR {alpha_worst:.2f} dB (reported)")

    dds_checks()

    print("test_bc_encode: " + ("PASS" if fails == 0 else f"FAIL ({fails})"))
    return 1 if fails else 0


def dds_565(c):
    """assets/src/dds.cpp's rgb565: c * 255 / max per channel, truncated."""
    return (((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31)


def dds_decode_ref(body, w, h):
    """assets/src/dds.cpp's decode_bc3 again, a texel at a time (the reference decode_dxt5_dds must match)."""
    out = bytearray(w * h * 4)
    bx = (w + 3) // 4
    for by in range((h + 3) // 4):
        for x4 in range(bx):
            b = body[(by * bx + x4) * 16 : (by * bx + x4) * 16 + 16]
            a0, a1 = b[0], b[1]
            if a0 > a1:
                al = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
            else:
                al = [a0, a1] + [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)] + [0, 255]
            abits = int.from_bytes(b[2:8], "little")
            c0, c1 = dds_565(b[8] | b[9] << 8), dds_565(b[10] | b[11] << 8)
            cols = [c0, c1, tuple((2 * c0[i] + c1[i]) // 3 for i in range(3)),
                    tuple((c0[i] + 2 * c1[i]) // 3 for i in range(3))]
            cbits = int.from_bytes(b[12:16], "little")
            for k in range(16):
                x, y = x4 * 4 + (k & 3), by * 4 + (k >> 2)
                if x < w and y < h:
                    o = (y * w + x) * 4
                    out[o : o + 3] = bytes(cols[(cbits >> (2 * k)) & 3])
                    out[o + 3] = al[(abits >> (3 * k)) & 7]
    return bytes(out)


def dds_file(path, w, h, body, fourcc=b"DXT5", bits=0, masks=(0, 0, 0, 0)):
    head = bytearray(128)
    head[0:4] = b"DDS "
    struct.pack_into("<II", head, 12, h, w)
    head[84:88] = fourcc
    struct.pack_into("<I", head, 88, bits)
    struct.pack_into("<4I", head, 92, *masks)
    path.write_bytes(bytes(head) + body)


def dds_checks():
    """hd_bc_more's KH2 pictures (bc_encode.encode_dds): the DXT5 decode is dds.cpp's to the texel, the
    .kbc keeps the DDS's own base blocks, an opaque one turns BC1 with every texel's colour the same
    (bc3_to_bc1), a plain 32-bit one encodes as a PNG would, and odd sizes walk their levels (mips.c)."""
    random.seed(11)
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        w, h = 20, 12
        body = bytes(random.getrandbits(8) for _ in range(5 * 3 * 16))
        path = Path(tmp) / "-0.dds"
        dds_file(path, w, h, body)
        _, _, rgba, kept = bc.read_dds(path)
        check(rgba == dds_decode_ref(body, w, h), "DXT5 decode = dds.cpp's")
        gw, gh, fmt, flags, words = bc.encode_dds(path)
        check(fmt == bc.BC3 and words[: len(body)] == body, "DXT5: its own base blocks kept as the .kbc's")
        check(len(words) == bc.words_of(w, h, fmt) * 4, "DXT5: every level's blocks")
        # an all-opaque DXT5 (a0 = a1 = 255): BC1, its colours exactly the BC3's
        ob = bytearray(body)
        for i in range(0, len(ob), 16):
            ob[i], ob[i + 1] = 255, 255
            ob[i + 2 : i + 8] = bytes(6)
            if i % 48 == 16:
                ob[i + 8 : i + 12] = ob[i + 8 : i + 10] * 2  # c0 == c1
        dds_file(path, w, h, bytes(ob))
        gw, gh, fmt, flags, words = bc.encode_dds(path)
        check(fmt == bc.BC1, "all-opaque DXT5 kept as BC1")
        bc3 = bytes(ob)
        dec3 = bc.decode_blocks(bc3, w, h, bc.BC3)
        dec1 = bc.decode_blocks(words[: bc.words_of(w, h, bc.BC1) * 4][: 15 * 8], w, h, bc.BC1)
        check(dec1 == dec3, "BC3 -> BC1: every texel the same colour, opaque")
        # random BC3 blocks of every kind through bc3_to_bc1
        rb = bytes(random.getrandbits(8) for _ in range(64 * 16))
        rb = bytearray(rb)
        for i in range(0, len(rb), 64):
            rb[i + 8 : i + 12] = rb[i + 8 : i + 10] * 2
        conv = bc.bc3_to_bc1(bytes(rb))
        d3, d1 = bc.decode_blocks(bytes(rb), 32, 32, bc.BC3), bc.decode_blocks(conv, 32, 32, bc.BC1)
        check(all(d3[i : i + 3] == d1[i : i + 3] and d1[i + 3] == 255 for i in range(0, len(d1), 4)),
              "bc3_to_bc1 on random blocks (c0 > c1, c0 < c1, c0 == c1)")
        # plain 32-bit BGRA, odd size (the level walk drops an odd side's last texel)
        w, h = 13, 7
        px = bytes(random.getrandbits(8) for _ in range(w * h * 4))
        dds_file(path, w, h, px, fourcc=bytes(4), bits=32,
                 masks=(0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000))
        _, _, rgba, kept = bc.read_dds(path)
        want = bytearray()
        for i in range(0, len(px), 4):
            want += bytes((px[i + 2], px[i + 1], px[i], px[i + 3]))
        check(kept is None and rgba == bytes(want), "32-bit DDS read by its masks")
        gw, gh, fmt, flags, words = bc.encode_dds(path)
        check(len(words) == bc.words_of(w, h, fmt) * 4, "odd-sized 32-bit DDS: every level's blocks")


if __name__ == "__main__":
    sys.exit(main())
