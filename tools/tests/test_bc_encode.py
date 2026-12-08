#!/usr/bin/env python3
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
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("bc_encode", ROOT / "scripts" / "bc_encode.py")
bc = importlib.util.module_from_spec(spec)
sys.modules["bc_encode"] = bc
spec.loader.exec_module(bc)

if bc.np is None:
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

    print("test_bc_encode: " + ("PASS" if fails == 0 else f"FAIL ({fails})"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
