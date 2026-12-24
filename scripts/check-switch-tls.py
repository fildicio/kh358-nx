#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""The Switch build's thread-local codegen check.

scripts/build-switch.sh runs this on the linked ELF inside the devkitA64 image, after the build and
before the NRO is packed.

Why (24 Nov 2026): the build carries -mtp=soft (cmake/toolchains/Switch.cmake), so GCC reads libnx's
thread pointer with __aarch64_read_tp and must address a _Thread_local as TP + offset, in two adds
(:tprel_hi12:, then :tprel_lo12_nc:) -- the shape every libnx object in the ELF has. GCC 15.2 emits
another shape when -fPIC follows -fPIE on the command line: the address becomes 2*TP + offset -- a
register-offset access `[xN, xN]`, an `lsl xN, xT, #1`, an `add xN, xM, xT, #1`. The port was built
that way from its first NRO, and the one-screen composer's khdays_gfx_pixel_cpu (the first of the
port's TLS users to run) took it down at boot: crash report 01795511772, a data abort at
0xadb8fc, `str x4, [x3, x3]`.

What it reads:
  - every call of __aarch64_read_tp in the disassembly, and the instructions that follow each, for
    those shapes;
  - khdays_tls_probe (host/switch/tls_probe.c, one TLS access), for the two adds.

