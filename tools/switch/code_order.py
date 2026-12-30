#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Which object files' code goes first in the Switch build, close together (port/switch/code_order.ld).

The game is 24,000 small files linked in the decomp's order: the few hundred that run every frame lie all over
25 MB of code, so the processor's caches and its table of 4 KB pages hold little of them at a time. This writes a
section ordering file for GNU ld (--section-ordering-file). Only the order changes, not one instruction.

  code_order.py <khdays.elf> <its nm -S -n> <its link map> <present.log>... > port/switch/code_order.ld

Which files: the game's object updates the logs' "late:" lines timed (@elf offset ms) and the frame's own steps
(ROOTS), then everything they call, read off the code's direct branches. The logs' offsets belong to the build that
wrote them: --log-nm gives that build's nm when it is another one."""
import argparse, bisect, collections, re, struct, sys
import numpy as np

ROOTS = {  # the frame's own steps: a guess of their share beside the measured ones, in the logs' ms
    'khdays_g3d_command': 30000, 'khdays_models_draw_begin': 30000, 'khdays_models_draw_end': 8000,
    'khdays_models_draw_placed': 8000, 'khdays_models_draw_posed': 8000, 'khdays_g3d_finish': 8000,
    'khdays_gpu2d_describe': 6000, 'khdays_gpu2d_recompose': 6000, 'khdays_gpu2d_finish': 6000,
    'memcpy': 20000, 'memset': 10000, 'dkCmdBufDrawIndexed': 4000, 'dkCmdBufDraw': 4000,
}
# reached by the calls and yet not run in a frame: errors, text for the log, files, start and loading
COLD = re.compile(r'lib(gcc|stdc\+\+|sysbase|av\w*|sw\w*|ass|dav1d|png16|z|bz2|freetype|harfbuzz|fribidi)[.\w]*\.a'
                  r'|printf|_dtoa|strto|locale|fopen|fwrite|fread|fflush|reent|/studio/|_load|load_|/lua|/tests/|third-party/ufbx|third-party/lua'
                  r'|(session_log|alloc_ledger|crash|diag|profile_switch|settings|json|movie|import|ufbx|meshopt|bake|cook|convert|theater|autosave|save)\w*\.(c|cpp)', re.I)
DEEP, KEEP, SMALL, LIMIT = 9, 0.62, 16 * 1024, 1024 * 1024  # calls followed; a call's share
# of its caller; a piece up to SMALL bytes gains the most (the scattered ones): LIMIT bytes of those, then as many of larger ones


