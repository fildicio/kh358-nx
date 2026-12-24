#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""draw-state-check: every GPU draw state in the Switch host code is set on purpose (15 Dec 2026).

Three silent traps of deko3d's defaults have blanked the picture on hardware with no error:
  cull  -- dkRasterizerStateDefaults / dk::RasterizerState{} cull back faces: a quad wound the other
           way draws nothing (gl2d 2 Dec, pic_quads 15 Dec).
  depth -- dkDepthStencilStateDefaults turns a LESS depth test on: with no depth target every
           fragment can be dropped.
  blend -- dkBlendStateSetFactors / setFactors only store factors: without the blend enabled
           (dkColorStateSetBlendEnable / setBlendEnableMask) they do nothing.

Rules (every .c/.cpp under port/host/switch):
  cull:  a rasterizer state that is bound must have its cull mode set within 15 lines of its
         initialisation, or carry the comment `draw-state: cull-ok` (culling wanted on purpose).
  depth: dkDepthStencilStateDefaults(&v) must be followed within 15 lines by an explicit
         `depthTestEnable` on v, or carry `draw-state: depth-target` (a depth target is bound).
  blend: blend factors other than a plain replace (One, Zero) need a blend enable within 40
         lines, or `draw-state: blend-ok`.
EXCLUDED lists files that are compiled but switched off; remove a file from it before reviving it.

Usage: check-draw-state.py [root]          -- exit 1 and the offending lines on a violation
       check-draw-state.py --selftest      -- the rules must catch three sabotaged snippets