Exit status 0 when the ELF is clean, 1 otherwise, with every offending instruction listed.
KHDAYS_SKIP_TLS_CHECK=1 skips it (for an experiment, never for an NRO that is deployed)."""
import os
import re
import shutil
import subprocess
import sys

WINDOW = 8  # the instructions after a thread-pointer call that are looked at

CALL = re.compile(r"^bl [0-9a-f]+ <__aarch64_read_tp>$")
INS = re.compile(r"^\s*([0-9a-f]+):\s+[0-9a-f]{8}\s+(.*?)(?:\s*//.*)?$")
PAIR_HI = re.compile(r"^add (x\d+), (x\d+), #0x[0-9a-f]+, lsl #12$")
PAIR_LO = re.compile(r"^add (x\d+), (x\d+), #0x[0-9a-f]+$")
MOVED = re.compile(r"^mov (x\d+), (x\d+)$")
DOUBLED = re.compile(r"^lsl (x\d+), (x\d+), #1$")
SUMMED = re.compile(r"^add (x\d+), (x\d+), (x\d+), lsl #1$")
INDEXED = re.compile(r"\[(x\d+), (x\d+)\]")

# The mnemonics whose first operand is written. A store's first operand is read, so none of them is
# here: one of these writing a register that held the thread pointer ends that register's tenure.
WRITES = {
    "mov", "movz", "movk", "movn", "add", "sub", "adds", "subs", "adr", "adrp", "ldr", "ldp", "ldrb",
    "ldrh", "ldrsb", "ldrsh", "ldrsw", "ldur", "ldurb", "ldurh", "orr", "and", "bic", "eor", "eon",
    "csel", "csinc", "csinv", "cset", "csetm", "ubfm", "sbfm", "ubfx", "sbfx", "bfi", "bfxil", "lsl",
    "lsr", "asr", "ror", "mul", "madd", "msub", "smull", "umull", "fmov", "sxtw", "uxtw", "sxtb",
    "sxth", "uxtb", "uxth", "clz", "rbit", "rev", "rev16", "rev32", "abs", "neg", "mvn", "ccmp",
    "ccmn", "fadd", "fsub", "fmul", "fdiv", "fsel", "fcvt", "scvtf", "ucvtf", "fcvtzs", "fcvtzu",
}
FIRST = re.compile(r"^(\w+) ([wx]\d+)\b")


def instructions(text):
    """(address, instruction) for every instruction line of an objdump listing."""
    for line in text:
        m = INS.match(line)
        if m:
            yield int(m.group(1), 16), re.sub(r"\s+", " ", m.group(2)).strip()


def written(instruction):
    """The 64-bit register an instruction writes, when it is one of the plain ones."""
    m = FIRST.match(instruction)
    if m and m.group(1) in WRITES:
        return "x" + m.group(2)[1:]
    return None


def offence(instruction, held):
    """Why an instruction uses the thread pointer as libnx never does, or None."""
    m = INDEXED.search(instruction)
    if m and m.group(1) == m.group(2) and m.group(1) in held:
        return "a store or load at [TP, TP]"
    m = DOUBLED.match(instruction)
    if m and m.group(2) in held:
        return "the thread pointer doubled"
    m = SUMMED.match(instruction)
    if m and m.group(3) in held:
        return "the thread pointer doubled into an address"
    return None


def scan(insns):
    """(the number of thread-pointer calls, [(address, instruction, why)]) over an instruction stream."""
    sites = 0
    bad = []
    held = set()  # the registers holding the thread pointer, or TP + a constant
    left = 0
    for address, instruction in insns:
        if left > 0:
            why = offence(instruction, held)
            if why is not None:
                bad.append((address, instruction, why))
            left -= 1
        if CALL.match(instruction):
            sites += 1
            held = {"x0"}
            left = WINDOW
        elif left > 0:
            m = PAIR_HI.match(instruction)  # TP + the high half: its register still holds TP
            if m and m.group(2) in held:
                held.add(m.group(1))
                continue
            m = MOVED.match(instruction)
            if m:
                if m.group(2) in held:
                    held.add(m.group(1))
                else:
                    held.discard(m.group(1))
                continue
            register = written(instruction)
            if register is not None and register in held and not PAIR_LO.match(instruction):
                held.discard(register)
    return sites, bad


def objdump():
    """devkitA64's objdump: the image's default PATH has only tools/bin, so the tool is looked for
    under $DEVKITPRO first, then on the PATH."""
    prefix = os.environ.get("DEVKITPRO", "/opt/devkitpro")
    for candidate in (os.path.join(prefix, "devkitA64", "bin", "aarch64-none-elf-objdump"),
                      "aarch64-none-elf-objdump"):
        found = shutil.which(candidate)
        if found:
            return found
    sys.exit("tls-check: no aarch64-none-elf-objdump (set DEVKITPRO or the PATH)")


def disassemble(elf, symbol=None):
    command = [objdump(), "-d"]
    if symbol is not None:
        command.append("--disassemble=" + symbol)
    command.append(elf)
    process = subprocess.Popen(command, stdout=subprocess.PIPE, text=True, errors="replace")
    return process.stdout


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    elf = sys.argv[1]
    if os.environ.get("KHDAYS_SKIP_TLS_CHECK") == "1":
        print("tls-check: skipped (KHDAYS_SKIP_TLS_CHECK=1)")
        return 0

    failures = []

    # The probe: the two adds right after its one call.
    probe = list(instructions(disassemble(elf, "khdays_tls_probe")))
    if not probe:
        print("tls-check: FAIL, khdays_tls_probe is not in the ELF (host/switch/tls_probe.c)")
        return 1
    calls = [i for i, (_, text) in enumerate(probe) if CALL.match(text)]
    # Frame setup (mov x29, sp) may be scheduled between the call and the pair: only the adds count.
    after = [i for i in probe[calls[0] + 1:] if i[1].startswith("add ")][:2] if len(calls) == 1 else []
    hi = PAIR_HI.match(after[0][1]) if len(after) > 0 else None
    lo = PAIR_LO.match(after[1][1]) if len(after) > 1 else None
    if hi is None or lo is None or hi.group(1) != lo.group(1) or lo.group(2) != lo.group(1):
        failures.append("khdays_tls_probe is not libnx's local-exec pair (two adds off the thread "
                        "pointer): " + " | ".join(text for _, text in probe))

    # Every call site, the probe's among them.
    sites, bad = scan(instructions(disassemble(elf)))
    failures.extend("khdays+0x%x: %s, %s" % item for item in bad)

    if failures:
        print("tls-check: FAIL, %d thread-pointer call sites read: the thread pointer is not "
              "addressed as TP + offset" % sites)
        for line in failures:
            print("  " + line)
        print("  (port/switch/CMakeLists.txt: no -fPIC after the toolchain's -fPIE)")
        return 1
    print("tls-check: PASS, %d thread-pointer call sites, the probe's pair present" % sites)
    return 0


if __name__ == "__main__":
    sys.exit(main())
