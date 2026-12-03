#!/usr/bin/env python3
"""The gl2d binding audit: every shader's declared layout(binding = N) against what the emitter
actually binds at its call sites, checked at BUILD time.

Why: the emitter's binds live in C code a screen away from the GLSL that reads them, and the
SSBO/UBO slot numbers have no compiler-checked link. The 3 Dec session produced two examples
of how that gap bites: a claimed "binding bug" that was NOT one (the call site's firstId=1 was
the missing fact -- the audit would have forced reading the call site before claiming), and a
whole campaign of hardware runs spent on faults that a contract check makes visible offline.
This is the KH-DAYS-VITA port's discipline applied to our own weakest seam: never trust that
two files agree -- check the contract, mechanically, before hardware.

PASS line: 'bindings-check: PASS, N stages audited'.
"""
import argparse
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHADERS = os.path.join(ROOT, "port", "switch", "shaders")
EMITTER = os.path.join(ROOT, "port", "host", "switch", "gl2d_switch.c")

# The contract: shader file -> (stage, kind, binding) -> the buffer the emitter binds there.
# kinds: ssbo (std430 buffers), ubo (std140 uniform blocks), image (rgba8 images).
CONTRACT = {
    "gl2d_text.frag.glsl": {
        ("frag", "ubo", 0): "the TU page (BindUniformBuffers Fragment firstId 0)",
        ("frag", "ssbo", 0): "desc", ("frag", "ssbo", 1): "bg",
        ("frag", "ssbo", 2): "bgext", ("frag", "ssbo", 3): "hd",
    },
    "gl2d_affine.frag.glsl": {
        ("frag", "ubo", 0): "the AU page (BindUniformBuffers Fragment firstId 0)",
        ("frag", "ssbo", 0): "bg", ("frag", "ssbo", 1): "bgext",
        ("frag", "ssbo", 2): "palette", ("frag", "ssbo", 3): "hd",
    },
    "gl2d_sprites.vert.glsl": {
        ("vert", "ubo", 0): "the SU page (BindUniformBuffers Vertex firstId 0)",
    },
    "gl2d_sprites.frag.glsl": {
        ("frag", "ubo", 0): "the SU page (BindUniformBuffers Fragment firstId 0)",
        ("frag", "ssbo", 0): "obj", ("frag", "ssbo", 1): "objext",
        ("frag", "ssbo", 2): "palette", ("frag", "ssbo", 3): "hd",
    },
    "gl2d_elements.vert.glsl": {
        ("vert", "ubo", 0): "the EU page (BindUniformBuffers Vertex firstId 0)",
    },
    "gl2d_elements.frag.glsl": {
        ("frag", "ubo", 0): "the EU page (BindUniformBuffers Fragment firstId 0)",
        ("frag", "ssbo", 1): "desc", ("frag", "ssbo", 2): "bgext", ("frag", "ssbo", 3): "hd",
    },
    "gl2d_stack.comp.glsl": {
        ("comp", "ubo", 0): "the stack page",
        ("comp", "ssbo", 0): "desc", ("comp", "ssbo", 1): "layer3d", ("comp", "ssbo", 2): "vram",
        ("comp", "image", 0): "out", ("comp", "image", 1): "layer0", ("comp", "image", 2): "layer1",
        ("comp", "image", 3): "layer2", ("comp", "image", 4): "layer3",
        ("comp", "image", 5): "spr_colour", ("comp", "image", 6): "spr_meta",
        ("comp", "image", 7): "el_fold",
    },
}

