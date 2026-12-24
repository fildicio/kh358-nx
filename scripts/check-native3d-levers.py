#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""native3d-levers-check: the GPU wiring of the hd_3d_once / cutout / slim / early / cache levers, at BUILD time.

Why: three levers (pic_quads, fsr_mask, pic_piece_lean) passed every CPU test and drew NOTHING on hardware
because of GPU-side state or bindings (a default-cull rasterizer, a LESS depth test with no depth target, blend
factors with the blend never enabled, a shader binding the host never bound). The five 3D levers add no draw of
their own -- they pick other shaders/keys for the native 3D's existing draws -- so the contract is: the shared
draw state is the proven one, and every shader variant they select reads only what the host binds for it.

Checked (comments stripped; every rule has a sabotage in tools/tests/native3d_levers_test.sh that must FAIL):
  1 rasterizer   bind_rasterizer: dkRasterizerStateDefaults culls back faces -> cullMode = DkFace_None before the bind
  2 depth        a depth+stencil target bound AND cleared before the first draw; state_for starts from the
                 depth defaults only because of that (the LESS test needs a cleared target)
  3 blend        polygon_targets enables the blend on targets 0..4 (factors alone are dead state) and masks all 6
  4 gates        n3.fast = texels && vram_texels; n3.early needs fast; n3.slim needs texels; n3.slim_ds needs
                 slim && fast; state_for picks the early/HD/DS shaders only under those flags
  5 binds        texture slots 3/4/5 = hd_texels/vram_texels/ds_texels, UBO 0 on both stages, vertex SSBOs 0-4
                 (5 for hd_hw), fragment SSBOs 0-3; the descriptors behind them (HD_TEXELS/VRAM_TEXELS/DS_*)
                 distinct, inside DESCRIPTORS, R32_Uint buffer images over the pool; texture cache invalidated
                 before the draws
  6 shaders      every native3d graphics shader: only the proven binding kinds/slots, one shared type_Params
                 block that matches the host Params struct (std140), early variants carry early_fragment_tests
                 and never write gl_FragDepth, others do not
  7 loading      each *_dksh.h included is loaded, counted in code_bytes, and built by CMake
  8 keys         KEY_* bits distinct, above the KEY()/EFFECT_KEY bits
  9 once/cutout  a skinned polygon once only by hd_3d_once_skin's host-tested gate, a list's by hd_3d_once;
                 RUN_ONCE skips only the second draw; a BC3 picture is never
                 a cut-out (its smaller copies keep averaged alpha)
 10 frame wiring raster3d feeds frame.early/slim/cutout/vram_texels from the lever's own getter

Usage: check-native3d-levers.py [tree-root]
PASS line: 'native3d-levers-check: PASS, ...'; exit 1 naming every broken contract.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def read(root, rel):
    with open(os.path.join(root, rel), "r", encoding="utf-8") as f:
        return f.read()


def ordered(block, *steps):
    at = 0
    for step in steps:
        found = block.find(step, at)
        if found < 0:
            return False
        at = found + len(step)
    return True


def squash(text):
    return re.sub(r"\s+", " ", text)


def func_body(text, signature):
    """The brace-matched body of the function whose header contains `signature`."""
    start = text.find(signature)
    if start < 0:
        return None
    brace = text.find("{", start)
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
    return None