"""
import os
import re
import sys

EXCLUDED = {
    # hd_2d_gl = off since the 4 Dec A/B (raster slower); its over_cover factors are never enabled.
    "gl2d_switch.c": "hd_2d_gl off (4 Dec); review its blend enables before reviving it",
}

RAST_C = re.compile(r"dkRasterizerStateDefaults\(\s*&\s*([\w.>\-]+)\s*\)")
RAST_CPP = re.compile(r"dk::RasterizerState\s+(\w+)\s*\{\s*\}")
DEPTH = re.compile(r"dkDepthStencilStateDefaults\(\s*&\s*([\w.>\-]+)\s*\)")
FACTORS = re.compile(r"(dkBlendStateSetFactors\s*\(|\.setFactors\s*\()(.*)")
ENABLE = re.compile(r"dkColorStateSetBlendEnable|setBlendEnableMask|blendEnableMask|setBlendEnable\b")


def window(lines, i, n):
    return "\n".join(lines[max(0, i - 2): i + n + 1])


def check_text(name, text):
    out = []
    lines = text.split("\n")
    for i, line in enumerate(lines):
        for rx in (RAST_C, RAST_CPP):
            m = rx.search(line)
            if not m:
                continue
            var = m.group(1)
            base = re.escape(var.split("->")[-1].split(".")[-1])
            after = "\n".join(lines[i + 1: i + 400])  # bound later in the same function (or close by)
            bound = re.search(r"(BindRasterizerState|bindRasterizerState)\s*\([^;]*\b" + base + r"\b", after)
            if bound and re.search(r"dk::RasterizerState\s+" + base + r"\s*\{", after[:bound.start()]):
                bound = None  # a later, separate declaration of the same name is the one bound
            if not bound:
                continue  # declared, never bound: no draw uses it
            w = window(lines, i, 15)
            if not (re.search(base + r"\s*(\.|->)\s*cullMode", w) or re.search(base + r"\.setCullMode\(", w)
                    or "draw-state: cull-ok" in w):
                out.append(f"{name}:{i + 1}: cull: `{var}` bound with the default back-face cull "
                           "(set cullMode, or mark `draw-state: cull-ok`)")
        m = DEPTH.search(line)
        if m:
            var = m.group(1)
            w = window(lines, i, 15)
            if not ("depthTestEnable" in w or "draw-state: depth-target" in w):
                out.append(f"{name}:{i + 1}: depth: `{var}` keeps the defaults' LESS depth test "
                           "(set depthTestEnable, or mark `draw-state: depth-target`)")
        m = FACTORS.search(line)
        if m:
            args = m.group(2)
            if re.match(r"\s*&?\s*[\w\[\].>\-]+\s*,\s*DkBlendFactor_One\s*,\s*DkBlendFactor_Zero\b", args) or \
               re.match(r"\s*DkBlendFactor_One\s*,\s*DkBlendFactor_Zero\b", args):
                continue  # a plain replace: the same with the blend off
            lo, hi = max(0, i - 40), i + 41
            w = "\n".join(lines[lo:hi])
            if not (ENABLE.search(w) or "draw-state: blend-ok" in w):
                out.append(f"{name}:{i + 1}: blend: factors stored but no blend enable within 40 lines "
                           "(dkColorStateSetBlendEnable / setBlendEnableMask, or mark `draw-state: blend-ok`)")
    return out


# files that MUST be scanned (a rename or an EXCLUDED entry must not let a draw escape the rules)
REQUIRED = ("raster2d_deko3d.c", "raster2d_probe.c", "compose2d_deko3d.c")


# raster2d is a compute pass (17 Dec: its fragment draw faulted the GPU on hardware): no draw state of its own, and the
# file must stay free of any graphics call so the two paths are never both there
R2D_GRAPHICS = re.compile(r"dkCmdBufDraw|BindRenderTargets|DkStageFlag_GraphicsMask|BindRasterizerState|BindVtxBuffer|DkStage_Fragment")


def check_tree(root):
    d = os.path.join(root, "port", "host", "switch")
    problems, files = [], 0
    for need in REQUIRED:
        if need in EXCLUDED or not os.path.exists(os.path.join(d, need)):
            problems.append(f"{need}: a draw file the rules must cover is missing or excluded")
    for f in sorted(os.listdir(d)):
        if not f.endswith((".c", ".cpp")) or f in EXCLUDED:
            continue
        files += 1
        with open(os.path.join(d, f), encoding="utf-8", errors="replace") as h:
            text = h.read()
        problems += check_text(f, text)
        if f == "raster2d_deko3d.c":
            for i, line in enumerate(text.split("\n")):
                if R2D_GRAPHICS.search(line):
                    problems.append(f"{f}:{i + 1}: a graphics call in raster2d's compute pass ({line.strip()})")
    return problems, files


SABOTAGES = {
    "cull": "DkRasterizerState raster;\ndkRasterizerStateDefaults(&raster);\n"
            "dkCmdBufBindRasterizerState(cb, &raster);\n",
    "depth": "DkDepthStencilState depth;\ndkDepthStencilStateDefaults(&depth);\n"
             "dkCmdBufBindDepthStencilState(cb, &depth);\n",
    "blend": "dkColorStateDefaults(&color);\n"
             "dkBlendStateSetFactors(&blend, DkBlendFactor_One, DkBlendFactor_InvSrcAlpha, "
             "DkBlendFactor_One, DkBlendFactor_InvSrcAlpha);\n",
}
GOOD = ("DkRasterizerState raster;\ndkRasterizerStateDefaults(&raster);\nraster.cullMode = DkFace_None;\n"
        "dkCmdBufBindRasterizerState(cb, &raster);\nmemset(&depth, 0, sizeof(depth));\n"
        "dkColorStateSetBlendEnable(&color, 0, true);\n"
        "dkBlendStateSetFactors(&blend, DkBlendFactor_One, DkBlendFactor_InvSrcAlpha, "
        "DkBlendFactor_One, DkBlendFactor_InvSrcAlpha);\n")


def selftest():
    ok = True
    for rule, text in SABOTAGES.items():
        got = check_text("sabotage.c", text)
        caught = any(f": {rule}:" in p for p in got)
        print(f"draw-state selftest: {rule} sabotage {'caught' if caught else 'MISSED'}")
        ok &= caught
    clean = check_text("good.c", GOOD)
    print(f"draw-state selftest: a correct block {'passes' if not clean else 'FLAGGED: ' + '; '.join(clean)}")
    return ok and not clean


def main():
    if "--selftest" in sys.argv:
        sys.exit(0 if selftest() else 1)
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    if not selftest():
        print("draw-state-check: FAIL (the checker's own selftest)")
        sys.exit(1)
    problems, files = check_tree(root)
    if problems:
        print("draw-state-check: FAIL")
        for p in problems:
            print("  " + p)
        sys.exit(1)
    print(f"draw-state-check: PASS, {files} files: every bound rasterizer state sets its cull, every depth "
          f"default is decided, every blend's factors are enabled (excluded: {', '.join(EXCLUDED)})")


if __name__ == "__main__":
    main()
