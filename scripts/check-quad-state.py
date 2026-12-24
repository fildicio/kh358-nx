#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""quad-state-check: pic_quads' GPU draw state contract, checked at BUILD time (15 Dec's lesson).

The pic_quads quad draw (onescreen_deko3d.c's `if (quads_frame)` block) drew NOTHING on hardware,
faultlessly: 0.04 ms of GPU time, a blank picture every "on" window. The block bound
dkRasterizerStateDefaults' rasterizer state -- cullMode = DkFace_Back, frontFace = CCW (deko3d.h) --
on quads wound back, so every triangle was culled; it also left the depth defaults' LESS test on
with no depth target bound, and bound over-blend factors with the blend itself never enabled
(DkColorState.blendEnableMask is what turns DkBlendState on -- the factors alone are dead state).
Every other quads draw in the tree (compose2d_deko3d.c's bands and quads2d, pic_raster's block,
gl2d_switch.c's clear quad) already carries `raster.cullMode = DkFace_None` and a zeroed depth
state -- gl2d_switch.c names this exact trap: "the same default-cull trap ... the targets never
cleared either". This check makes that contract mechanical for pic_quads' draw block, so a
reintroduction fails the build (and tools/tests/pic_quads_test.sh) before any hardware run.

Usage: check-quad-state.py [path/to/onescreen_deko3d.c]
Exit: 0 with 'quad-state-check: PASS, ...' or 1 naming every broken contract and its fix.

The alpha blend factors are part of the contract since REPORT-quadsfsr.md: the picture's alpha byte is
fsr_mask's mark (the present's masked grow reads it at 0.5), so a replace run must write it whole
(alpha ONE/ZERO) and an image run must clear it (alpha ZERO/ZERO) -- never the colour's factors.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_SOURCE = os.path.join(ROOT, "port", "host", "switch", "onescreen_deko3d.c")


def strip_comments(text):
    """Comments carry prose with parens and punctuation; only code counts for matching."""
    return re.sub(r"/\*.*?\*/", "", text, flags=re.S)


def quads_draw_block(text):
    """The `if (quads_frame) { ... }` block that calls dkCmdBufDraw -- brace-matched, unique."""
    blocks = []
    for m in re.finditer(r"if \(quads_frame\) \{", text):
        depth = 0
        for i in range(m.end() - 1, len(text)):
            if text[i] == "{":
                depth += 1
            elif text[i] == "}":
                depth -= 1
                if depth == 0:
                    blocks.append(text[m.start():i + 1])
                    break
    return [b for b in blocks if "dkCmdBufDraw(" in b]


def ordered(block, *steps):
    """True when every step's text appears in order inside block."""
    at = 0
    for step in steps:
        found = block.find(step, at)
        if found < 0:
            return False
        at = found + len(step)
    return True


def check(path):
    errors = []
    with open(path, "r", encoding="utf-8") as f:
        text = strip_comments(f.read())
    blocks = quads_draw_block(text)
    if len(blocks) != 1:
        errors.append("expected exactly one `if (quads_frame)` block calling dkCmdBufDraw, found %d"
                      % len(blocks))
        return errors
    block = blocks[0]

    # 1. the default-cull trap (the blank-quads bug itself): dkRasterizerStateDefaults culls back
    # faces and these quads wind back -- the cull must be off before the state is bound.
    if not ordered(
            block, "dkRasterizerStateDefaults(&raster);", "raster.cullMode = DkFace_None;",
            "dkCmdBufBindRasterizerState"):
        errors.append("the quads draw must bind a cull-off rasterizer state "
                      "(`dkRasterizerStateDefaults(&raster); raster.cullMode = DkFace_None; ... "
                      "dkCmdBufBindRasterizerState`): the default culls back faces and these quads "
                      "wind back -- every fragment dropped, silently")

    # 2. no depth target is bound: the depth defaults' LESS test must not survive to the draw
    # (every proven quads draw zeroes the state: "no depth target: every test off").
    if "dkDepthStencilStateDefaults" in block:
        errors.append("the depth state must be memset to zero (no depth target: every test off), "
                      "never dkDepthStencilStateDefaults (its LESS test against no target)")
    elif not ordered(block, "memset(&depth, 0, sizeof(depth))", "dkCmdBufBindDepthStencilState"):
        errors.append("the depth state must be zeroed before it is bound "
                      "(`memset(&depth, 0, sizeof(depth)); dkCmdBufBindDepthStencilState(...)`")

    # 3. the over blend (ONE, INV_SRC_ALPHA) is the walk's image stack -- DkBlendState's factors
    # are dead state until DkColorState.blendEnableMask turns the blend on.
    if not ordered(block, "dkColorStateDefaults(&color);", "dkColorStateSetBlendEnable(&color, 0, true);",
                   "dkCmdBufBindColorState"):
        errors.append("the over-blend must be enabled on the colour target before the factors bind "
                      "(`dkColorStateSetBlendEnable(&color, 0, true);`) -- factors alone are dead state")

    # 4. the picture's RGBA must all be writable (a colour write mask of 0 is another silent blank).
    if not ordered(block, "dkColorWriteStateSetMask(&write, 0, DkColorMask_RGBA);",
                   "dkCmdBufBindColorWriteState"):
        errors.append("the colour write mask must be DkColorMask_RGBA before the write state binds")

    # 5. the marks (REPORT-quadsfsr.md): the picture's alpha byte IS fsr_mask's mark. A replace run
    # (the ground's and a shape's fragments) must write the fragment's mark whole -- alpha factors
    # (ONE, ZERO) -- and an image run must clear it where the image covers -- alpha (ZERO, ZERO).
    # Leaving the alpha factors as the colour's turns the byte into the over blend's coverage and the
    # masked grow picks the wrong texels. Both tuples are contracts, byte for byte.
    if not re.search(
            r"dkBlendStateSetFactors\(\s*&\w+\s*,\s*DkBlendFactor_One\s*,\s*DkBlendFactor_Zero\s*,"
            r"\s*DkBlendFactor_One\s*,\s*DkBlendFactor_Zero\s*\)", block):
        errors.append("the replace run's blend must be (ONE, ZERO) colour and (ONE, ZERO) alpha "
                      "(`dkBlendStateSetFactors(&blend, DkBlendFactor_One, DkBlendFactor_Zero, "
                      "DkBlendFactor_One, DkBlendFactor_Zero)`): the alpha byte is fsr_mask's mark "
                      "and the fragment writes it whole")
    if not re.search(
            r"dkBlendStateSetFactors\(\s*&\w+\s*,\s*DkBlendFactor_One\s*,\s*DkBlendFactor_InvSrcAlpha\s*,"
            r"\s*DkBlendFactor_Zero\s*,\s*DkBlendFactor_Zero\s*\)", block):
        errors.append("the image run's blend must be (ONE, INV_SRC_ALPHA) colour and (ZERO, ZERO) alpha "
                      "(`dkBlendStateSetFactors(&over, DkBlendFactor_One, DkBlendFactor_InvSrcAlpha, "
                      "DkBlendFactor_Zero, DkBlendFactor_Zero)`): the image over-s the colour and "
                      "clears the mark where it covers -- the colour's alpha factors would leave the "
                      "mark standing")
    return errors


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_SOURCE
    errors = check(path)
    if errors:
        print("quad-state-check: FAIL, %s" % os.path.relpath(path, ROOT))
        for e in errors:
            print("  %s" % e)
        print("  every quads draw in the tree is the reference (compose2d_deko3d.c's bands, "
              "pic_raster's block, gl2d_switch.c's clear quad): cull off, depth zeroed, "
              "blend on when factors are bound, RGBA writes.")
        return 1
    print("quad-state-check: PASS, pic_quads' draw block: cull off, no depth test, "
          "over-blend on, RGBA writes, mark alpha factors (replace ONE/ZERO, image ZERO/ZERO)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