def parse_shader(path):
    with open(path, "r", encoding="utf-8") as f:
        text = f.read()
    info = {"ssbo": {}, "ubo": {}, "sampler": {}, "image": {}, "early": "early_fragment_tests" in text,
            "depth_write": "gl_FragDepth" in text, "params": None}
    for m in re.finditer(r"layout\(binding = (\d+)(?:, (std430|std140|[a-z0-9]+))?\)\s*(?:readonly\s+)?"
                         r"(buffer|uniform)\s+(\w+)", text):
        slot, kind, name = int(m.group(1)), m.group(3), m.group(4)
        if kind == "buffer":
            info["ssbo"][slot] = name
        elif name.startswith("type_"):
            info["ubo"][slot] = name
        elif name.endswith("Buffer") or name.startswith(("sampler", "usampler", "isampler")):
            pass
    for m in re.finditer(r"layout\(binding = (\d+)\)\s*uniform\s+(\w+)\s+(\w+);", text):
        info["sampler"][int(m.group(1))] = (m.group(2), m.group(3))
    for m in re.finditer(r"layout\(binding = (\d+)[^)]*\)\s*(?:readonly |writeonly )*uniform\s+(?:highp )?(image\w+|uimage\w+)", text):
        info["image"][int(m.group(1))] = m.group(2)
    pm = re.search(r"layout\(binding = 0, std140\) uniform type_Params\s*\{(.*?)\}\s*Params;", text, flags=re.S)
    if pm:
        info["params"] = squash(pm.group(1)).strip()
    return info


# the proven reading of each texture slot (hd_texcache's HD_TEXELS is the old proven pair; the other two follow it)
TEXTURE_SLOTS = {"hd_texels": 3, "vram_texels": 4, "ds_texels": 5}
PARAMS_WORDS = ("uint scale; uint width; uint height; uint disp3dcnt; uint swap_params; uint alpha_ref; "
                "uint clear_color; uint clear_depth; uint _smooth; int origin_x; uint fine; uint outputs; "
                "vec4 to_clip; uvec4 toon[4];")


