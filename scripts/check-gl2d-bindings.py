#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""The gl2d binding audit: every shader's declared layout(binding = N) against what the emitter
actually binds at its call sites, checked at BUILD time. Also the pic_piece_lean family
(onescreen_piece.comp.glsl against onescreen_deko3d.c): its declared bindings and names, the
Params block's std140 words against the host struct's KHDAYS_PARAM_WORD pins, the fixed pool's
params-copy offsets, and the piece dispatch's wiring -- the surfaces where a change draws
NOTHING on hardware and no compiler complains (see REPORT-piecefix.md).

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
    # RASTER2DPROBE (STUDY-2D-RASTER's step 1): the slim tile shader's micro-benchmark pair,
    # bound by raster2d_probe.c (its own emitter: PROBE_CALL_SITES below pins what it binds).
    "raster2d_probe.vert.glsl": {
        ("vert", "ubo", 0): "the constants page (BindUniformBuffer Vertex 0, raster2d_probe.c)",
    },
    "raster2d_probe.frag.glsl": {
        ("frag", "ssbo", 0): "the synthetic tile sheet (BindStorageBuffer Fragment 0)",
        ("frag", "ssbo", 1): "the synthetic palette (BindStorageBuffer Fragment 1)",
    },
    # RASTER2D (settings.ini raster2d): the single-target 2D raster's compute pass, bound by raster2d_deko3d.c
    # (R2D_CALL_SITES below pins what it binds). Slot 0 is the compose's whole fixed block.
    "raster2d.comp.glsl": {
        ("comp", "ssbo", 0): "the compose's whole fixed block, ONE binding (bufs[0]; the areas are word offsets in the page)",
        ("comp", "ssbo", 1): "the HD buffer, the elements' images (bufs[1], khdays_hd_nx_buffer)",
        ("comp", "ssbo", 2): "the records then their cell lists (raster2d's heap slice, bufs[2])",
        ("comp", "ubo", 0): "the params page (BindUniformBuffers Compute 0, 0x100 aligned)",
        ("comp", "image", 0): "the engine's picture, rgba8: the compose's image handle 1 + e (BindImages Compute 0)",
    },
    # its STEP 9 shader (raster2d_gather): the same bindings, chosen by the page's bit 26
    "raster2d_gather.comp.glsl": {
        ("comp", "ssbo", 0): "the compose's whole fixed block, ONE binding (bufs[0]; the areas are word offsets in the page)",
        ("comp", "ssbo", 1): "the HD buffer, the elements' images (bufs[1], khdays_hd_nx_buffer)",
        ("comp", "ssbo", 2): "the records then their cell lists (raster2d's heap slice, bufs[2])",
        ("comp", "ubo", 0): "the params page (BindUniformBuffers Compute 0, 0x100 aligned)",
        ("comp", "image", 0): "the engine's picture, rgba8: the compose's image handle 1 + e (BindImages Compute 0)",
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


# ---- the pic_piece_lean family: onescreen_piece.comp.glsl against onescreen_deko3d.c ----
# Why: this shader's bindings, its Params block and its list offsets sit in two files with no
# compiler-checked link either; when they disagree the piece pass draws nothing (the tiles it
# owns stay the flat ground) and only a hardware run would see it. The contract below is the
# audited 15 Dec session's wiring (REPORT-piecefix.md): change either side, this check fails.
HOST = os.path.join(ROOT, "port", "host", "switch", "onescreen_deko3d.c")
HOST_HEADER = os.path.join(ROOT, "port", "host", "switch", "onescreen_deko3d.h")
PIECE_SHADER = "onescreen_piece.comp.glsl"

# shader -> (kind, binding) -> (the declared name, what the host binds there)
PIECE_CONTRACT = {
    PIECE_SHADER: {
        ("comp", "ssbo", 0): ("shapes", "the lists buffer: shape words, bins, the split list (buffers[0])"),
        ("comp", "ssbo", 2): ("pieces_1", "the pieces' 32-word records (buffers[2], lists_gpu + pieces_at)"),
        ("comp", "ubo", 0): ("Params", "the params copy at AT_PARAMS_PIECE (piece_u, 0x100 words)"),
        ("comp", "image", 0): ("color3d", "describe(0, color3d or the dummy)"),
        ("comp", "image", 1): ("attr3d", "describe(1, attr3d or the dummy)"),
        ("comp", "image", 2): ("upper2d", "describe(2, upper2d)"),
        ("comp", "image", 3): ("lower2d", "describe(3, lower2d)"),
        ("comp", "image", 4): ("out_picture", "describe(4, &nx.picture[slot]) -- the pass's output"),
        ("comp", "image", 5): ("backdrop_image", "describe(5, backdrop or the dummy)"),
        ("comp", "image", 6): ("hud_color3d", "describe(6, the dummy word)"),
        ("comp", "image", 7): ("hud_attr3d", "describe(7, the dummy word)"),
        ("comp", "sampler", 0): ("upper_text", "the upper's text sampler (BindSamplerDescriptorSet, 1)"),
        ("comp", "sampler", 1): ("lower_text", "the lower's text texture -- same sampler set"),
    },
}

# The emitter's call sites the piece contract is built on (onescreen_deko3d.c).
PIECE_CALL_SITES = [
    (r"const DkBufExtents buffers\[5\] = \{\s*shape_bytes[^\n]*\n\s*key_bytes[^\n]*\n\s*piece_bytes[^\n]*\n"
     r"\s*hd\.size[^\n]*\n\s*ov_ext,",
     "the pictures' five storage buffers in shader order (0 shapes, 1 keys, 2 pieces, 3 hd, 4 overlay)"),
    (r"dkCmdBufBindStorageBuffers\(nx\.cmdbuf, DkStage_Compute, 0, buffers, 5\)",
     "the pictures' buffer bind (Compute slots 0-4)"),
    (r"const uint32_t keys_at = ALIGN\(shape_bytes, 0x100u\), pieces_at = ALIGN\(keys_at \+ key_bytes, 0x100u\)",
     "the pieces' placement in the lists buffer (their extent's offset)"),
    (r"memcpy\(lists \+ pieces_at, one->pieces, piece_bytes\)",
     "the pieces' upload (the 32-word records)"),
    (r"const DkBufExtents try_u = \{fixed_gpu \+ AT_PARAMS_OVTRY, 0x100\}",
     "the image tiles' trial dispatch's params extent (its own 0x100 copy at AT_PARAMS_OVTRY)"),
    (r"const DkBufExtents piece_u = \{fixed_gpu \+ AT_PARAMS_PIECE, 0x100\}",
     "the piece dispatch's params extent (its own 0x100 copy at AT_PARAMS_PIECE)"),
    (r"dkCmdBufBindUniformBuffers\(nx\.cmdbuf, DkStage_Compute, 0, &piece_u, 1\)",
     "the piece dispatch's uniform bind"),
    (r"dkCmdBufBindShaders\(nx\.cmdbuf, DkStageFlag_Compute, piece_shaders, 1\)",
     "the piece pass's shader bind"),
    (r"dkCmdBufDispatchCompute\(nx\.cmdbuf, params->scale, params->scale, split_piece\)",
     "the piece dispatch (one workgroup a slice word)"),
    (r"memcpy\(piece_p, to, sizeof\(\*to\)\)",
     "the piece params copy (the real params, then split_lean its own list)"),
    (r"piece_p->split_lean = only_shape_bytes / 4u \+ bin_words \+ split_words_n - split_piece",
     "the piece list's offset (its words are the split list's last)"),
    (r"describe\(4, &nx\.picture\[slot\]\)",
     "the output picture's descriptor (image binding 4)"),
    (r"dkCmdBufBindImageDescriptorSet\(nx\.cmdbuf, fixed_gpu \+ AT_DESCRIPTORS, DESCRIPTORS \+ TEXT_TEXTURES\)",
     "the 8-image + 2-texture descriptor set"),
    (r"dkCmdBufBindSamplerDescriptorSet\(nx\.cmdbuf, fixed_gpu \+ AT_SAMPLERS, 1\)",
     "the text sampler set"),
    (r"nx\.piece_ready = khdays_nx_load_shader\(nx\.code, onescreen_piece_comp_dksh, onescreen_piece_comp_dksh_size",
     "the piece shader's compile and load"),
    (r"onescreen_piece_comp_dksh_size \+ DK_SHADER_CODE_ALIGNMENT",
     "the code block's room for the piece shader"),
]

# GLSL Params field -> the host struct's field (the rest share their name)
PARAM_ALIASES = {"is_animated": "animated", "unused2": "scale2d", "unused7": "text"}

# The fixed pool's regions and their bytes (the enum's own spacing: AT_DUMMY sits 0x200 after
# AT_DESCRIPTORS). A new AT_ name must land here first -- stale contracts fail, like above.
POOL_SIZES = {
    "AT_PARAMS": 0x100, "AT_PARAMS_FLAT": 0x100, "AT_PARAMS_SLIM": 0x100, "AT_QUAD_BASE": 0x100,
    "AT_PARAMS_LI": 0x100, "AT_PARAMS_OVREC": 0x100, "AT_PARAMS_OVREP": 0x100, "AT_PARAMS_PIECE": 0x100, "AT_PARAMS_OVTRY": 0x100,
    "AT_DESCRIPTORS": 0x200, "AT_DUMMY": 0x100, "AT_SAMPLERS": 0x100, "AT_CMD": 0x10000,
}

PIECE_SSBO_RE = re.compile(
    r"layout\s*\(\s*binding\s*=\s*(\d+)\s*,\s*std430\s*\)\s*readonly\s+buffer\s+\w+\s*\{[^}]*\}\s*(\w+)\s*;")
PIECE_UBO_RE = re.compile(
    r"layout\s*\(\s*binding\s*=\s*(\d+)\s*,\s*std140\s*\)\s*uniform\s+\w+\s*\{([^}]*)\}\s*(\w+)\s*;")
PIECE_IMG_RE = re.compile(
    r"layout\s*\(\s*binding\s*=\s*(\d+)\s*,\s*(?:r32ui|rgba8)\s*\)\s*uniform\s+(?:readonly\s+|writeonly\s+)?"
    r"u?image2D\s+(\w+)\s*;")
PIECE_SAMP_RE = re.compile(r"layout\s*\(\s*binding\s*=\s*(\d+)\s*\)\s*uniform\s+sampler2D\s+(\w+)\s*;")
PARAM_FIELD_RE = re.compile(r"^\s*(uint|float|uvec4)\s+(\w+)(?:\s*\[\s*(\d+)\s*\])?\s*;", re.M)
PARAM_WORD_RE = re.compile(r"KHDAYS_PARAM_WORD\((\w+),\s*(\d+)\)")
POOL_ENUM_RE = re.compile(r"[Tt]he fixed pool's pieces, by offset\.\s*\*/\s*enum\s*\{([^}]*)\}", re.S)
POOL_ENTRY_RE = re.compile(r"([A-Z_0-9]+)\s*=\s*([^,\n]+),")


def std140_word_offset(fields):
    """(name, glsl type, array count) -> the cbuffer word each field starts at (std140 rules:
    scalars 4 bytes, uvec4 16; a uvec4 array's stride is 16). None on an unknown type."""
    off = 0
    out = {}
    for kind, name, count in fields:
        if kind in ("uint", "float"):
            align, size = 4, 4
        elif kind == "uvec4":
            align, size = 16, 16
        else:
            return None
        if count is not None:
            size = size * int(count)
        off = (off + align - 1) // align * align
        out[name] = off // 4
        off += size
    return out


def audit_piece_shader(path, name):
    problems = []
    with open(path, "r", encoding="utf-8") as f:
        src = f.read()
    declared = {}
    blocks = []
    for regex, kind in ((PIECE_SSBO_RE, "ssbo"), (PIECE_IMG_RE, "image"), (PIECE_SAMP_RE, "sampler")):
        for m in regex.finditer(src):
            declared[(kind, int(m.group(1)))] = m.group(2)
    for m in PIECE_UBO_RE.finditer(src):
        declared[("ubo", int(m.group(1)))] = m.group(3)
        blocks.append(m.group(2))
    expected = PIECE_CONTRACT[name]
    for key, (want, what) in expected.items():
        kstage, kkind, kbind = key
        if kstage != "comp":
            continue
        if (kkind, kbind) not in declared:
            problems.append("%s: the contract expects %s '%s' at binding %d (%s) -- not declared"
                            % (name, kkind, want, kbind, what))
        elif declared[(kkind, kbind)] != want:
            problems.append("%s: %s at binding %d is '%s' -- the contract says '%s' (%s)"
                            % (name, kkind, kbind, declared[(kkind, kbind)], want, what))
    for (kind, bind), var in declared.items():
        if ("comp", kind, bind) not in expected:
            problems.append("%s: declares %s '%s' at binding %d -- not in the contract (a new bind the host "
                            "must match, or the contract is stale)" % (name, kind, var, bind))
    if len(blocks) == 1:
        problems += audit_params_layout(name, blocks[0])
    return problems


def audit_params_layout(name, block):
    """The Params block's std140 words against onescreen_deko3d.h's KHDAYS_PARAM_WORD pins: a
    field reordered or inserted here silently corrupts every field after it."""
    problems = []
    with open(HOST_HEADER, "r", encoding="utf-8") as f:
        words = {m.group(1): int(m.group(2)) for m in PARAM_WORD_RE.finditer(f.read())}
    if not words:
        return ["%s: %s holds no KHDAYS_PARAM_WORD pins -- the contract is stale" % (name, HOST_HEADER)]
    fields = [(m.group(1), m.group(2), m.group(3)) for m in PARAM_FIELD_RE.finditer(block)]
    offsets = std140_word_offset(fields)
    if offsets is None:
        return ["%s: the Params block holds a type the audit does not know" % name]
    for glsl_name, word in offsets.items():
        host_name = PARAM_ALIASES.get(glsl_name, glsl_name)
        if host_name not in words:
            problems.append("%s: Params.%s is not pinned in onescreen_deko3d.h -- the contract is stale"
                            % (name, glsl_name))
        elif words[host_name] != word:
            problems.append("%s: Params.%s compiles to cbuffer word %d, the host struct says word %d "
                            "(KHDAYS_PARAM_WORD(%s, %d)) -- every field after a drift reads another's value"
                            % (name, glsl_name, word, words[host_name], host_name, words[host_name]))
    return problems


def audit_fixed_pool(name):
    """The fixed pool's regions: the params copies' offsets must not overlap each other or the
    command list (AT_PARAMS_PIECE onto another copy's words is a silent stale-params bug)."""
    problems = []
    with open(HOST, "r", encoding="utf-8") as f:
        src = f.read()
    m = POOL_ENUM_RE.search(src)
    if m is None:
        return ["onescreen_deko3d.c: the fixed pool's enum is gone -- the contract is stale"]
    values = {}
    literals = {"CMD_BYTES": POOL_SIZES["AT_CMD"]}  # the command list's own #define
    for e in POOL_ENTRY_RE.finditer(m.group(1)):
        name_, expr = e.group(1), e.group(2).strip()
        total, ok = 0, True
        for part in expr.split("+"):
            part = part.strip()
            if part.startswith("0x") or part.isdigit():
                total += int(part, 0)
            elif part in values or part in literals:
                total += values.get(part, literals.get(part))
            else:
                ok = False
        if ok:
            values[name_] = total
        else:
            problems.append("onescreen_deko3d.c: %s = %s is not something the audit can evaluate"
                            % (name_, expr))
    for want in POOL_SIZES:
        if want not in values:
            problems.append("onescreen_deko3d.c: %s is gone from the fixed pool's enum -- the contract is "
                            "stale (or the piece dispatch's params copy lost its slot)" % want)
    for got in values:
        if got not in POOL_SIZES and got != "FIXED_BYTES":
            problems.append("onescreen_deko3d.c: %s is new in the fixed pool's enum -- add its bytes to "
                            "POOL_SIZES (stale contracts fail)" % got)
    at_cmd, fixed = values.get("AT_CMD"), values.get("FIXED_BYTES")
    if at_cmd is not None and fixed is not None and at_cmd + POOL_SIZES["AT_CMD"] != fixed:
        problems.append("onescreen_deko3d.c: FIXED_BYTES %d is not AT_CMD %d + the command list's %d bytes"
                        % (fixed, at_cmd, POOL_SIZES["AT_CMD"]))
    regions = [(got, values[got], POOL_SIZES[got]) for got in values if got in POOL_SIZES and got != "FIXED_BYTES"]
    for got, at, size in regions:
        if size == 0x100 and at % 0x100:
            problems.append("onescreen_deko3d.c: %s = 0x%x is not 0x100-aligned (a uniform buffer's base)"
                            % (got, at))
        if fixed is not None and at + size > fixed:
            problems.append("onescreen_deko3d.c: %s = 0x%x..0x%x runs past FIXED_BYTES 0x%x"
                            % (got, at, at + size, fixed))
    regions.sort(key=lambda r: r[1])
    for i in range(len(regions) - 1):
        got, at, size = regions[i]
        nxt, nat, _ = regions[i + 1]
        if at + size > nat:
            problems.append("onescreen_deko3d.c: %s (0x%x..0x%x) overlaps %s (0x%x) -- a params copy would "
                            "read or write another's words" % (got, at, at + size, nxt, nat))
    return problems


# ---- RASTER2DPROBE (STUDY-2D-RASTER's step 1): the slim tile pair against raster2d_probe.c ----
# The probe's own emitter: what it binds where, and the section-5 wiring the draw lives or dies
# by (cull off explicit). Same discipline as the piece family: the two sides have no
# compiler-checked link, and a mismatch draws nothing while timing "0 ns per fragment".
PROBE_HOST = os.path.join(ROOT, "port", "host", "switch", "raster2d_probe.c")
PROBE_CALL_SITES = [
    (r"dkCmdBufBindUniformBuffer\(r2p\.cmdbuf, DkStage_Vertex, 0, r2p\.uni_addr, UNIFORMS\)",
     "the vertex constants page (Vertex slot 0)"),
    (r"dkCmdBufBindStorageBuffer\(r2p\.cmdbuf, DkStage_Fragment, 0, r2p\.sheet_addr, SHEET_BYTES\)",
     "the synthetic tile sheet (Fragment slot 0)"),
    (r"dkCmdBufBindStorageBuffer\(r2p\.cmdbuf, DkStage_Fragment, 1, r2p\.pal_addr, PAL_BYTES\)",
     "the synthetic palette (Fragment slot 1)"),
    (r"dkCmdBufBindVtxBuffer\(r2p\.cmdbuf, 1, r2p\.rec_addr, INSTANCES \* 4u \* 4u\)",
     "the instance records' vertex buffer (divisor 1 -- never gl_InstanceID, the CB1 rule)"),
    (r"raster\.cullMode = DkFace_None",
     "cull explicitly off (STUDY section 5: the winding is unknown, culling eats the draw)"),
    (r"memset\(&depth, 0, sizeof\(depth\)\)",
     "no depth target: the zeroed depth state (the defaults' test would fail everything)"),
]


# ---- RASTER2D: the single-target 2D raster against raster2d_deko3d.c ----
R2D_HOST = os.path.join(ROOT, "port", "host", "switch", "raster2d_deko3d.c")
R2D_CALL_SITES = [
    (r"sh\[0\] = &r2d\.gather;", "the second shader on the same bindings (the marked cells)"),
    (r"dkCmdBufBindShaders\(cmdbuf, DkStageFlag_Compute, sh, 1\)", "the compute shader (no graphics pipeline)"),
    (r"bufs\[0\] = block;", "the whole fixed block (Compute slot 0)"),
    (r"bufs\[1\] = hd_ext;", "the HD buffer (Compute slot 1)"),
    (r"bufs\[2\]\.addr = gpu \+ SLICE_AT\(engine\) \+ UNIFORMS",
     "the records' buffer: the engine's slice (Compute slot 2, the cell lists after the records)"),
    (r"dkCmdBufBindStorageBuffers\(cmdbuf, DkStage_Compute, 0, bufs, 3\)", "the three storage extents (Compute slots 0-2)"),
    (r"dkCmdBufBindUniformBuffers\(cmdbuf, DkStage_Compute, 0, &page_ext, 1\)", "the params page (Compute uniform slot 0)"),
    (r"dkMakeImageHandle\(1u \+ \(uint32_t\)engine\)", "the compose's own handle of engine e's picture (rgba8, UsageLoadStore)"),
    (r"dkCmdBufBindImages\(cmdbuf, DkStage_Compute, 0, &target, 1\)", "the picture as image slot 0"),
    (r"dkCmdBufDispatchCompute\(cmdbuf, 256u / 8u, 192u / 8u, 1\)", "a thread a DS dot: 32 x 24 groups of 8 x 8"),
    (r"dkCmdBufBarrier\(cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image\)", "the picture visible to what reads it next"),
    (r"_Static_assert\(SLICE_AT\(1\) \+ UNIFORMS \+ BIN_AT \+ BIN_BYTES <= SLICE_AT\(2\)",
     "the heap slices: an engine's cell lists stay inside its slice"),
]


def audit_r2d_host():
    problems = []
    with open(R2D_HOST, "r", encoding="utf-8") as f:
        host = f.read()
    for pattern, what in R2D_CALL_SITES:
        if not re.search(pattern, host):
            problems.append("raster2d_deko3d.c: the call for %s is GONE (pattern %r) -- the contract is "
                            "stale; update R2D_CALL_SITES or restore the call" % (what, pattern))
    return problems


def audit_probe_host():
    problems = []
    with open(PROBE_HOST, "r", encoding="utf-8") as f:
        host = f.read()
    for pattern, what in PROBE_CALL_SITES:
        if not re.search(pattern, host):
            problems.append("raster2d_probe.c: the call for %s is GONE (pattern %r) -- the contract is "
                            "stale; update PROBE_CALL_SITES or restore the call" % (what, pattern))
    return problems


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--shaders", default=SHADERS)
    ap.add_argument("--emitter", default=EMITTER)
    ap.add_argument("--host", default=HOST, help="onescreen_deko3d.c, the piece family's emitter")
    ap.add_argument("--host-header", default=HOST_HEADER, help="onescreen_deko3d.h, the params word pins")
    ap.add_argument("--only", nargs="*", default=None,
                    help="audit only these shader names (the family's call sites follow them)")
    args = ap.parse_args()
    globals()["HOST"] = args.host
    globals()["HOST_HEADER"] = args.host_header

    problems = []
    stages = 0
    want = lambda name: args.only is None or name in args.only
    for name in CONTRACT:
        if not want(name):
            continue
        path = os.path.join(args.shaders, name)
        stage = name.split(".")[-2]
        stage = {"vert": "vert", "frag": "frag", "comp": "comp"}[stage]
        stages += 1
        if not os.path.exists(path):
            problems.append("%s: missing" % name)
            continue
        problems += audit_shader(path, name, stage)

    if want(PIECE_SHADER):
        path = os.path.join(args.shaders, PIECE_SHADER)
        stages += 1
        if not os.path.exists(path):
            problems.append("%s: missing" % PIECE_SHADER)
        else:
            problems += audit_piece_shader(path, PIECE_SHADER)
        problems += audit_fixed_pool(PIECE_SHADER)
        with open(args.host, "r", encoding="utf-8") as f:
            host = f.read()
        for pattern, what in PIECE_CALL_SITES:
            if not re.search(pattern, host):
                problems.append("onescreen_deko3d.c: the call for %s is GONE (pattern %r) -- the contract is "
                                "stale; update PIECE_CALL_SITES or restore the call" % (what, pattern))

    if want("raster2d_probe.vert.glsl") or want("raster2d_probe.frag.glsl"):
        problems += audit_probe_host()
    if want("raster2d.comp.glsl") or want("raster2d_gather.comp.glsl"):
        problems += audit_r2d_host()

    if args.only is None or any(n in CONTRACT for n in args.only):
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
