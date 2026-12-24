#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Audit the build's .dksh shader modules before the NRO ships (the 2 Dec gl2d campaign's lesson).

deko3d's own dksh.h struct decodes each program's header offline: the stage type, the register
count, and above all the DRIVER CONSTBUF-1 (constbuf1_off/sz) -- the system-values table uam
emits for some lowerings (this compiler picks it for a gl_VertexID-only shader). A cb1 is not a
fault by itself -- native3d.frag carries one and works, on native3d's own queue -- but it is a
mechanism that had never successfully run on the compose's queue, and it killed an entire
campaign silently: every gl2d draw produced no fragments, faultlessly, through four real but
insufficient fixes, because the layer/clear vertices took their corners from gl_VertexID and
uam chose the cb1 lowering. This check turns that whole class of bug into a BUILD failure,
before any hardware run: compile-clean means nothing; decode against the proven pattern.

Usage: check-dksh.py <the dksh directory> [--whitelist name.frag ...]
Exit: 0 with 'dksh-check: PASS, ...' or 1 naming every offender and the fix.
"""
import argparse
import os
import struct
import sys

DKSH_MAGIC = 0x48534B44  # 'DKSH'
HEADER_WORDS = 6  # magic, header_sz, control_sz, code_sz, programs_off, num_programs
PROGRAM_WORDS = 16  # dksh.h's DkshProgramHeader (sizeof == 64)
STAGE_OF_EXT = {"vert": 0, "frag": 1, "geom": 2, "tctrl": 3, "teval": 4, "comp": 5}
STAGE_NAMES = {0: "vertex", 1: "fragment", 2: "geometry", 3: "tess-ctrl", 4: "tess-eval", 5: "compute"}


def parse_module(path):
    """(name, errors, programs) -- errors are structural, programs are the decoded headers."""
    name = os.path.basename(path)
    errors = []
    with open(path, "rb") as f:
        d = f.read()
    if len(d) < HEADER_WORDS * 4:
        return name, ["too small to hold a DKSH header"], []
    magic, header_sz, control_sz, code_sz, programs_off, num_programs = struct.unpack("<6I", d[:24])
    if magic != DKSH_MAGIC:
        return name, ["bad magic 0x%08x (not DKSH)" % magic], []
    if header_sz != 24:
        errors.append("header_sz %d (dksh.h says 24)" % header_sz)
    if control_sz == 0 or control_sz % 256:
        errors.append("control_sz %d (a multiple of 256, dksh.h's own rule)" % control_sz)
    if code_sz == 0 or code_sz % 256:
        errors.append("code_sz %d (a multiple of 256, dksh.h's own rule)" % code_sz)
    if control_sz + code_sz != len(d):
        errors.append("file is %d bytes, its sections say %d" % (len(d), control_sz + code_sz))
    if num_programs == 0:
        errors.append("no programs")
        return name, errors, []
    if programs_off + num_programs * 64 > control_sz:
        errors.append("the program table (%d x 64 at %d) does not fit the control section %d"
                      % (num_programs, programs_off, control_sz))
        return name, errors, []
    programs = []
    for p in range(num_programs):
        w = struct.unpack("<%dI" % PROGRAM_WORDS,
                          d[programs_off + p * 64: programs_off + p * 64 + 64])
        prog = {"type": w[0], "entrypoint": w[1], "gprs": w[2],
                "cb1_off": w[3], "cb1_sz": w[4], "warp_scratch": w[5]}
        if prog["type"] not in STAGE_NAMES:
            errors.append("program %d: unknown type %d" % (p, prog["type"]))
        if not 0 < prog["gprs"] <= 255:
            errors.append("program %d: %d registers" % (p, prog["gprs"]))
        if prog["cb1_sz"]:
            if prog["cb1_off"] + prog["cb1_sz"] > code_sz:
                errors.append("program %d: the driver constbuf (%d+%d) does not fit the code "
                              "section (%d)" % (p, prog["cb1_off"], prog["cb1_sz"], code_sz))
        programs.append(prog)
    return name, errors, programs


def stage_expected(name):
    """foo.vert.dksh -> DkshProgramType_Vertex; None when the name names no stage."""
    parts = name.split(".")
    if len(parts) >= 3 and parts[-1] == "dksh":
        return STAGE_OF_EXT.get(parts[-2])
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dksh_dir")
    ap.add_argument("--whitelist", nargs="*", default=[
        # modules PROVEN on hardware to run with a driver constbuf-1 -- all on the 3D's own
        # queues (native3d's fragment family, each 16 bytes; finish3d.comp, 64). The COMPOSE
        # queue has proven only cb1-free shaders: the quads pass and the computes. A cb1 in
        # anything NEW is the 2 Dec campaign's class of silent death until a hardware run
        # proves otherwise.
        "native3d.frag", "native3d_z.frag", "native3d_early_z.frag",
        "native3d_fast.frag", "native3d_fast_z.frag", "native3d_hd.frag",
        "native3d_hd_early.frag", "native3d_tex.frag", "native3d_tex_z.frag",
        "finish3d.comp",
        # hd_hw_tex: native3d_hd(_early).frag with the texel read by the texture unit -- the same
        # 16-byte cb1 as their proven parents (code otherwise theirs), the same family on the same native3d queue.
        # Not yet run on hardware: hd_hw_tex defaults to off.
        "native3d_hd_hw.frag", "native3d_hd_hw_early.frag",
        # hd_3d_whole: native3d_hd_hw_early.frag with its alpha arithmetic left out
        "native3d_hd_hw_whole_early.frag",
        # native3d_lean: the three above with only the colour and flags outputs
        "native3d_hd_hw_lean.frag", "native3d_hd_hw_lean_early.frag", "native3d_hd_hw_whole_lean_early.frag",
    ], help="modules PROVEN on hardware to run with a driver constbuf-1")
    args = ap.parse_args()

    modules = sorted(f for f in os.listdir(args.dksh_dir) if f.endswith(".dksh"))
    if not modules:
        print("dksh-check: FAIL, no .dksh in %s" % args.dksh_dir)
        return 1

    bad = []
    with_cb1 = []
    for m in modules:
        name, errors, programs = parse_module(os.path.join(args.dksh_dir, m))
        for e in errors:
            bad.append("%s: %s" % (name, e))
        if not errors and len(programs) == 1:
            want = stage_expected(name)
            if want is not None and programs[0]["type"] != want:
                bad.append("%s: names the %s stage but the program is %s"
                           % (name, STAGE_NAMES[want], STAGE_NAMES.get(programs[0]["type"], "?")))
            if programs[0]["cb1_sz"]:
                with_cb1.append((name, programs[0]["cb1_off"], programs[0]["cb1_sz"]))

    unproven = [c for c in with_cb1
                if c[0][:-len(".dksh")] not in args.whitelist and c[0] not in args.whitelist]
    if bad or unproven:
        print("dksh-check: FAIL, %d broken headers, %d unproven driver constbufs"
              % (len(bad), len(unproven)))
        for b in bad:
            print("  broken: %s" % b)
        for name, off, sz in unproven:
            print("  %s carries a driver constbuf-1 (off=%d sz=%d) and is not whitelisted as a "
                  "PROVEN cb1 user" % (name, off, sz))
        print("  the cb1 is the system-values table some uam lowerings need (a gl_VertexID-only\n"
              "  shader gets one) -- a mechanism that produced NO FRAGMENTS, faultlessly, on\n"
              "  the compose's queue for the whole 2 Dec gl2d campaign. Take the value from an\n"
              "  attribute or a uniform instead (gl2d_layer.vert's header is the reference),\n"
              "  or --whitelist the module once a hardware run has PROVEN it.")
        return 1
    print("dksh-check: PASS, %d modules, all headers sane, no unproven driver constbufs "
          "(proven cb1 users: %s)" % (len(modules), ", ".join(args.whitelist) or "none"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