def check(root):
    errors = []
    n3_raw = read(root, "port/host/switch/native3d_deko3d.c")
    n3 = strip_comments(n3_raw)
    rr = strip_comments(read(root, "port/host/switch/raster3d_deko3d.c"))
    sort_h = strip_comments(read(root, "port/host/switch/native3d_sort.h"))
    cmake = read(root, "port/switch/CMakeLists.txt")
    shaders_dir = os.path.join(root, "port/switch/shaders")

    # 1. rasterizer: the default-cull trap
    body = func_body(n3, "static void bind_rasterizer(")
    if body is None or not ordered(body, "dkRasterizerStateDefaults(&raster);", "raster.cullMode = DkFace_None;",
                                   "dkCmdBufBindRasterizerState(cmd, &raster)"):
        errors.append("1 rasterizer: bind_rasterizer must set `raster.cullMode = DkFace_None;` after "
                      "dkRasterizerStateDefaults (the default culls back faces: every lever's draws vanish)")
    rec = func_body(n3, "void khdays_native3d_nx_record(")
    if rec is None:
        return errors + ["native3d_deko3d.c: khdays_native3d_nx_record not found"]
    if not ordered(rec, "bind_rasterizer(cmd, 0);", "dkCmdBufDraw("):
        errors.append("1 rasterizer: record must bind the rasterizer state before its first draw")

    # 2. depth/stencil target bound and cleared before any draw
    if not ordered(rec, "dkCmdBufBindRenderTargets(cmd, views, TARGETS, &n3.depth_view);",
                   "dkCmdBufClearDepthStencil(cmd, true,", "dkCmdBufDraw("):
        errors.append("2 depth: the depth+stencil target must be bound (dkCmdBufBindRenderTargets ..., &n3.depth_view) "
                      "and cleared (dkCmdBufClearDepthStencil) before the first draw: state_for's depth defaults "
                      "(LESS test, stencil on) are only valid against a cleared target")
    if not re.search(r"DkImageFormat_Z24S8", n3) or not re.search(r"DkImageFormat_ZF32_X24S8", n3):
        errors.append("2 depth: the depth image must have a stencil plane (Z24S8 / ZF32_X24S8): the ID rules test it")
    st = func_body(n3, "static void state_for(")
    if st is None or "dkDepthStencilStateDefaults(&s->depth);" not in st or "stencilTestEnable = true" not in st:
        errors.append("2 depth: state_for must start from dkDepthStencilStateDefaults with stencilTestEnable = true")

    # 3. blend enable + write masks
    pt = func_body(n3, "static void polygon_targets(")
    if pt is None or not re.search(r"for \(int i = 0; i <= 4; \+\+i\) \{\s*dkColorStateSetBlendEnable\(&s->color, \(uint32_t\)i, true\);",
                                   pt):
        errors.append("3 blend: polygon_targets must enable the blend on targets 0..4 "
                      "(`for (int i = 0; i <= 4; ++i) dkColorStateSetBlendEnable(&s->color, (uint32_t)i, true);`): "
                      "DkBlendState's factors are dead state until DkColorState.blendEnableMask is set")
    if pt is None or "for (int i = 0; i < TARGETS; ++i)" not in pt or "dkColorWriteStateSetMask(&s->write, 5," not in pt:
        errors.append("3 blend: polygon_targets must set the colour write mask of all six targets (a 0 mask is a silent blank)")
    et = func_body(n3, "static void effect_targets(")
    if et is None or "dkColorStateSetBlendEnable(&s->color, 0, true);" not in et:
        errors.append("3 blend: effect_targets must enable the blend on target 0")
    if "dkColorWriteStateSetMask(&s->write, 0, DkColorMask_RGBA);" not in (et or ""):
        errors.append("3 blend: effect_targets must write RGBA on target 0")
    bs = func_body(n3, "static void bind_state(")
    for call in ("dkCmdBufBindDepthStencilState(cmd, &s->depth);", "dkCmdBufBindBlendStates(cmd, 0, s->blend, TARGETS);",
                 "dkCmdBufBindColorState(cmd, &s->color);", "dkCmdBufBindColorWriteState(cmd, &s->write);",
                 "dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders[s->shaders], 2);"):
        if bs is None or call not in bs:
            errors.append("3 state: bind_state must bind `%s`" % call)

    # 4. lever gates (squashed: the source wraps lines)
    flat = squash(rec)
    gates = [
        ("n3.fast = n3.texels && frame->vram_texels != 0u;", "hd_3d_cache's reads need the replacements' descriptor too"),
        ("n3.early = n3.fast && frame->early != 0u;", "hd_3d_early's shaders read vram_texels (slot 4): early needs fast"),
        ("n3.slim = n3.texels && frame->slim != 0u", "hd_3d_slim's shaders read hd_texels (slot 3): slim needs texels"),
        ("n3.slim_ds = n3.slim && n3.fast && frame->slim_ds != 0u", "the DS slim shaders read vram_texels: slim_ds needs slim && fast"),
    ]
    for text, why in gates:
        if text not in flat:
            errors.append("4 gate: record must contain `%s` (%s)" % (text, why))
    sflat = squash(st or "")
    if "&& n3.early;" not in sflat:
        errors.append("4 gate: state_for's `early` must be gated by n3.early (ps_early_z & co read textures that exist only then)")
    if "&& n3.slim," not in sflat or "&& n3.slim_ds;" not in sflat:
        errors.append("4 gate: state_for's hd/ds must be gated by n3.slim / n3.slim_ds")
    if not re.search(r"early = z && \(rules == STENCIL_SECOND \|\| \(key & KEY_SECOND\) != 0\) && !write && effect == EFFECT_NONE", sflat):
        errors.append("4 gate: the early shaders may run only for a depth-write-off translucent second draw with no effect "
                      "(their early depth/stencil writes would otherwise change the picture)")

    # 5. host binds
    for needle, why in (
            ("dkCmdBufBindUniformBuffers(cmd, DkStage_Vertex, 0, &params, 1);", "Params UBO, vertex"),
            ("dkCmdBufBindUniformBuffers(cmd, DkStage_Fragment, 0, &params, 1);", "Params UBO, fragment"),
            ("dkCmdBufBindStorageBuffers(cmd, DkStage_Vertex, 0, vertex, 5);", "vertex SSBOs 0-4 (hd.vert reads 3 and 4)"),
            ("dkCmdBufBindStorageBuffers(cmd, DkStage_Vertex, 5, &handles, 1);", "hd_hw.vert's handles"),
            ("dkCmdBufBindStorageBuffers(cmd, DkStage_Fragment, 0, buffers, 4);", "fragment SSBOs 0-3"),
            ("dkCmdBufBindTexture(cmd, DkStage_Fragment, 3, dkMakeTextureHandle(frame->hd_texels - 1u, 0));", "hd_texels = slot 3"),
            ("dkCmdBufBindTexture(cmd, DkStage_Fragment, 4, dkMakeTextureHandle(frame->vram_texels - 1u, 0));", "vram_texels = slot 4"),
            ("dkCmdBufBindTexture(cmd, DkStage_Fragment, 5,", "ds_texels = slot 5")):
        if needle not in rec:
            errors.append("5 bind: record must contain `%s` (%s)" % (needle, why))
    if not ordered(rec, "if (n3.texels) {", "frame->hd_texels - 1u", "if (n3.fast) {", "frame->vram_texels - 1u"):
        errors.append("5 bind: slot 3 must be bound under n3.texels and slot 4 under n3.fast")
    defs = {k: int(v) for k, v in re.findall(r"#define (HD_TEXELS|VRAM_TEXELS|DS_TEXELS|DS_RGBA|DESCRIPTORS) (\d+)", rr)}
    need = ("HD_TEXELS", "VRAM_TEXELS", "DS_TEXELS", "DS_RGBA", "DESCRIPTORS")
    if any(k not in defs for k in need):
        errors.append("5 bind: raster3d_deko3d.c must #define HD_TEXELS, VRAM_TEXELS, DS_TEXELS, DS_RGBA and DESCRIPTORS")
    else:
        slots = [defs[k] for k in need[:4]]
        if len(set(slots)) != 4 or max(slots) >= defs["DESCRIPTORS"]:
            errors.append("5 bind: HD_TEXELS/VRAM_TEXELS/DS_TEXELS/DS_RGBA must be distinct and below DESCRIPTORS "
                          "(%s, DESCRIPTORS %d): a shared slot makes two textures one" % (slots, defs["DESCRIPTORS"]))
        if "dkCmdBufBindImageDescriptorSet(nx.cmdbuf, fixed_gpu + AT_DESCRIPTORS, DESCRIPTORS);" not in rr:
            errors.append("5 bind: the descriptor set must be bound with DESCRIPTORS entries")
    if "describe_words(VRAM_TEXELS, nx.fixed, AT_VRAM, VRAM_BYTES / 4u);" not in rr:
        errors.append("5 bind: VRAM_TEXELS must describe the AT_VRAM copy: describe_words(VRAM_TEXELS, nx.fixed, AT_VRAM, VRAM_BYTES / 4u)")
    dw = func_body(rr, "static void describe_words(")
    df = func_body(rr, "static void describe_format(")
    if dw is None or "DkImageFormat_R32_Uint" not in dw or df is None or "DkImageType_Buffer" not in df:
        errors.append("5 bind: describe_words must make R32_Uint buffer images (the shaders' usamplerBuffer)")
    if not ordered(rr, "DkInvalidateFlags_Image", "dkCmdBufBindImageDescriptorSet(nx.cmdbuf, fixed_gpu + AT_DESCRIPTORS, DESCRIPTORS);",
                   "khdays_native3d_nx_record(nx.cmdbuf, &frame,"):
        errors.append("5 bind: the texture cache must be invalidated (DkInvalidateFlags_Image) and the descriptor set bound "
                      "before the native draws are recorded: the CPU rewrites the VRAM copy between pictures")
    at = {k: int(v, 0) for k, v in re.findall(r"#define (CMD_BYTES) (0x[0-9a-fA-F]+|\d+)u?", rr)}
    if "CMD_BYTES" in at and (0x1000 + at["CMD_BYTES"]) % 0x100 != 0:
        errors.append("5 bind: AT_VRAM (AT_CMD + CMD_BYTES) must stay 256-byte aligned for the buffer image")

    # 6. shaders
    graphics = sorted(f for f in os.listdir(shaders_dir)
                      if f.startswith("native3d") and (f.endswith(".frag.glsl") or f.endswith(".vert.glsl")))
    params_seen = {}
    for f in graphics:
        s = parse_shader(os.path.join(shaders_dir, f))
        stage = "vert" if ".vert." in f else "frag"
        if s["image"]:
            errors.append("6 shader: %s declares an image binding %s; the graphics pass binds none" % (f, sorted(s["image"])))
        if set(s["ubo"]) - {0}:
            errors.append("6 shader: %s: a uniform block other than binding 0 (the host binds only Params)" % f)
        top = 3 if stage == "frag" else 5
        bad = [b for b in s["ssbo"] if b > top or (stage == "vert" and b == 5 and "hw" not in f)]
        if bad:
            errors.append("6 shader: %s reads storage buffer binding(s) %s past what the host binds (%s stage: 0-%d)"
                          % (f, bad, stage, top if stage == "frag" else (5 if "hw" in f else 4)))
        for slot, (kind, name) in s["sampler"].items():
            if name == "ds_rgba" and kind == "samplerBuffer" and slot == 5:
                continue  # hd_3d_ds_lean: the same words as RGBA8 (DS_RGBA), bound at slot 5 instead of ds_texels
            if kind != "usamplerBuffer" or TEXTURE_SLOTS.get(name) != slot:
                errors.append("6 shader: %s: `%s %s` at binding %d; the host binds hd_texels=3, vram_texels=4, ds_texels=5 "
                              "as R32_Uint buffer textures" % (f, kind, name, slot))
        if s["params"] is None:
            if s["ubo"] or s["ssbo"] or s["sampler"]:
                errors.append("6 shader: %s binds resources but has no `type_Params` block at binding 0" % f)
        else:
            params_seen[f] = s["params"]
        if "_early" in f:
            if not s["early"]:
                errors.append("6 shader: %s is an early variant but lacks layout(early_fragment_tests)" % f)
            if s["depth_write"]:
                errors.append("6 shader: %s writes gl_FragDepth: that turns the early test off" % f)
        elif s["early"]:
            errors.append("6 shader: %s has early_fragment_tests but is not an _early variant" % f)
    for f, p in params_seen.items():
        if p != PARAMS_WORDS:
            errors.append("6 shader: %s's Params block differs from the host's Params struct (std140: 12 words, "
                          "vec4 at 48, uvec4[4] at 64)" % f)
    hp = re.search(r"typedef struct Params \{(.*?)\} Params;", n3, flags=re.S)
    if hp is None:
        errors.append("6 shader: native3d_deko3d.c lost its Params struct")
    else:
        h = squash(hp.group(1)).strip()
        want = ("uint32_t scale, width, height, disp3dcnt, swap_params, alpha_ref, clear_color, clear_depth, smooth; "
                "int32_t origin_x; uint32_t fine, outputs; float to_clip[4]; uint32_t toon[16];")
        if not h.startswith(want):
            errors.append("6 shader: the host Params struct no longer starts as the shaders' type_Params block "
                          "(12 words, float[4] at 48, uint32_t toon[16] at 64)")

    # 7. loading: include, load, size in code_bytes, CMake
    includes = re.findall(r'#include "(native3d\w*)_dksh\.h"', n3_raw)
    cm = squash(cmake)
    for base in includes:
        if base.endswith("_comp"):
            continue
        stem = base
        if "khdays_nx_load_shader(n3.code, %s_dksh," % stem not in squash(n3):
            errors.append("7 load: %s is included but never loaded into n3.code" % stem)
        if "%s_dksh_size" % stem not in n3.split("DkImageLayoutMaker maker;")[0]:
            errors.append("7 load: %s_dksh_size is missing from open()'s code_bytes (the code block would overflow)" % stem)
        glsl = re.sub(r"_(frag|vert)$", r".\1", stem)
        if not re.search(r"(?<![\w.])%s(?![\w])" % re.escape(glsl), cm):
            errors.append("7 load: %s is not in port/switch/CMakeLists.txt's shader list (no module is built)" % glsl)

    # 8. keys
    keys = {k: int(v) for k, v in re.findall(r"#define (KEY_[A-Z_]+) \(1 << (\d+)\)", sort_h)}
    bits = list(keys.values())
    if len(set(bits)) != len(bits) or any(b < 16 or b > 30 for b in bits):
        errors.append("8 keys: native3d_sort.h's KEY_* bits must be distinct, in 16..30 (KEY() uses 0-11, EFFECT_KEY 12-15): %s" % keys)
    for k in ("KEY_HD", "KEY_SECOND", "KEY_DS"):
        if k not in keys:
            errors.append("8 keys: %s missing" % k)

    # 9. once / cutout
    sq = squash(n3)
    if not re.search(r"if \(list->npolys > KHDAYS_NX_LEVER_POLYS\) \{ if \(skinned\) \{ if \(once_skin_now\) \{ "
                     r"const int part = p->translucent == KHDAYS_G3D_TRANSLUCENT_WHOLE \? 0 : p->translucent; "
                     r"faint = khdays_native3d_faint_skin\(p->translucent\); "
                     r"once = khdays_native3d_once_skin\(alpha == 31u, part, textured, "
                     r"p->replacement >= 0 && opaque_replacement\(p->replacement\)\);", sq):
        errors.append("9 once_skin: a skinned polygon is drawn once only under `npolys > KHDAYS_NX_LEVER_POLYS`, `once_skin_now`, "
                      "and native3d_once.h's gate fed alpha == 31, p->translucent (0 for g3d.h's WHOLE), textured and opaque_replacement "
                      "(the rows are the kernel's: judged by what is known at load)")
    if not re.search(r"\} else if \(khdays_switch_settings\(\)->hd_3d_once\) \{ once = no_translucent_pixels\(list, p, textured, format, mode\);", sq):
        errors.append("9 once: a list's polygon is drawn once only under hd_3d_once and no_translucent_pixels "
                      "(menus, npolys <= KHDAYS_NX_LEVER_POLYS, keep both passes)")
    if "once_skin_now = frame->once_skin != 0u;" not in n3:
        errors.append("9 once_skin: prepare must set once_skin_now from frame->once_skin (raster3d's getter)")
    gate_h = strip_comments(read(root, "port/host/switch/native3d_once.h"))
    # a skinned polygon's opaque draw is left out for one kind alone: every corner's alpha under whole (faint_skin_test.sh)
    if "return kind == 2;" not in gate_h or \
            "#define KHDAYS_G3D_TRANSLUCENT_FAINT 2" not in read(root, "port/gfx/g3d.h") or \
            "return a <= 250u && b <= 250u && c <= 250u ? KHDAYS_G3D_TRANSLUCENT_FAINT" not in squash(read(root, "port/gfx/g3d.h")) or \
            sq.count("RUN_FAINT") != 4 or \
            "once ? i | RUN_ONCE | (whole ? RUN_WHOLE : 0) : faint ? i | RUN_FAINT : i" not in sq or \
            "if (run[k] & RUN_FAINT) { ++khdays_native3d_nx_faint; continue; } if (!add_polygon(list, &list->polys[index], index, PIXELS_OPAQUE," not in sq:
        errors.append("9 faint: flush_run may leave out the opaque draw only of a RUN_FAINT polygon, one whose three corners' "
                      "alpha are all 250 or less of 255 (g3d.h khdays_g3d_translucent_kind)")
    if "#include \"native3d_once.h\"" not in n3 or \
            "return alpha31 != 0 && translucent == 0 && (textured == 0 || replacement_whole != 0);" not in gate_h:
        errors.append("9 once_skin: native3d_once.h's gate must be included and say alpha31 && !translucent && "
                      "(untextured || replacement_whole) (the host test proves it: native3d_once_test.sh)")
    osg = func_body(rr, "static int once_skin_on(void)")
    if osg is None or "khdays_switch_ab_turn()" not in osg or "small_list" not in osg:
        errors.append("9 once_skin: once_skin_on() must be off for a menu's list and flip ab with khdays_switch_ab_turn() (lever_turn bit 0)")
    fr = func_body(n3, "static int flush_run(")
    if fr is None or not ordered(fr, "PIXELS_OPAQUE", "if ((run[k] & RUN_ONCE) || no_second_draws)", "continue;",
                                 "PIXELS_TRANSLUCENT"):
        errors.append("9 once: flush_run must draw every polygon's opaque pass (but RUN_FAINT's, empty), and skip only the translucent one for RUN_ONCE")
    # alpha_kind.h's BC3 answer is only solid or mixed (tools/tests/alpha_kind_test.sh): every BC3 picture must ask it
    if not re.search(r"KHDAYS_REPLACEMENT_BC3\) != 0u \? khdays_alpha_kind_bc3\(r->rgba, w, h\)", n3):
        errors.append("9 cutout: a BC3 picture must never be noted a cut-out (hd_deko3d.c rounds only RGBA8 mips: drawn once, "
                      "its far in-between alpha would drop out)")
    if "return opaque_known[id] == 1 || (opaque_known[id] == 3 && cutout_now);" not in n3:
        errors.append("9 cutout: opaque_replacement must take a cut-out (3) only when cutout_now")
    hdd = strip_comments(read(root, "port/host/switch/hd_deko3d.c"))
    if "khdays_switch_settings()->hd_3d_cutout" not in hdd or "round_alpha(copies, smaller / 4u);" not in hdd:
        errors.append("9 cutout: hd_deko3d.c must round a cut-out's smaller copies under hd_3d_cutout (round_alpha)")

    # 10. frame wiring
    for needle in ("frame.vram_texels = cache_texels() ? VRAM_TEXELS + 1u : 0u;", "frame.early = early_on() ? 1u : 0u;",
                   "frame.slim = slim_on() ? 1u : 0u;", "frame.slim_ds = slim_ds_on() ? 1u : 0u;",
                   "frame.cutout = cutout_on() ? 1u : 0u;", "frame.once_skin = once_skin_on() ? 1u : 0u;"):
        if needle not in rr:
            errors.append("10 frame: raster3d_deko3d.c must contain `%s`" % needle)
    hflat = squash(rr)
    if "frame.hd_texels = frame.vram_texels != 0u ? HD_TEXELS + 1u" not in hflat:
        errors.append("10 frame: frame.hd_texels must be HD_TEXELS + 1 whenever vram_texels is set (the fast shaders read both)")
    for getter, setting in (("cache_on", "hd_3d_cache"), ("early_on", "hd_3d_early"), ("slim_on", "hd_3d_slim"),
                            ("cutout_on", "hd_3d_cutout"), ("once_skin_on", "hd_3d_once_skin")):
        g = func_body(rr, "static int %s(void)" % getter)
        if g is None or "khdays_switch_settings()->%s;" % setting not in g or "small_list" not in g:
            errors.append("10 frame: %s() must read settings->%s and be off for a menu's list (small_list)" % (getter, setting))
    return errors


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else ROOT
    errors = check(root)
    if errors:
        print("native3d-levers-check: FAIL")
        for e in errors:
            print("  %s" % e)
        return 1
    print("native3d-levers-check: PASS, once/cutout/slim/early/cache: cull off, depth+stencil target bound and cleared, "
          "blend on 0-4, gates, binds, shaders, loads, keys")
    return 0


if __name__ == "__main__":
    sys.exit(main())
