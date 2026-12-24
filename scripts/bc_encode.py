#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Block-compressed copies (BC) of a mod's model textures, for the Switch's hd_bc (switch_sys.h):
a PNG's texels encoded BC1 (opaque) or BC3 (with alpha) with their smaller copies (gfx/mips.h's walk),
written beside the PNG as <name>.kbc. The runtime keeps the blocks compressed in the HD buffer and the
shaders decode them (port/shaders/bc_decode.hlsli); this is the encoder and the reference decoder.

The block math is integer throughout, so the same input always gives the same bytes. numpy encodes the
blocks (pip is allowed; `pip install numpy`); encode_block_* below is the same algorithm step for step in
plain Python -- the fallback and the reference tools/tests/test_bc_encode.py compares the numpy path with
on random blocks. Decode rules (bc_decode.hlsli and tools/tests/bc_decode_exactness.c keep them for the
GPU; every division truncates, as C's and HLSL's own integer division):

- a 565 colour expands as (c << 3) | (c >> 2) per channel (nx_texel's own expansion);
- BC1's four colours are c0, c1, (2*c0 + c1) / 3, (c0 + 2*c1) / 3 when c0 > c1, else c0, c1,
  (c0 + c1) / 2 and clear. The encoder always writes c0 > c1 (a BC1 texel is never clear here: its PNG
  has no alpha);
- BC3's colour block always takes the four colours above whatever c0 and c1 are; its alpha block gives
  a0, ((7 - i) * a0 + i * a1) / 7 for i 1..6 then a1 when a0 > a1, else a0,
  ((5 - i) * a0 + i * a1) / 5 for i 1..4, then a1, 0 and 255 (the encoder writes a0 >= a1).

A block's words are little-endian uint32s. BC1 is 2 words: c0 | c1 << 16, then the 2-bit indices (texel
(x, y) at 2 * (y * 4 + x)). BC3 is 4 words: a0 | a1 << 8 | the first 16 alpha index bits << 16, the other
32 alpha index bits (texel (x, y) at 3 * (y * 4 + x) of the 48), c0 | c1 << 16, then the 2-bit indices.

