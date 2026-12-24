#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Parse run logs: rank CPU phases per frame from 'phases:'/'phases+:' window reports."""
import re, sys, collections

ITEM = re.compile(r'([A-Za-z0-9][A-Za-z0-9 +]*?)\s+([0-9.]+) ms \((\d+), ([0-9.]+) ms each\)')
FRAME = re.compile(r'window: (\d+) frames composed, ([0-9.]+) ms each')
COLLECT = re.compile(r'(hud|text|pause) ([0-9.]+) ms')
STALL = re.compile(r'game: (\d+) ms without a wait, scene (\d+)')

def flush(cur):
    for name, ms, cnt, each in ITEM.findall(cur['buf']):
        name = name.strip().lstrip('),[ ').strip()
        p = cur['phases'].setdefault(name, [0.0, 0])
        p[0] += float(ms); p[1] += int(cnt)
    cur['buf'] = ''

def parse(path):
    windows, stalls, stall_ms, cpu_lines = [], collections.Counter(), collections.Counter(), []
    cur = None
    with open(path) as f:
        for line in f:
            line = line.rstrip('\n')
            if line.startswith('phases:') or line.startswith('phases+:'):
                if line.startswith('phases:'):
                    if cur is not None:
                        flush(cur)
                    cur = {'phases': {}, 'collect': {}, 'frames': None, 'buf': ''}
                    windows.append(cur)
                    cur['buf'] += line[7:]       # "phases:" + chunk 0 of the message
                else:
                    cur['buf'] += line[9:]       # "phases+: " + exact continuation (join repairs mid-item wraps)
            elif line.startswith('collect:'):
                if cur is not None:
                    flush(cur)
                    for k, v in COLLECT.findall(line):
                        cur['collect'][k] = cur['collect'].get(k, 0.0) + float(v)
            elif line.startswith('window:') and cur is not None and cur['frames'] is None:
                m = FRAME.search(line)
                if m:
                    flush(cur)
                    cur['frames'] = int(m.group(1))
            elif ' without a wait' in line:
                m = STALL.search(line)
                if m:
                    stall_ms[m.group(2)] += int(m.group(1))
                    stalls[m.group(2)] += 1
            elif line.startswith('cpu: busy'):
                cpu_lines.append(line)
    if cur is not None:
        flush(cur)
    return windows, stalls, stall_ms, cpu_lines

for path in sys.argv[1:]:
    windows, stalls, stall_ms, cpu_lines = parse(path)
    tot_frames = sum(w['frames'] or 0 for w in windows)
    nframes = [w['frames'] for w in windows if w['frames'] is not None]
    agg = collections.defaultdict(lambda: [0.0, 0])
    col = collections.defaultdict(float)
    for w in windows:
        for k, (ms, cnt) in w['phases'].items():
            agg[k][0] += ms; agg[k][1] += cnt
        for k, ms in w['collect'].items():
            col[k] += ms
    total = sum(v[0] for v in agg.values())
    print(f'== {path}: {len(windows)} phase reports, {tot_frames} frames composed '
          f'({len(nframes)} reports have a frame count), phase total {total:.0f} ms')
    print(f'{"phase":22} {"total ms":>10} {"count":>8} {"ms/each":>8} {"ms/frame":>9} {"share":>7}')
    for k, (ms, cnt) in sorted(agg.items(), key=lambda kv: -kv[1][0]):
        print(f'{k:22} {ms:10.1f} {cnt:8d} {ms/max(cnt,1):8.3f} {ms/max(tot_frames,1):9.3f} {100*ms/max(total,1):6.1f}%')
    if col:
        print('collect:', ', '.join(f'{k} {v:.0f} ms ({v/max(tot_frames,1):.3f} ms/frame)'
                                    for k, v in sorted(col.items(), key=lambda kv: -kv[1])))
    print('stalls:', ', '.join(f'scene {s}: {stalls[s]}x, {stall_ms[s]} ms total, avg {stall_ms[s]//max(stalls[s],1)} ms'
                               for s in sorted(stalls)))
    print(f'cpu: busy lines: {len(cpu_lines)}')
    for l in cpu_lines[:1] + cpu_lines[-2:]:
        print('   ', l[:180])
    print()