# The emitter's call sites the contract is built on: if any of these patterns disappears from
# gl2d_switch.c, the contract is stale and the build must fail rather than audit lies.
CALL_SITES = [
    # (a regex that must appear in gl2d_switch.c, what it is)
    (r"dkCmdBufBindUniformBuffers\(g\.cmdbuf, DkStage_Fragment, 0, uniform, 1\)",
     "the layer draws' uniform (Fragment slot 0)"),
    (r"dkCmdBufBindStorageBuffers\(g\.cmdbuf, DkStage_Fragment, 0, inputs, 4\)",
     "the layer draws' four extents (Fragment slots 0-3, unit_extents)"),
    (r"dkCmdBufBindUniformBuffers\(g\.cmdbuf, DkStage_Vertex, 0, uniform, 1\)",
     "the sprites'/elements' vertex uniform (slot 0)"),
    (r"const DkBufExtents inputs\[3\] = \{\{g\.gpu->desc, g\.gpu->desc_bytes\}",
     "the elements' own inputs[3] (desc first -- bound at firstId 1)"),
    (r"dkCmdBufBindStorageBuffers\(g\.cmdbuf, DkStage_Fragment, 1, inputs, 3\)",
     "the elements' three extents (Fragment slots 1-3 -- firstId 1, the fact that retracked 3 Dec)"),
    (r"dkCmdBufBindStorageBuffers\(g\.cmdbuf, DkStage_Compute, 0, inputs, 3\)",
     "the stack's three extents (Compute slots 0-2)"),
    (r"dkCmdBufBindUniformBuffers\(g\.cmdbuf, DkStage_Compute, 0, uniform, 1\)",
     "the stack's uniform (Compute slot 0)"),
    (r"dkCmdBufBindImageDescriptorSet\(g\.cmdbuf, dkMemBlockGetGpuAddr\(g\.descriptors\) \+ g\.set_at, 8\)",
     "the stack's 8-image set (slots 0-7)"),
]

SSBO_RE = re.compile(r"layout\s*\(\s*binding\s*=\s*(\d+)\s*,\s*std430\s*\)\s*readonly\s*buffer\s+(\w+)")
UBO_RE = re.compile(r"layout\s*\(\s*binding\s*=\s*(\d+)\s*,\s*std140\s*\)\s*uniform\s+(\w+)")
IMAGE_RE = re.compile(r"layout\s*\(\s*binding\s*=\s*(\d+)\s*,\s*rgba8\s*\)\s*uniform\s+(?:readonly\s+|writeonly\s+)?image2D\s+(\w+)")


def audit_shader(path, name, stage):
    declared = {}
    with open(path, "r", encoding="utf-8") as f:
        src = f.read()
    for regex, kind in ((SSBO_RE, "ssbo"), (UBO_RE, "ubo"), (IMAGE_RE, "image")):
        for m in regex.finditer(src):
            declared[(kind, int(m.group(1)))] = m.group(2)
    expected = CONTRACT[name]
    problems = []
    for key, what in expected.items():
        kstage, kkind, kbind = key
        if kstage != stage:
            continue
        if (kkind, kbind) not in declared:
            problems.append("%s: the contract expects a %s at binding %d (%s) -- not declared"
                            % (name, kkind, kbind, what))
    for (kind, bind), var in declared.items():
        if (stage, kind, bind) not in expected:
            problems.append("%s: declares %s '%s' at binding %d -- not in the contract (either a "
                            "new bind the emitter must match, or the contract is stale)"
                            % (name, kind, var, bind))
    return problems


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--shaders", default=SHADERS)
    ap.add_argument("--emitter", default=EMITTER)
    args = ap.parse_args()

    problems = []
    stages = 0
    for name in CONTRACT:
        path = os.path.join(args.shaders, name)
        stage = name.split(".")[-2]
        stage = {"vert": "vert", "frag": "frag", "comp": "comp"}[stage]
        stages += 1
        if not os.path.exists(path):
            problems.append("%s: missing" % name)
            continue
        problems += audit_shader(path, name, stage)

    with open(args.emitter, "r", encoding="utf-8") as f:
        emitter = f.read()
    for pattern, what in CALL_SITES:
        if not re.search(pattern, emitter):
            problems.append("gl2d_switch.c: the bind call for %s is GONE (pattern %r) -- the "
                            "contract is stale; update CONTRACT or restore the call" % (what, pattern))

    if problems:
        print("bindings-check: FAIL, %d problems" % len(problems))
        for p in problems:
            print("  " + p)
        print("  A declared binding with no matching emitter bind reads whatever sits in that\n"
              "  slot -- garbage or an MMU fault on hardware. Fix the emitter or the contract;\n"
              "  never assume the two files agree.")
        return 1
    print("bindings-check: PASS, %d shader stages audited, every declared binding has its "
          "emitter call" % stages)
    return 0


if __name__ == "__main__":
    sys.exit(main())