.kbc: "KBC1", width, height, format (1 BC1, 3 BC3) and flags (1: every alpha is 0 or 255) as little-endian
words, then the blocks level by level (the base first; each level's ceil(w/4) * ceil(h/4) blocks). The
level sizes are mips.c's own walk (halve each side while over 1).
"""
from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

MAGIC = b"KBC1"
BC1, BC3 = 1, 3
BLOCK_WORDS = {BC1: 2, BC3: 4}  # per 4x4 block
FLAG_BINARY_ALPHA = 1

WEIGHTS_4 = ((3, 0), (0, 3), (2, 1), (1, 2))  # c0, c1, (2*c0+c1)/3, (c0+2*c1)/3, over 3
WEIGHTS_A = tuple((7 - i, i) for i in range(8))  # a0's and a1's weights over 7 (the 8-value mode)
ROUNDS = 4  # endpoint re-fits per starting pair
SWEEPS = 2  # greedy endpoint-code perturbation sweeps after the fits
INSET_DIVS = (16, 8, 32)  # the colour box's corners inset by a 16th, an 8th and a 32nd: starting pairs


# ---- the .kbc container -----------------------------------------------------

def levels_of(width: int, height: int) -> list[tuple[int, int]]:
    """The level sizes, mips.c's walk: halve each side while it is over 1."""
    out = []
    w, h = width, height
    while True:
        out.append((w, h))
        if w <= 1 and h <= 1:
            return out
        w = w // 2 if w > 1 else 1
        h = h // 2 if h > 1 else 1


def words_of(width: int, height: int, fmt: int) -> int:
    """The block words a texture of this size takes, all levels."""
    per = BLOCK_WORDS[fmt]
    return sum(((w + 3) // 4) * ((h + 3) // 4) * per for w, h in levels_of(width, height))


def write_kbc(path: Path, width: int, height: int, fmt: int, flags: int, blocks: bytes) -> None:
    want = words_of(width, height, fmt) * 4
    if len(blocks) != want:
        raise ValueError(f"{path}: {len(blocks)} bytes of blocks, {want} expected")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(MAGIC + struct.pack("<4I", width, height, fmt, flags) + blocks)


def read_kbc(path: Path) -> tuple[int, int, int, int, bytes]:
    """(width, height, format, flags, blocks) from a .kbc file."""
    data = path.read_bytes()
    if len(data) < 20 or data[:4] != MAGIC:
        raise ValueError(f"{path}: not a {MAGIC.decode()} file")
    width, height, fmt, flags = struct.unpack_from("<4I", data, 4)
    if fmt not in BLOCK_WORDS:
        raise ValueError(f"{path}: unknown format {fmt}")
    blocks = data[20:]
    want = words_of(width, height, fmt) * 4
    if len(blocks) != want:
        raise ValueError(f"{path}: {len(blocks)} bytes of blocks, {want} expected")
    return width, height, fmt, flags, blocks


# ---- PNG to RGBA8 (PIL when it is there; a plain reader for 8-bit PNGs) ----

def read_png_rgba(path: Path) -> tuple[int, int, bytearray]:
    """A PNG as 8-bit RGBA, rows top to bottom."""
    try:
        from PIL import Image

        with Image.open(path) as im:
            return im.width, im.height, bytearray(im.convert("RGBA").tobytes())
    except ImportError:
        pass
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    at, width, height, depth, kind, interlace = 8, 0, 0, 0, 0, 0
    idat, palette = bytearray(), b""
    while at + 8 <= len(data):
        size, tag = struct.unpack_from(">I4s", data, at)
        body = data[at + 8 : at + 8 + size]
        if tag == b"IHDR":
            width, height, depth, kind, _, _, interlace = struct.unpack_from(">IIBBBBB", body)
        elif tag == b"IDAT":
            idat += body
        elif tag == b"PLTE":
            palette = body
        at += 12 + size
    if depth != 8 or interlace != 0 or kind not in (0, 2, 3, 6):
        raise ValueError(f"{path}: PNG this reader cannot take (bit depth {depth}, colour {kind})")
    channels = {0: 1, 2: 3, 3: 1, 6: 4}[kind]
    raw = zlib.decompress(bytes(idat))
    stride = width * channels
    out = bytearray(width * height * 4)
    prev = bytearray(stride)
    at = 0
    for y in range(height):
        f = raw[at]
        line = bytearray(raw[at + 1 : at + 1 + stride])
        at += 1 + stride
        for x in range(stride):
            a = line[x - channels] if x >= channels else 0
            b = prev[x]
            c = prev[x - channels] if x >= channels else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        prev = line
        for x in range(width):
            o = (y * width + x) * 4
            if kind == 6:
                out[o : o + 4] = line[x * 4 : x * 4 + 4]
            elif kind == 2:
                out[o], out[o + 1], out[o + 2], out[o + 3] = line[x * 3], line[x * 3 + 1], line[x * 3 + 2], 255
            elif kind == 3:
                p3 = line[x] * 3
                out[o], out[o + 1], out[o + 2] = palette[p3], palette[p3 + 1], palette[p3 + 2]
                out[o + 3] = 255
            else:
                out[o] = out[o + 1] = out[o + 2] = line[x]
                out[o + 3] = 255
    return width, height, out


# ---- colours in and out of 565 ----------------------------------------------

def to_565(r: int, g: int, b: int) -> int:
    """8-bit RGB to a 565 halfword, rounded to nearest (the shader expands it back)."""
    return (((r * 31 + 127) // 255) << 11) | (((g * 63 + 127) // 255) << 5) | ((b * 31 + 127) // 255)


def from_565(h: int) -> tuple[int, int, int]:
    """A 565 halfword to 8-bit RGB: (c << 3) | (c >> 2), the shaders' expansion."""
    r, g, b = (h >> 11) & 31, (h >> 5) & 63, h & 31
    return (r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)


# ---- the block decode (the reference; bc_decode.hlsli is the same for the GPU) ----

def palette_4(c0: int, c1: int, four: bool) -> list[tuple[int, int, int]]:
    """The decoded colours of a block's endpoints: the four-colour mode when `four`, else three."""
    p0, p1 = from_565(c0), from_565(c1)
    if not four:
        return [p0, p1, tuple((p0[i] + p1[i]) // 2 for i in range(3)), (0, 0, 0)]
    return [p0, p1, tuple((2 * p0[i] + p1[i]) // 3 for i in range(3)),
            tuple((p0[i] + 2 * p1[i]) // 3 for i in range(3))]


def palette_a(a0: int, a1: int, eight: bool) -> list[int]:
    """The decoded alpha values of a block's endpoints: the eight-value mode when `eight`, else six.
    Index 0 is a0 and the last interpolation is a1 itself (the BC3 spec's own table)."""
    if eight:
        return [a0] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)] + [a1]
    return [a0] + [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)] + [a1, 0, 255]


def decode_bc1_word(w0: int, w1: int, x: int, y: int) -> tuple[int, int, int, int]:
    """One texel of a BC1 block given its two words: RGBA 0-255 (the three-colour mode's index 3 is clear)."""
    c0, c1 = w0 & 0xFFFF, w0 >> 16
    index = (w1 >> (2 * (y * 4 + x))) & 3
    four = c0 > c1
    r, g, b = palette_4(c0, c1, four)[index]
    return r, g, b, 255 if four or index != 3 else 0


def decode_bc3_words(words: tuple[int, int, int, int], x: int, y: int) -> tuple[int, int, int, int]:
    """One texel of a BC3 block given its four words: RGBA 0-255."""
    a0, a1 = words[0] & 0xFF, (words[0] >> 8) & 0xFF
    bits = ((words[0] >> 16) | (words[1] << 16)) & 0xFFFFFFFFFFFF
    ai = (bits >> (3 * (y * 4 + x))) & 7
    alpha = palette_a(a0, a1, a0 > a1)[ai]
    c0, c1 = words[2] & 0xFFFF, words[2] >> 16
    pal = palette_4(c0, c1, True)  # BC3's colour block always takes the four colours
    index = (words[3] >> (2 * (y * 4 + x))) & 3
    r, g, b = pal[index]
    return r, g, b, alpha


def decode_blocks(blocks: bytes, width: int, height: int, fmt: int) -> bytearray:
    """The base level decoded to RGBA8, the reference the tests compare with."""
    per = BLOCK_WORDS[fmt]
    out = bytearray(width * height * 4)
    blocks_x = (width + 3) // 4
    for by in range((height + 3) // 4):
        for bx in range(blocks_x):
            at = (by * blocks_x + bx) * per * 4
            ws = struct.unpack_from(f"<{per}I", blocks, at)
            for y in range(min(4, height - by * 4)):
                for x in range(min(4, width - bx * 4)):
                    rgba = decode_bc1_word(ws[0], ws[1], x, y) if fmt == BC1 else decode_bc3_words(ws, x, y)
                    o = ((by * 4 + y) * width + bx * 4 + x) * 4
                    out[o : o + 4] = bytes(rgba)
    return out


# ---- the block encode (plain Python: the reference and the no-numpy path) ----

def _fit_endpoints(targets: list[int], w0s: list[int], w1s: list[int], scale: int) -> tuple[int, int]:
    """Least squares for one channel: each texel's target and its palette weights over `scale`
    (the value is (w0 * e0 + w1 * e1) / scale) give the rounded e0 and e1, 0..255."""
    a = sum(w0 * w0 for w0 in w0s)
    b = sum(w0 * w1 for w0, w1 in zip(w0s, w1s))
    c = sum(w1 * w1 for w1 in w1s)
    d = sum(scale * w0 * t for w0, t in zip(w0s, targets))
    e = sum(scale * w1 * t for w1, t in zip(w1s, targets))
    det = a * c - b * b
    if det == 0:
        return -1, -1
    e0 = (d * c - b * e + det // 2) // det
    e1 = (a * e - b * d + det // 2) // det
    return max(0, min(255, e0)), max(0, min(255, e1))


def _codes(h: int) -> tuple[int, int, int]:
    """A 565 halfword as its (r 0..31, g 0..63, b 0..31) codes."""
    return (h >> 11) & 31, (h >> 5) & 63, h & 31


def _pack_codes(r: int, g: int, b: int) -> int:
    return (max(0, min(31, r)) << 11) | (max(0, min(63, g)) << 5) | max(0, min(31, b))


def _starts_rgb(rgb: list[tuple[int, int, int]]) -> list[tuple[int, int]]:
    """The starting endpoint pairs: the colour box's corners, its corners inset by 1/16, 1/8 and 1/32,
    and the most and least luminous texel (2r + 3g + b). All integer, so the numpy path matches exactly."""
    lo = [min(t[i] for t in rgb) for i in range(3)]
    hi = [max(t[i] for t in rgb) for i in range(3)]
    out = [(to_565(*lo), to_565(*hi))]
    for div in INSET_DIVS:
        inset = [max(1, (hi[i] - lo[i]) // div) for i in range(3)]
        out.append((to_565(*[min(255, lo[i] + inset[i]) for i in range(3)]),
                    to_565(*[max(0, hi[i] - inset[i]) for i in range(3)])))
    lum = [2 * t[0] + 3 * t[1] + t[2] for t in rgb]
    out.append((to_565(*rgb[lum.index(min(lum))]), to_565(*rgb[lum.index(max(lum))])))
    return out


def _err_rgb(rgb: list[tuple[int, int, int]], c0: int, c1: int) -> tuple[int, list[int]]:
    """The squared error of a block against the pair's palette, and each texel's nearest entry."""
    pal = palette_4(c0, c1, True)
    picks = [min(range(4), key=lambda k: (t[0] - pal[k][0]) ** 2 + (t[1] - pal[k][1]) ** 2 +
             (t[2] - pal[k][2]) ** 2) for t in rgb]
    err = sum((t[0] - pal[p][0]) ** 2 + (t[1] - pal[p][1]) ** 2 + (t[2] - pal[p][2]) ** 2
              for t, p in zip(rgb, picks))
    return err, picks


def _encode_block_rgb(rgb: list[tuple[int, int, int]], rounds: int) -> tuple[int, int]:
    """One block's BC1 colour words (opaque; always the four-colour mode, c0 > c1)."""
    if all(t == rgb[0] for t in rgb):
        c = to_565(*rgb[0])
        return c | (c << 16), 0  # one colour: both endpoints it, every index 0
    best_c0, best_c1, best_err = 0, 0, None
    for s0, s1 in _starts_rgb(rgb):
        c0, c1 = s0, s1
        for _ in range(rounds + 1):  # the start's own picks, then `rounds` re-fits
            err, picks = _err_rgb(rgb, c0, c1)
            if best_err is None or err < best_err:
                best_err, best_c0, best_c1 = err, c0, c1
            weights = [WEIGHTS_4[p] for p in picks]
            w0s, w1s = [w[0] for w in weights], [w[1] for w in weights]
            ends = [_fit_endpoints([t[ch] for t in rgb], w0s, w1s, 3) for ch in range(3)]
            if any(e0 < 0 for e0, _ in ends):
                break
            c0, c1 = to_565(*[e[0] for e in ends]), to_565(*[e[1] for e in ends])
    # greedy perturbation of each endpoint's 565 codes (each ±1), accepted only when it improves
    c0, c1 = best_c0, best_c1
    for _ in range(SWEEPS):
        for which in (0, 1):
            for ch in (0, 1, 2):
                for delta in (-1, 1):
                    codes = list(_codes(c0 if which == 0 else c1))
                    codes[ch] += delta
                    cc = _pack_codes(*codes)
                    e0, e1 = (cc, c1) if which == 0 else (c0, cc)
                    err, _ = _err_rgb(rgb, e0, e1)
                    if err < best_err:
                        best_err, c0, c1 = err, e0, e1
    err, picks = _err_rgb(rgb, c0, c1)
    if c0 <= c1:  # the four-colour mode needs c0 > c1: swap and flip the picks
        c0, c1 = c1, c0
        picks = [p ^ 1 for p in picks]
    if c0 == c1:  # the decoder takes the three-colour mode: every index 0 (the colour itself)
        picks = [0] * len(picks)
    w1 = 0
    for i, p in enumerate(picks):
        w1 |= p << (2 * i)
    return c0 | (c1 << 16), w1  # word 0 holds c0 and c1 as halfwords (decode_bc1_word's own)


def _err_a(alphas: list[int], a0: int, a1: int) -> tuple[int, list[int]]:
    """The squared error of a block against the pair's alpha values, and each texel's nearest entry."""
    pal = palette_a(a0, a1, True)
    picks = [min(range(8), key=lambda k: (t - pal[k]) ** 2) for t in alphas]
    err = sum((t - pal[p]) ** 2 for t, p in zip(alphas, picks))
    return err, picks


def _encode_block_alpha(alphas: list[int], rounds: int) -> tuple[int, int]:
    """One block's BC3 alpha words: a0 | a1 << 8 | the first 16 index bits << 16, and the other 32."""
    if all(a == alphas[0] for a in alphas):
        return alphas[0] | (alphas[0] << 8), 0  # one value: both ends it, every index 0
    lo, hi = min(alphas), max(alphas)
    best_a0, best_a1, best_err = 0, 0, None
    for s0, s1 in ((hi, lo), ((hi + lo + 1) // 2, lo)):
        a0, a1 = s0, s1
        for _ in range(rounds + 1):
            err, picks = _err_a(alphas, a0, a1)
            if best_err is None or err < best_err:
                best_err, best_a0, best_a1 = err, a0, a1
            weights = [WEIGHTS_A[p] for p in picks]
            w0s, w1s = [w[0] for w in weights], [w[1] for w in weights]
            e0, e1 = _fit_endpoints(alphas, w0s, w1s, 7)
            if e0 < 0:
                break
            a0, a1 = e0, e1
    # greedy perturbation of each end (each ±1), accepted only when it improves
    a0, a1 = best_a0, best_a1
    for _ in range(SWEEPS):
        for which in (0, 1):
            for delta in (-1, 1):
                v = (a0 if which == 0 else a1) + delta
                v = max(0, min(255, v))
                e0, e1 = (v, a1) if which == 0 else (a0, v)
                err, _ = _err_a(alphas, e0, e1)
                if err < best_err:
                    best_err, a0, a1 = err, e0, e1
    err, picks = _err_a(alphas, a0, a1)
    if a0 <= a1:  # the eight-value mode needs a0 > a1: swap and flip the picks
        a0, a1 = a1, a0
        picks = [7 - p for p in picks]
    if a0 == a1:  # the decoder takes the six-value mode: every index 0 (the value itself)
        picks = [0] * len(picks)
    bits = 0
    for i, p in enumerate(picks):
        bits |= p << (3 * i)
    return a0 | (a1 << 8) | ((bits & 0xFFFF) << 16), (bits >> 16) & 0xFFFFFFFF


# ---- the block encode (numpy: the same integer steps, every block at once) ----

def _np_fit(targets, w0s, w1s, scale):
    """Vectorised _fit_endpoints: targets, w0s, w1s (N, 16); e0, e1 (N,) 0..255, -1 where no fit."""
    a = np.sum(w0s.astype(np.int64) * w0s, axis=1)
    b = np.sum(w0s.astype(np.int64) * w1s, axis=1)
    c = np.sum(w1s.astype(np.int64) * w1s, axis=1)
    d = np.sum(w0s.astype(np.int64) * targets * scale, axis=1)
    e = np.sum(w1s.astype(np.int64) * targets * scale, axis=1)
    det = a * c - b * b
    ok = det != 0
    safe = np.where(ok, det, 1)
    e0 = np.where(ok, np.clip((d * c - b * e + safe // 2) // safe, 0, 255), -1)
    e1 = np.where(ok, np.clip((a * e - b * d + safe // 2) // safe, 0, 255), -1)
    return e0, e1


def _np_to565(rgb):
    return (((rgb[..., 0] * 31 + 127) // 255) << 11) | (((rgb[..., 1] * 63 + 127) // 255) << 5) \
        | ((rgb[..., 2] * 31 + 127) // 255)


def _np_palette4(c0, c1):
    """(N, 4, 3) the decoded four colours, from 565 endpoints (N,) each -- palette_4's own."""
    def expand(c):
        r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
        return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], axis=1)
    p0, p1 = expand(c0), expand(c1)
    return np.stack([p0, p1, (2 * p0 + p1) // 3, (p0 + 2 * p1) // 3], axis=1)


def _np_nearest(targets, pal):
    """(N, 16) each texel's nearest palette entry: targets (N, 16, 3), pal (N, K, 3)."""
    d = targets.astype(np.int64)[:, :, None, :] - pal[:, None, :, :]
    err = np.sum(d * d, axis=3)
    return np.argmin(err, axis=2)


def _np_err_rgb(flat, c0, c1):
    """_err_rgb for (N, 16, 3): the per-block squared error and (N, 16) picks."""
    pal = _np_palette4(c0, c1)
    d = flat[:, :, None, :] - pal[:, None, :, :]
    err = np.min(np.sum(d * d, axis=3), axis=2).sum(axis=1)
    return err, np.argmin(np.sum(d * d, axis=3), axis=2)


def _np_starts_rgb(flat):
    """_starts_rgb for (N, 16, 3): the starting pairs, (N,) 565 halfwords each."""
    lo = flat.min(axis=1)
    hi = flat.max(axis=1)
    out = [(_np_to565(lo), _np_to565(hi))]
    for div in INSET_DIVS:
        inset = np.maximum((hi - lo) // div, 1)
        out.append((_np_to565(np.clip(lo + inset, 0, 255)), _np_to565(np.clip(hi - inset, 0, 255))))
    lum = flat[..., 0] * 2 + flat[..., 1] * 3 + flat[..., 2]
    rows = np.arange(flat.shape[0])
    out.append((_np_to565(flat[rows, lum.argmin(axis=1)]), _np_to565(flat[rows, lum.argmax(axis=1)])))
    return out


def _np_encode_rgb(flat, rounds):
    """_encode_block_rgb for (N, 16, 3) uint8 RGB: (N, 2) uint32 words."""
    n = flat.shape[0]
    flat = flat.astype(np.int64)
    w = np.array(WEIGHTS_4, dtype=np.int64)
    best_c0 = best_c1 = best_err = None
    for s0, s1 in _np_starts_rgb(flat):
        c0, c1 = s0, s1
        for _ in range(rounds + 1):
            err, picks = _np_err_rgb(flat, c0, c1)
            if best_err is None:
                best_c0, best_c1, best_err = c0, c1, err
            else:
                better = err < best_err
                best_err = np.where(better, err, best_err)
                best_c0 = np.where(better, c0, best_c0)
                best_c1 = np.where(better, c1, best_c1)
            ws = w[picks]
            ends = [_np_fit(flat[:, :, ch], ws[:, :, 0], ws[:, :, 1], 3) for ch in range(3)]
            if any(bool(np.any(e0 < 0)) for e0, _ in ends):
                break
            c0 = _np_to565(np.stack([e[0] for e in ends], axis=1))
            c1 = _np_to565(np.stack([e[1] for e in ends], axis=1))
    # greedy perturbation of each endpoint's 565 codes (each ±1), accepted only when it improves
    c0, c1 = best_c0, best_c1
    for _ in range(SWEEPS):
        for which in (0, 1):
            for ch in (0, 1, 2):
                for delta in (-1, 1):
                    base = c0 if which == 0 else c1
                    other = c1 if which == 0 else c0
                    r, g, b = (base >> 11) & 31, (base >> 5) & 63, base & 31
                    codes = [r, g, b]
                    codes[ch] = np.clip(codes[ch] + delta, 0, 63 if ch == 1 else 31)
                    cc = (codes[0] << 11) | (codes[1] << 5) | codes[2]
                    e0, e1 = (cc, other) if which == 0 else (other, cc)
                    err, _ = _np_err_rgb(flat, e0, e1)
                    better = err < best_err
                    best_err = np.where(better, err, best_err)
                    c0 = np.where(better, e0, c0)
                    c1 = np.where(better, e1, c1)
    err, picks = _np_err_rgb(flat, c0, c1)
    same = np.all(flat == flat[:, :1, :], axis=(1, 2))
    c = _np_to565(flat[:, 0, :])
    c0 = np.where(same, c, c0)
    c1 = np.where(same, c, c1)
    picks = np.where(same[:, None], 0, picks)
    swap = (~same) & (c0 <= c1)  # the four-colour mode needs c0 > c1: swap and flip (the pure path's own)
    c0, c1 = np.where(swap, c1, c0), np.where(swap, c0, c1)
    picks = np.where(swap[:, None], picks ^ 1, picks)
    picks = np.where((c0 == c1)[:, None], 0, picks)  # the three-colour mode: every index 0
    w1 = np.zeros(n, dtype=np.uint64)
    for i in range(16):
        w1 |= picks[:, i].astype(np.uint64) << (2 * i)
    w0 = c0.astype(np.uint64) | (c1.astype(np.uint64) << 16)  # word 0 holds c0 and c1 as halfwords
    return np.stack([w0.astype(np.uint32), w1.astype(np.uint32)], axis=1)


def _np_encode_alpha(flat, rounds):
    """_encode_block_alpha for (N, 16) uint8 alpha: (N, 2) uint32 words."""
    n = flat.shape[0]
    flat = flat.astype(np.int64)
    w = np.array(WEIGHTS_A, dtype=np.int64)

    def err_of(a0, a1):
        pal = (w[None, :, 0] * a0[:, None] + w[None, :, 1] * a1[:, None]) // 7
        d = flat[:, :, None] - pal[:, None, :]
        return np.min(d * d, axis=2).sum(axis=1), np.argmin(d * d, axis=2)

    lo = flat.min(axis=1)
    hi = flat.max(axis=1)
    best_a0 = best_a1 = best_err = None
    for s0, s1 in ((hi, lo), ((hi + lo + 1) // 2, lo)):
        a0, a1 = s0, s1
        for _ in range(rounds + 1):
            err, picks = err_of(a0, a1)
            if best_err is None:
                best_a0, best_a1, best_err = a0, a1, err
            else:
                better = err < best_err
                best_err = np.where(better, err, best_err)
                best_a0 = np.where(better, a0, best_a0)
                best_a1 = np.where(better, a1, best_a1)
            ws = w[picks]
            e0, e1 = _np_fit(flat, ws[:, :, 0], ws[:, :, 1], 7)
            if bool(np.any(e0 < 0)):
                break
            a0, a1 = e0, e1
    # greedy perturbation of each end (each ±1), accepted only when it improves
    a0, a1 = best_a0, best_a1
    for _ in range(SWEEPS):
        for which in (0, 1):
            for delta in (-1, 1):
                v = np.clip((a0 if which == 0 else a1) + delta, 0, 255)
                e0, e1 = (v, a1) if which == 0 else (a0, v)
                err, _ = err_of(e0, e1)
                better = err < best_err
                best_err = np.where(better, err, best_err)
                a0 = np.where(better, e0, a0)
                a1 = np.where(better, e1, a1)
    err, picks = err_of(a0, a1)
    same = np.all(flat == flat[:, :1], axis=1)
    a0 = np.where(same, flat[:, 0], a0)
    a1 = np.where(same, flat[:, 0], a1)
    picks = np.where(same[:, None], 0, picks)
    swap = (~same) & (a0 <= a1)  # the eight-value mode needs a0 > a1: swap and flip
    a0, a1 = np.where(swap, a1, a0), np.where(swap, a0, a1)
    picks = np.where(swap[:, None], 7 - picks, picks)
    picks = np.where((a0 == a1)[:, None], 0, picks)  # the six-value mode: every index 0
    bits = np.zeros(n, dtype=np.uint64)  # the 48 index bits, as the pure path's own big int
    for i in range(16):
        bits |= picks[:, i].astype(np.uint64) << (3 * i)
    w0 = a0.astype(np.uint32) | (a1.astype(np.uint32) << 8) | ((bits & 0xFFFF).astype(np.uint32) << 16)
    w1 = (bits >> 16).astype(np.uint32)
    return np.stack([w0, w1], axis=1)


def encode_block_rgb_pure(rgb: list[tuple[int, int, int]]) -> tuple[int, int]:
    return _encode_block_rgb(rgb, ROUNDS)


def encode_block_alpha_pure(alphas: list[int]) -> tuple[int, int]:
    return _encode_block_alpha(alphas, ROUNDS)


# ---- whole images (numpy) ------------------------------------------------------

def _blocks_of(rgba: bytes, width: int, height: int):
    """The texels as blocks: rgb (N, 16, 3) and alpha (N, 16) uint8, past-the-edge texels clamped."""
    arr = np.frombuffer(rgba, dtype=np.uint8).reshape(height, width, 4).astype(np.int64)
    bx, by = (width + 3) // 4, (height + 3) // 4
    pad = np.zeros((by * 4, bx * 4, 4), dtype=np.int64)
    pad[:height, :width] = arr
    if bx * 4 > width:  # clamp, as the plain loops of the reference do
        pad[:height, width:] = arr[:, width - 1 : width]
    if by * 4 > height:
        pad[height:, :] = pad[height - 1 : height, :]
    blocks = pad.reshape(by, 4, bx, 4, 4).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 4)
    return blocks[:, :, :3].astype(np.uint8), blocks[:, :, 3].astype(np.uint8)


def _mip_chain(rgba: bytes, width: int, height: int) -> list[tuple[bytes, int, int]]:
    """The base and its smaller copies (mips.c's walk: halve each side while over 1, the 2x2 averaged
    with the edge clamped)."""
    chain = [(bytes(rgba), width, height)]
    w, h = width, height
    while w > 1 or h > 1:
        level = np.frombuffer(chain[-1][0], dtype=np.uint8).reshape(h, w, 4).astype(np.int64)
        nw, nh = w // 2 if w > 1 else 1, h // 2 if h > 1 else 1
        pad = level
        if w & 1:
            pad = np.concatenate([pad, pad[:, -1:, :]], axis=1)
        if h & 1:
            pad = np.concatenate([pad, pad[-1:, :, :]], axis=0)
        nxt = ((pad[0::2, 0::2] + pad[0::2, 1::2] + pad[1::2, 0::2] + pad[1::2, 1::2] + 2) // 4).astype(np.uint8)
        nxt = np.ascontiguousarray(nxt[:nh, :nw])  # an odd side over 1 drops its last texel (mips.c: w / 2)
        chain.append((nxt.tobytes(), nw, nh))
        w, h = nw, nh
    return chain


def encode_rgba(rgba: bytes, width: int, height: int) -> tuple[int, int, bytes]:
    """A texture's RGBA8 to (format, flags, block words): BC3 when any alpha is not 255, else BC1, with
    every smaller copy encoded after the base (mips.c's walk). Needs numpy (pip install numpy)."""
    if np is None:
        raise SystemExit("bc_encode: numpy not found (pip install numpy)")
    alpha = np.frombuffer(rgba, dtype=np.uint8).reshape(-1, 4)[:, 3]
    has_alpha = bool(np.any(alpha != 255))
    fmt = BC3 if has_alpha else BC1
    flags = FLAG_BINARY_ALPHA if bool(np.all((alpha == 0) | (alpha == 255))) else 0
    words = bytearray()
    for level, lw, lh in _mip_chain(rgba, width, height):
        rgb, a = _blocks_of(level, lw, lh)
        ws = _np_encode_rgb(rgb, ROUNDS)
        if fmt == BC3:
            aws = _np_encode_alpha(a, ROUNDS)
        for i in range(ws.shape[0]):
            if fmt == BC1:
                words += struct.pack("<2I", int(ws[i, 0]), int(ws[i, 1]))
            else:
                words += struct.pack("<4I", int(aws[i, 0]), int(aws[i, 1]), int(ws[i, 0]), int(ws[i, 1]))
    return fmt, flags, bytes(words)


# ---- KH2 models' HD pictures (-<n>.dds): hd_bc_more's .kbc ---------------------

def bc3_to_bc1(blocks: bytes) -> bytes:
    """BC3 blocks' colour halves as BC1, exactly (kbc_adapt.h's khdays_kbc_bc3_to_bc1): BC3's colour block
    always takes the four colours, BC1 only when c0 > c1, so c0 < c1 swaps the endpoints and flips each
    index's low bit, and c0 == c1 (one colour) sends every index to 0. For blocks whose alphas are all 255."""
    w = np.frombuffer(blocks, dtype="<u4").reshape(-1, 4)
    cw0, cw1 = w[:, 2].copy(), w[:, 3].copy()
    c0, c1 = cw0 & 0xFFFF, cw0 >> 16
    swap, same = c0 < c1, c0 == c1
    cw0[swap] = c1[swap] | (c0[swap] << 16)
    cw1[swap] ^= 0x55555555
    cw1[same] = 0
    return np.stack([cw0, cw1], axis=1).astype("<u4").tobytes()


def _dds_565(c):
    """dds.cpp's own 565 expansion (c * 255 / max, truncated): (N, 3) int64."""
    return np.stack([((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31], axis=-1)


def decode_dxt5_dds(body: bytes, width: int, height: int) -> bytes:
    """A DXT5 DDS's blocks to RGBA8 as assets/src/dds.cpp's decode_bc3 does (its own 565 expansion), so the
    .kbc's smaller copies start from the texels the runtime's RGBA8 path had."""
    bx, by = (width + 3) // 4, (height + 3) // 4
    b = np.frombuffer(body[: bx * by * 16], dtype=np.uint8).reshape(-1, 16).astype(np.int64)
    a0, a1 = b[:, 0], b[:, 1]
    i = np.arange(1, 7)
    eight = np.concatenate([a0[:, None], a1[:, None], ((7 - i) * a0[:, None] + i * a1[:, None]) // 7], axis=1)
    j = np.arange(1, 5)
    six = np.concatenate([a0[:, None], a1[:, None], ((5 - j) * a0[:, None] + j * a1[:, None]) // 5,
                          np.zeros((len(b), 1), np.int64), np.full((len(b), 1), 255, np.int64)], axis=1)
    apal = np.where((a0 > a1)[:, None], eight, six)
    abits = sum(b[:, 2 + k] << (8 * k) for k in range(6))
    aidx = (abits[:, None] >> (3 * np.arange(16))) & 7
    alpha = np.take_along_axis(apal, aidx, axis=1)
    p0, p1 = _dds_565(b[:, 8] | (b[:, 9] << 8)), _dds_565(b[:, 10] | (b[:, 11] << 8))
    cpal = np.stack([p0, p1, (2 * p0 + p1) // 3, (p0 + 2 * p1) // 3], axis=1)  # (N, 4, 3)
    cbits = b[:, 12] | (b[:, 13] << 8) | (b[:, 14] << 16) | (b[:, 15] << 24)
    cidx = (cbits[:, None] >> (2 * np.arange(16))) & 3
    rgb = np.take_along_axis(cpal, cidx[:, :, None].repeat(3, axis=2), axis=1)
    texels = np.concatenate([rgb, alpha[:, :, None]], axis=2).astype(np.uint8)  # (N, 16, 4)
    img = texels.reshape(by, bx, 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(by * 4, bx * 4, 4)
    return np.ascontiguousarray(img[:height, :width]).tobytes()


def read_dds(path: Path) -> tuple[int, int, bytes, bytes | None]:
    """(width, height, RGBA8, the DXT5 blocks or None) of a DXT5 or plain 32-bit DDS, decoded as dds.cpp."""
    data = path.read_bytes()
    if len(data) < 128 or data[:4] != b"DDS ":
        raise ValueError(f"{path}: not a DDS picture")
    height, width = struct.unpack_from("<II", data, 12)
    fourcc, bits = data[84:88], struct.unpack_from("<I", data, 88)[0]
    body = data[128:]
    if fourcc == b"DXT5":
        need = ((width + 3) // 4) * ((height + 3) // 4) * 16
        if len(body) < need:
            raise ValueError(f"{path}: DDS picture cut short")
        return width, height, decode_dxt5_dds(body, width, height), bytes(body[:need])
    if fourcc == b"\0\0\0\0" and bits == 32:
        if len(body) < width * height * 4:
            raise ValueError(f"{path}: DDS picture cut short")
        px = np.frombuffer(body[: width * height * 4], dtype="<u4").astype(np.int64)
        out = np.zeros((width * height, 4), np.uint8)
        for c, mask in enumerate(struct.unpack_from("<4I", data, 92)):
            if mask == 0:
                out[:, c] = 255 if c == 3 else 0
                continue
            shift = (mask & -mask).bit_length() - 1
            top = mask >> shift
            out[:, c] = ((px & mask) >> shift) * 255 // top
        return width, height, out.tobytes(), None
    raise ValueError(f"{path}: DDS kind {fourcc!r} not read (DXT5 and plain 32-bit only)")


def encode_dds(path: Path) -> tuple[int, int, int, int, bytes]:
    """A KH2 model's HD picture as a .kbc's (width, height, format, flags, blocks). A DXT5's own base blocks
    are kept (no second loss), its smaller copies encoded from its decode; an all-opaque one is kept as BC1
    (bc3_to_bc1, exact). A 32-bit one is encoded as a PNG's would be."""
    width, height, rgba, dxt5 = read_dds(path)
    if dxt5 is None:
        fmt, flags, blocks = encode_rgba(rgba, width, height)
        return width, height, fmt, flags, blocks
    alpha = np.frombuffer(rgba, dtype=np.uint8).reshape(-1, 4)[:, 3]
    flags = FLAG_BINARY_ALPHA if bool(np.all((alpha == 0) | (alpha == 255))) else 0
    words = bytearray(dxt5)
    for level, lw, lh in _mip_chain(rgba, width, height)[1:]:
        rgb, a = _blocks_of(level, lw, lh)
        ws, aws = _np_encode_rgb(rgb, ROUNDS), _np_encode_alpha(a, ROUNDS)
        words += np.stack([aws[:, 0], aws[:, 1], ws[:, 0], ws[:, 1]], axis=1).astype("<u4").tobytes()
    if bool(np.all(alpha == 255)):
        return width, height, BC1, flags, bc3_to_bc1(bytes(words))
    return width, height, BC3, flags, bytes(words)


if __name__ == "__main__":
    # a quick look: bc_encode.py <in.png> [out.kbc] (writes beside the PNG by default)
    src = Path(sys.argv[1])
    w, h, rgba = read_png_rgba(src)
    fmt, flags, blocks = encode_rgba(bytes(rgba), w, h)
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else src.with_suffix(".kbc")
    write_kbc(out, w, h, fmt, flags, blocks)
    print(f"{out}: {w}x{h} {'BC3' if fmt == BC3 else 'BC1'} flags {flags}, "
          f"{len(blocks) / 1048576:.2f} MB ({len(rgba) / 1048576:.2f} MB RGBA8)")