def symbols(path):
    at, size, name = [], [], []
    for line in open(path, encoding='utf-8', errors='replace'):
        p = line.split()
        if len(p) == 4 and p[2] in 'tTwW' and int(p[1], 16):
            a = int(p[0], 16)
            if at and at[-1] == a:
                continue
            at.append(a), size.append(int(p[1], 16)), name.append(p[3])
    return at, size, name


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('elf'), ap.add_argument('nm'), ap.add_argument('map'), ap.add_argument('logs', nargs='+')
    ap.add_argument('--log-nm')
    a = ap.parse_args()
    at, size, name = symbols(a.nm)
    index = {n: i for i, n in enumerate(name)}
    find = lambda x: (lambda i: i if i >= 0 and x < at[i] + size[i] else -1)(bisect.bisect_right(at, x) - 1)

    # the code, and every direct branch that leaves its function
    b = open(a.elf, 'rb').read()
    phoff, phsize, phn = struct.unpack_from('<Q', b, 32)[0], *struct.unpack_from('<HH', b, 54)
    for k in range(phn):
        t, fl, off, va, _, fsz = struct.unpack_from('<IIQQQQ', b, phoff + k * phsize)
        if t == 1 and fl & 1:
            code, base = np.frombuffer(b, '<u4', fsz // 4, off), va
            break
    w = np.nonzero(((code & 0xfc000000) == 0x94000000) | ((code & 0xfc000000) == 0x14000000))[0]
    imm = (code[w] & 0x3ffffff).astype(np.int64)
    imm[imm >= 1 << 25] -= 1 << 26
    calls = collections.defaultdict(collections.Counter)
    A, Z = np.array(at), np.array(size)
    src, dst = base + w.astype(np.int64) * 4, base + (w + imm) * 4
    i, j = np.searchsorted(A, src, 'right') - 1, np.searchsorted(A, dst, 'right') - 1
    good = (i >= 0) & (j >= 0) & (i != j) & (src < A[i] + Z[i]) & (dst == A[j])
    for x, y in zip(i[good], j[good]):
        calls[int(x)][int(y)] += 1
    for n, k in index.items():  # a routed function jumps through a table: to the game's own body
        if n.startswith('khdays_impl_') and n[12:] in index:
            calls[index[n[12:]]][k] += 1

    weight = collections.Counter({index[n]: v for n, v in ROOTS.items() if n in index})
    lat, lsize, lname = symbols(a.log_nm) if a.log_nm else (at, size, name)
    lost = 0
    for path in a.logs:
        for m in re.finditer(rb'@([0-9a-f]{5,7}) ([0-9]+\.[0-9])', open(path, 'rb').read()):
            x = int(m[1], 16)
            k = bisect.bisect_right(lat, x) - 1
            if k >= 0 and x < lat[k] + lsize[k] and lname[k] in index:
                weight[index[lname[k]]] += float(m[2])
            else:
                lost += 1
    seeds = weight.most_common()
    score, wave = collections.Counter(weight), dict(weight)
    for _ in range(DEEP):
        nxt = collections.Counter()
        for x, v in wave.items():
            for y in calls.get(x, ()):
                nxt[y] = max(nxt[y], v * KEEP)
        wave = {y: v for y, v in nxt.items() if v > score.get(y, 0) and v > 20}
        for y, v in wave.items():
            score[y] = v
    # a helper of many hot functions is hotter than any of them says
    callers = collections.Counter(y for x in score for y in calls.get(x, ()))

    # each function's object file, from the map's .text pieces
    pieces, wait = [], None
    for line in open(a.map, encoding='utf-8', errors='replace'):
        m = re.match(r' (\.text\S*)(?:\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*))?$', line.rstrip('\n'))
        if m and m[2] is None:
            wait = m[1]
            continue
        if wait and not m:
            m2 = re.match(r'\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$', line.rstrip('\n'))
            if m2 and int(m2[2], 16):
                pieces.append((int(m2[1], 16), int(m2[2], 16), wait, m2[3]))
        elif m and int(m[3], 16):
            pieces.append((int(m[2], 16), int(m[3], 16), m[1], m[4]))
        wait = None
    pieces.sort()
    starts = [p[0] for p in pieces]
    best, bytes_of = collections.Counter(), {}
    for x, v in score.items():
        k = bisect.bisect_right(starts, at[x]) - 1
        if k < 0 or at[x] >= pieces[k][0] + pieces[k][1]:
            continue
        s, n, sec, f = pieces[k]
        if sec.startswith(('.text.unlikely', '.text.startup', '.text.exit')) or COLD.search(f) or 'basic_string' in sec:
            continue
        v *= 1 + min(callers[x], 20) / 20
        best[(f, sec)] = max(best[(f, sec)], v)
        bytes_of[(f, sec)] = n
    out, total, left = [], 0, 0
    ranked = best.most_common()
    room = {True: LIMIT, False: LIMIT}
    for (f, sec), v in [r for r in ranked if bytes_of[r[0]] <= SMALL] + [r for r in ranked if bytes_of[r[0]] > SMALL]:
        n = bytes_of[(f, sec)]
        if n > room[n <= SMALL]:
            left += 1
            continue
        room[n <= SMALL] -= n
        total += n
        m = re.match(r'(.*/)?([^/()]+)\(([^()]+)\)$', f)
        pat = f'*{m[2]}:{m[3]}' if m else '*/' + re.sub(r'^.*/(gen-nx/rewritten|port|third-party|_deps|assets|studio)/', r'\1/', f)
        out.append(f' {pat}({sec})\n')
    print('/* Made by tools/switch/code_order.py: the code of a frame, close together. Only an order; ld skips a name it does not find. */')
    print('.text :\n{\n KEEP (*(.crt0))\n' + ''.join(out) + '}')
    print(f'{len(seeds)} seeds, {lost} log offsets without a name, {len(score)} functions in {len(best)} pieces; '
          f'first: {len(out)} pieces, {total / 1024:.0f} KB; too large or late: {left}', file=sys.stderr)
    big = sorted(((bytes_of[k], v, k[0][-60:]) for k, v in best.items()), reverse=True)[:16]
    for n, v, f in big:
        print(f'  {n:8d} bytes {v:8.0f} {f}', file=sys.stderr)
    for x, v in seeds[:14]:
        print(f'  {v:8.0f} {name[x]}', file=sys.stderr)


main()
