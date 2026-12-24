#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""slow2d_compare: why did slow 2D composes double (6.8% -> 13.8%)?

Parses two hardware logs of the same build family (before/after the HD texture
mod and picture_fast) and lays out, per 300-frame window, the slow 2D composes
(`2d spikes`) next to the HD-side costs of the same stretch of play: HD pictures
uploaded, `picture refills`, the `replacement graphics` footprint, hd_hw_tex
copies and the gpu2d culprits (`partial check`, `gpu2d_dirty`).  Windows are
then compared like-for-like across the runs: only workload "shapes" (the normal
composes' engines/elements/quads means) present in BOTH runs are compared, so
different play content cannot masquerade as a regression.

Usage:  python3 tools/analysis/slow2d_compare.py before.log after.log [--all]
Output: one row per window per run, then the like-for-like table and verdict
inputs.  Everything is parsed with plain regexes over the log lines the port
already prints; nothing here touches the game.
"""

import os
import re
import sys
from collections import defaultdict

# ---------------------------------------------------------------------------
# log line patterns (all anchored to the line's first word where possible)
# ---------------------------------------------------------------------------

RE_SPIKES = re.compile(
    r"^2d spikes: (?P<slow>\d+) slow composes \(over 25 ms\) of (?P<total>\d+), "
    r"worst (?P<worst>[0-9.]+) ms; means slow vs normal: "
    r"ms (?P<ms_s>[0-9.]+)/(?P<ms_n>[0-9.]+), "
    r"engines (?P<eng_s>[0-9.]+)/(?P<eng_n>[0-9.]+), "
    r"A elements (?P<ael_s>[0-9.]+)/(?P<ael_n>[0-9.]+), "
    r"B elements (?P<bel_s>[0-9.]+)/(?P<bel_n>[0-9.]+), "
    r"quads (?P<q_s>[0-9.]+)/(?P<q_n>[0-9.]+), "
    r"bands (?P<b_s>[0-9.]+)/(?P<b_n>[0-9.]+), "
    r"bounded (?P<bound_s>[0-9.]+)/(?P<bound_n>[0-9.]+), "
    r"HD MB uploaded (?P<mb_s>[0-9.]+)/(?P<mb_n>[0-9.]+)"
)

RE_REFILLS = re.compile(
    r"^picture refills: (?P<n>\d+) in 300 frames, (?P<same>\d+) identical"
)

RE_REFILL_TOP = re.compile(
    r"(?P<id>\d+) x(?P<times>\d+) \(same (?P<same>\d+)\) (?P<w>\d+)x(?P<h>\d+) (?P<name>\S+)"
)

RE_REPL = re.compile(
    r"^hd: the GPU's replacement graphics (?P<used>[0-9.]+) MB used of (?P<total>[0-9.]+) MB, "
    r"(?P<pics>\d+) pictures on the card"
)

RE_SPLIT = re.compile(
    r"^hd: the window thread's split \(ms each\): .*HD pictures upload (?P<up_ms>[0-9.]+) "
    r"\((?P<up_mb>[0-9.]+) MB\)"
)

RE_HWT = re.compile(
    r"^hd_hw_tex: (?P<images>\d+) images, (?P<used>[0-9.]+) of (?P<total>[0-9.]+) MB, "
    r"(?P<copies>\d+) copies \((?P<copy_mb>[0-9.]+) MB\) in 300 frames"
)

RE_PARTIAL = re.compile(
    r"^partial check: bounded composes (?P<bounded>\d+), "
    r"refused for an uncovered changed picture (?P<refused>\d+) "
    r"\(unseen (?P<unseen>\d+), tile-named (?P<tile>\d+); quad-covered (?P<covered>\d+) ok\); "
    r"culprits: (?P<culprits>.*)$"
)

RE_CULPRIT = re.compile(r"(?P<eng>[AB])(?P<id>\d+):(?P<w>\d+)x(?P<h>\d+)")

RE_DIRTY = re.compile(
    r"^gpu2d_dirty ab: \w+, (?P<partial>\d+) partial composes "
    r"\((?P<on>\d+) with the lever on, (?P<off>\d+) with it off\), mean rect (?P<rect>\d+)% of screen"
)

RE_DIRTY_REFUSED = re.compile(
    r"^gpu2d_dirty refused: quads present (?P<quads>\d+), bands (?P<bands>\d+), "
    r"rect over 60% (?P<big>\d+), empty rect (?P<empty>\d+), tiles' picture (?P<tiles_pic>\d+), "
    r"held (?P<held>\d+), lever off (?P<lever>\d+), other (?P<other>\d+)"
)

# The `HD MB uploaded` field underflows (compose2d subtracts a delta from the
# resetting counter khdays_hd_nx_filled_bytes(): see SLOW2D_REPORT.md), printing
# values like 2^44 MB.  Anything past a terabyte per window is that garbage.
GARBAGE_MB = 1e6


class Window:
    """One 300-composes `2d spikes` window plus the nearest HD-side reports."""

    def __init__(self, lineno, m):
        self.line = lineno
        self.slow = int(m["slow"])
        self.total = int(m["total"])
        self.worst = float(m["worst"])
        self.ms_s, self.ms_n = float(m["ms_s"]), float(m["ms_n"])
        self.eng_n = float(m["eng_n"])
        self.ael_n = float(m["ael_n"])
        self.bel_n = float(m["bel_n"])
        self.q_n = float(m["q_n"])
        self.b_n = float(m["b_n"])
        self.bound_s = float(m["bound_s"])
        self.mb_s, self.mb_n = float(m["mb_s"]), float(m["mb_n"])
        self.refills = self.refills_same = None
        self.refill_top = []
        self.repl_used = None
        self.up_ms = self.up_mb = None
        self.hwt_copies = self.hwt_mb = None
        self.partial_refused = self.partial_unseen = None
        self.culprits = []
        self.dirty_partial = self.dirty_rect = None
        self.dirty_tiles_pic = self.dirty_other = None

    @property
    def slow_pct(self):
        return 100.0 * self.slow / self.total if self.total else 0.0

    @property
    def mb_s_ok(self):
        """The spike stat's MB can be unsigned-underflow garbage: never trust it."""
        return self.mb_s if self.mb_s < GARBAGE_MB else None

    @property
    def mb_n_ok(self):
        return self.mb_n if self.mb_n < GARBAGE_MB else None

    def shape(self):
        """Like-for-like key: what the NORMAL composes of the window drew."""
        return (round(self.eng_n), round(self.ael_n), round(self.bel_n), round(self.q_n))

    def scene(self):
        """Content marker from the pictures refilled in the window: the battle
        screens constantly refill the model face textures (tex1@face), menus
        refill ui:image:*, rooms refill the *_pl room pictures.  Two windows of
        the same scene class are the closest thing to like-for-like play across
        two runs."""
        names = " ".join(nm for _, _, _, _, nm in self.refill_top)
        if "tex1@face" in names:
            return "battle"
        if "ui:image" in names:
            return "ui"
        if "_pl" in names or "wall" in names:
            return "room"
        return "other"


def parse_log(path):
    """Return the list of Windows for one log, with the HD-side reports attached
    from the nearest report lines (each family prints once per 300 frames, in its
    own block; nearest-by-line-number is the closest join available)."""
    spikes = []
    refills, repl, split, hwt, partial, dirty, dirty_ref = [], [], [], [], [], [], []
    refill_tops = []
    with open(path, "r", errors="replace") as fh:
        for lineno, raw in enumerate(fh, 1):
            line = raw.rstrip("\n")
            if line.startswith("picture refills"):
                refill_tops.append((lineno, RE_REFILL_TOP.findall(line)))
            m = RE_SPIKES.match(line)
            if m:
                # SLOW2D_SABOTAGE=1 (tools/tests/slow2d_compare_test.sh) drops every
                # 10th window: the test must notice the totals no longer match the logs.
                if os.environ.get("SLOW2D_SABOTAGE") == "1" and len(spikes) % 10 == 9:
                    continue
                spikes.append(Window(lineno, m))
                continue
            m = RE_REFILLS.match(line)
            if m:
                refills.append((lineno, int(m["n"]), int(m["same"])))
                continue
            m = RE_REPL.match(line)
            if m:
                repl.append((lineno, float(m["used"]), float(m["total"])))
                continue
            m = RE_SPLIT.match(line)
            if m:
                split.append((lineno, float(m["up_ms"]), float(m["up_mb"])))
                continue
            m = RE_HWT.match(line)
            if m:
                hwt.append((lineno, int(m["copies"]), float(m["copy_mb"])))
                continue
            m = RE_PARTIAL.match(line)
            if m:
                culprits = [(c["eng"], int(c["id"]), int(c["w"]), int(c["h"]))
                            for c in RE_CULPRIT.finditer(m["culprits"])]
                partial.append((lineno, int(m["refused"]), int(m["unseen"]), culprits))
                continue
            m = RE_DIRTY.match(line)
            if m:
                dirty.append((lineno, int(m["partial"]), int(m["rect"])))
                continue
            m = RE_DIRTY_REFUSED.match(line)
            if m:
                dirty_ref.append((lineno, int(m["tiles_pic"]), int(m["other"])))
                continue
    for w in spikes:
        w.refills, w.refills_same, w.refill_top = _nearest_refills(w.line, refills, refill_tops)
        w.repl_used = _nearest(w.line, repl, 1)
        s = _nearest(w.line, split)
        if s:
            w.up_ms, w.up_mb = s[1], s[2]
        h = _nearest(w.line, hwt)
        if h:
            w.hwt_copies, w.hwt_mb = h[1], h[2]
        p = _nearest(w.line, partial)
        if p:
            w.partial_refused, w.partial_unseen, w.culprits = p[1], p[2], p[3]
        d = _nearest(w.line, dirty)
        if d:
            w.dirty_partial, w.dirty_rect = d[1], d[2]
        dr = _nearest(w.line, dirty_ref)
        if dr:
            w.dirty_tiles_pic, w.dirty_other = dr[1], dr[2]
    return spikes


def _nearest(line, rows, value_index=None):
    best, best_dist = None, None
    for row in rows:
        dist = abs(row[0] - line)
        if best_dist is None or dist < best_dist:
            best, best_dist = row, dist
    if best is None or best_dist > 2500:
        return None
    return best if value_index is None else best[value_index]


def _nearest_refills(line, refills, refill_tops):
    row = _nearest(line, refills)
    if row is None:
        return None, None, []
    top = []
    for lineno, hits in refill_tops:
        if abs(lineno - row[0]) <= 2:
            top = [(int(h[0]), int(h[1]), int(h[2]), f"{h[3]}x{h[4]}", h[5].rstrip(";")) for h in hits]
    return row[1], row[2], top


def fmt(v, spec="{:.1f}"):
    return "-" if v is None else spec.format(v)


def print_windows(name, windows, show_all):
    print(f"== {name}: {len(windows)} windows of 300 composes")
    print("  win  line    scene  slow  %  worst  ms slow/nrm  eng  A-el B-el qd  bd-un "
          "hdUp ms/MB  refills(same) replMB hw-cop  parRef  dirtyP/rect%  culprits")
    for i, w in enumerate(windows):
        if not show_all and w.slow == 0 and w.worst < 22.0:
            continue
        culprits = " ".join(f"{e}{i_}:{cw}x{ch}" for e, i_, cw, ch in w.culprits[:4])
        refills = "-" if w.refills is None else f"{w.refills}({w.refills_same})"
        hd_up = "-" if w.up_ms is None else f"{w.up_ms:.1f}/{w.up_mb:.2f}"
        print(f"  {i:>3}  {w.line:>6}  {w.scene():>6} {w.slow:>4} {w.slow_pct:>4.0f} {w.worst:>6.1f} "
              f"{w.ms_s:>6.1f}/{w.ms_n:<5.1f} {w.eng_n:>4.2f} {w.ael_n:>4.1f} {w.bel_n:>4.1f} "
              f"{w.q_n:>3.1f} {w.bound_s:>5.2f} {hd_up:>11} {refills:>12} "
              f"{fmt(w.repl_used):>6} {fmt(w.hwt_copies, '{:.0f}'):>6} "
              f"{fmt(w.partial_refused, '{:.0f}'):>6} "
              f"{fmt(w.dirty_partial, '{:.0f}')}/{fmt(w.dirty_rect, '{:.0f}'):<5} {culprits}")
        if w.refill_top and (show_all or w.slow > 0):
            top = " ".join(f"#{pid} x{t}(same {s}) {wh} {nm.split('/')[-1][:28]}"
                           for pid, t, s, wh, nm in
                           sorted(w.refill_top, key=lambda r: -r[1])[:3])
            print(f"       refills: {top}")
    print("  (hdUp: `HD pictures upload` ms/MB from the window-thread split line; the `2d spikes`'")
    print("   `HD MB uploaded` field is underflow garbage in EVERY window of both logs -- see totals)")


def compare_like_for_like(a_name, b_name, a_windows, b_windows):
    print(f"\n== like-for-like (same scene class in BOTH runs): slow composes")
    by_a, by_b = defaultdict(list), defaultdict(list)
    for w in a_windows:
        by_a[w.scene()].append(w)
    for w in b_windows:
        by_b[w.scene()].append(w)
    shapes = sorted(set(by_a) & set(by_b))
    print("  scene    |  " + f"{a_name:>18} | {b_name:>18}")
    for sh in shapes:
        wa, wb = by_a[sh], by_b[sh]
        na, nb = sum(w.slow for w in wa), sum(w.slow for w in wb)
        ca, cb = sum(w.total for w in wa), sum(w.total for w in wb)
        print(f"  {sh:>8}  |  {na:>6}/{ca:<6} {100.0*na/ca:>5.1f}% | "
              f"{nb:>6}/{cb:<6} {100.0*nb/cb:>5.1f}%")
    print(f"\n  workload shapes (eng,A-el,B-el,quads) in BOTH runs:")
    by_a, by_b = defaultdict(list), defaultdict(list)
    for w in a_windows:
        by_a[w.shape()].append(w)
    for w in b_windows:
        by_b[w.shape()].append(w)
    shapes = sorted(set(by_a) & set(by_b))
    print("  shape (eng,A-el,B-el,quads)  |  " +
          f"{a_name:>18} | {b_name:>18}")
    ta = tb = sa = sb = 0
    for sh in shapes:
        wa, wb = by_a[sh], by_b[sh]
        na, nb = sum(w.slow for w in wa), sum(w.slow for w in wb)
        ca, cb = sum(w.total for w in wa), sum(w.total for w in wb)
        ta += ca
        tb += cb
        sa += na
        sb += nb
        print(f"  {str(sh):>26}  |  {na:>6}/{ca:<6} {100.0*na/ca:>5.1f}% | "
              f"{nb:>6}/{cb:<6} {100.0*nb/cb:>5.1f}%")
    if ta and tb:
        print(f"  {'TOTAL shared shapes':>26}  |  {sa:>6}/{ta:<6} {100.0*sa/ta:>5.1f}% | "
              f"{sb:>6}/{tb:<6} {100.0*sb/tb:>5.1f}%")
    only_a = sum(w.slow for sh in by_a if sh not in by_b for w in by_a[sh])
    only_b = sum(w.slow for sh in by_b if sh not in by_a for w in by_b[sh])
    print(f"  windows of shapes only one run saw: {a_name} {only_a} slow, "
          f"{b_name} {only_b} slow (excluded)")


def totals(name, windows):
    slow = sum(w.slow for w in windows)
    total = sum(w.total for w in windows)
    bad = sum(1 for w in windows if w.mb_s_ok is None or w.mb_n_ok is None)
    refills = sum(w.refills or 0 for w in windows)
    same = sum(w.refills_same or 0 for w in windows)
    copies = sum(w.hwt_copies or 0 for w in windows)
    refused = sum(w.partial_refused or 0 for w in windows)
    up_ms = sum(w.up_ms or 0.0 for w in windows)
    up_mb = sum(w.up_mb or 0.0 for w in windows)
    print(f"\n== totals {name}: slow {slow} of {total} = {100.0*slow/total:.1f}%; "
          f"windows with garbage `HD MB uploaded` {bad}/{len(windows)}; "
          f"refills {refills} ({same} identical/needless, {100.0*same/refills if refills else 0:.0f}%); "
          f"hd_hw_tex copies {copies}; partial-check refused {refused}; "
          f"HD pictures upload {up_ms:.1f} ms, {up_mb:.2f} MB (window splits)")


def main(argv):
    args = [a for a in argv[1:] if not a.startswith("--")]
    show_all = "--all" in argv
    if len(args) != 2:
        print(__doc__)
        return 2
    a_name, b_name = args[0].split("/")[-1], args[1].split("/")[-1]
    a_windows = parse_log(args[0])
    b_windows = parse_log(args[1])
    print_windows(a_name, a_windows, show_all)
    print_windows(b_name, b_windows, show_all)
    totals(a_name, a_windows)
    totals(b_name, b_windows)
    compare_like_for_like(a_name, b_name, a_windows, b_windows)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
