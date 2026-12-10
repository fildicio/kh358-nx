#!/usr/bin/env python3
"""accept_lever_test.py -- the ab-lever trust harness (bug 3, the general yardstick wip-lever's
fix must pass): every settings.ini `= ab` flag whose decision reads the shared turn state
(`lever_turn` in port/host/switch/compose2d_deko3d.c) is checked against three invariants, on
TODAY'S REAL SOURCE -- the file is parsed, nothing is copied into the test:

  L1 turn coverage  -- every settings field whose decision reads a bit of lever_turn must be in
      the advance gate (the condition guarding ++lever_turn). A flag that reads a turn bit but
      never advances the turn can never leave its first state. Today: hd_hw_tex2d and
      gpu2d_pics read lever_turn bits but are missing from the gate -- with only `hd_hw_tex2d =
      ab` (the 12 Dec card) lever_turn never moves, which is exactly the sd-1210-1034.log
      symptom "hd_hw_tex2d = ab never firing" (every gpu2d window logs it off).
  L2 flip           -- driving the turn logic through 40 windows with only one flag set to ab,
      that flag's decision must see both states (0 and 1) -- each ab flag actually turns. The
      frozen flags fail here too.
  L3 log-vs-behavior -- the state each flag's window LOGS is the state it RAN at: (a) the log's
      reported predicate is the same decision the dispatch uses (the 9 Dec quads lesson: the
      line said on while the frames ran off), and (b) the log is written BEFORE ++lever_turn,
      so a window's numbers and its printed mode describe the same turns.

How the source is read (so the fix is free to restructure): the parser finds
  - decision sites: every read of `lever_turn` with its bit index, and the settings field read
    beside it (either inside a `static int ..._on(void)` body or a direct
    `khdays_switch_settings()-><field>` call like khdays_quads2d_active/_pics);
  - the advance gate: every `if` condition enclosing `++lever_turn`, its `settings()-><field>
    == 2` terms;
  - the log: the `log_present("gpu2d: ...")` block and `khdays_hwtex_log(...)` before the
    increment, and the decision names they report.

Run (the host's python3; no game data), from the repository root:
    python3 tools/tests/accept_lever_test.py             # must FAIL today (the detection proof)
    python3 tools/tests/accept_lever_test.py --selftest  # the parser's own soundness: must PASS
    python3 tools/tests/accept_lever_test.py --sabotage  # a mutated source copy: must FAIL
ACCEPTANCE (wip-lever): after the fix, `python3 tools/tests/accept_lever_test.py` must print the
PASS line and exit 0. The exact expected output is in TESTS_REPORT.md.

This file is evidence-driven and text-only; it never executes the game code. Author: Filippo.
"""

import re
import sys

SOURCE = "port/host/switch/compose2d_deko3d.c"
WINDOWS = 40  # enough for a bit-3 flag to turn (it flips every 8 increments)


def fail(line):
    print("FAIL %s" % line)


def decision_sites(src):
    """[(field, bit, predicate_name, position)] for every lever_turn bit read."""
    sites = []
    for m in re.finditer(r"lever_turn\s*(?:>>\s*(\d+)\s*\)?)?\s*&\s*1u?", src):
        bit = int(m.group(1)) if m.group(1) else 0
        window = src[max(0, m.start() - 220):m.start()]
        fields = re.findall(r"khdays_switch_settings\(\)->(\w+)", window)
        if not fields:
            continue  # the static turn variable itself, or a comment
        field = fields[-1]
        # the predicate: the call name around the read, else the enclosing function's name
        call = re.findall(r"(\w+)\s*\(\s*khdays_switch_settings\(\)->" + field, window)
        if call:
            name = call[-1]
        else:
            fn = re.findall(r"static int (\w+)\(void\)\s*\{", src[:m.start()])
            name = fn[-1] if fn else "?"
        sites.append((field, bit, name, m.start()))
    return sites


def enclosing_ifs(src, pos):
    """The text of every `if (...)` condition whose block encloses pos, innermost last."""
    conds = []
    search = pos
    while True:
        start = src.rfind("if (", 0, search)
        if start < 0:
            break
        depth = 0
        close = -1
        for i in range(start + 3, len(src)):
            if src[i] == "(":
                depth += 1
            elif src[i] == ")":
                depth -= 1
                if depth == 0:
                    close = i
                    break
        if close < 0:
            break
        # the condition encloses pos when its block (after the paren) has not closed before pos
        tail = src[close + 1:pos]
        if tail.count("{") > tail.count("}"):
            conds.append(src[start + 3:close + 1])
            search = start
        else:
            search = start
            continue
        if start == 0:
            break
    return conds


def gate_fields(src):
    """The settings fields whose == 2 term guards ++lever_turn."""
    pos = src.find("++lever_turn")
    if pos < 0:
        return set(), pos
    fields = set()
    for cond in enclosing_ifs(src, pos):
        fields |= set(re.findall(r"khdays_switch_settings\(\)->(\w+)\s*==\s*2", cond))
    return fields, pos


def statement(src, start):
    """The statement beginning at `start`, ended at the semicolon its parens balance to (a
    format string can hold semicolons of its own)."""
    depth = 0
    for i in range(start, len(src)):
        if src[i] == "(":
            depth += 1
        elif src[i] == ")":
            depth -= 1
        elif src[i] == ";" and depth <= 0:
            return src[start:i]
    return src[start:]


def log_names(src, gate_pos):
    """The decision names the window's log reports (before ++lever_turn)."""
    logged = set()
    for m in re.finditer(r'log_present\("gpu2d:', src):
        if m.start() >= gate_pos:
            continue
        logged |= set(re.findall(r"(\w+_on)\(\)", statement(src, m.start())))
        logged |= set(re.findall(r"(khdays_quads2d_\w+)\s*\(", statement(src, m.start())))
    for m in re.finditer(r"khdays_hwtex_log\(", src):
        if m.start() < gate_pos:
            logged |= set(re.findall(r"(\w+_on)\(\)", statement(src, m.start())))
    return logged


def simulate(field, bit, gate):
    """40 windows of the turn logic with only `field` = ab: the decision values seen."""
    state, seen = 0, set()
    for _ in range(WINDOWS):
        seen.add((state >> bit) & 1)
        if gate:
            state += 1
    return seen


def check(src, label):
    violations = 0
    sites = decision_sites(src)
    fields = sorted({f for f, _, _, _ in sites})
    gate, gate_pos = gate_fields(src)
    logged = log_names(src, gate_pos)
    print("%s: %d ab decisions (%s), gate covers %s" %
          (label, len(sites), ", ".join("%s@%d" % (f, b) for f, b, _, _ in sites),
           ", ".join(sorted(gate)) or "nothing"))
    if gate_pos < 0:
        fail("L1: no ++lever_turn in the source -- the ab levers cannot turn at all")
        return violations + 1
    # L1: turn coverage
    for f in fields:
        if f not in gate:
            fail("L1 turn coverage: %s reads a lever_turn bit but is not in the advance gate"
                 % f)
            violations += 1
    # L2: flips over several turns (only that flag ab)
    for f, bit, name, _ in sites:
        seen = simulate(f, bit, f in gate)
        if seen != {0, 1}:
            fail("L2 flip: %s (%s) only ever ran %s over %d windows" % (f, name, sorted(seen), WINDOWS))
            violations += 1
    # L3: the state it LOGS is the state it RAN at
    log_pos = src.find('log_present("gpu2d: the GPU\'s own time')
    if log_pos < 0 or log_pos > gate_pos:
        fail("L3 log-vs-behavior: the gpu2d window log is not written before ++lever_turn")
        violations += 1
    for f, bit, name, pos in sites:
        if name not in logged:
            fail("L3 log-vs-behavior: %s's window state is decided by %s but the log never "
                 "reports it (the line cannot say which way it ran)" % (f, name))
            violations += 1
    return violations


def main():
    with open(SOURCE) as fh:
        src = fh.read()
    if "--sabotage" in sys.argv:
        # a mutated copy: the gate loses gpu2d_empty and the increment moves before the window
        # log (the state it logs is the state it did NOT run) -- both must be caught
        src = src.replace("khdays_switch_settings()->gpu2d_empty == 2", "0")
        src = src.replace("++lever_turn;", "(void)0;", 1)
        src = src.replace('log_present("gpu2d: the GPU\'s own time',
                          '++lever_turn;\n            log_present("gpu2d: the GPU\'s own time', 1)
    if "--selftest" in sys.argv:
        # the parser's own soundness: the real source's shape is what the comments say
        sites = decision_sites(src)
        gate, gate_pos = gate_fields(src)
        ok = True
        fields = {f for f, _, _, _ in sites}
        if "hd_hw_tex2d" not in fields or "gpu2d_split" not in fields:
            fail("selftest: the parser missed known decision sites")
            ok = False
        if "hd_2d_fast" not in gate:
            fail("selftest: the parser missed the advance gate")
            ok = False
        if gate_pos < 0 or src.find('log_present("gpu2d: the GPU\'s own time') > gate_pos:
            fail("selftest: the parser mis-ordered the log and the increment")
            ok = False
        print("selftest: %s" % ("PASS (the parser reads today's source as documented)" if ok else "FAIL"))
        return 0 if ok else 1
    violations = check(src, "ab levers (today's source)")
    if violations == 0:
        print("PASS: every ab lever turns and logs the state it ran at (L1 coverage, L2 flip, "
              "L3 log-vs-behavior)")
        return 0
    print("FAIL: the ab levers violate %d invariants (the 12 Dec hd_hw_tex2d never-firing class)"
          % violations)
    return 1


if __name__ == "__main__":
    sys.exit(main())
