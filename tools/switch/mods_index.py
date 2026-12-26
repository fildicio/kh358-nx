#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Makes the card's kept list of the mods' files (port/runtime/core/mods_index.h) anew, after files were copied to it.

    python3 tools/switch/mods_index.py "/Volumes/SWITCH SD/switch/khdays" OUT.txt

The game trusts the last start's list for some ten minutes: a folder or a file copied since is not seen until then. Only
reads the card; copy OUT.txt over its mods_index.txt. The mods and their order are the old list's: with a mod added, taken
away or renamed, delete mods_index.txt instead (the game then lists the card itself, some 15 s once)."""
import os, sys

VERSION = 'khdays mods index 1'


def lower(s):  # ASCII only, as rom.cpp's
    return ''.join(chr(ord(c) + 32) if 'A' <= c <= 'Z' else c for c in s)


def read(path):
    lines = open(path, encoding='utf-8', newline='').read().split('\n')
    assert lines[0] == VERSION and lines[-1] == '', 'not a list of this version'
    folders, inside = {}, None
    for l in lines[2:-2]:
        if l[0] == '/':
            inside = folders.setdefault(l[1:], set())
        else:
            assert l[0] == '='
            inside.add(l[1:])
    assert lines[-2] == 'end %d %d' % (len(folders), sum(map(len, folders.values()))), 'cut short'
    return lines[1], folders


def main(root, out):
    key, old = read(os.path.join(root, 'mods_index.txt'))
    new = {}
    for mod in key.split('|')[:-1]:
        top = os.path.join(root, mod.split('sdmc:/switch/khdays/')[-1])
        assert os.path.isdir(top), 'no such mod: ' + mod
        base = lower(mod).rstrip('/')
        base = next(k for k in (base, '/' + base) if k in old)  # as the game wrote it
        for d, _, files in os.walk(top):
            rel = os.path.relpath(d, top)
            names = {lower(n) for n in os.listdir(d)}
            new[base if rel == '.' else base + '/' + lower(rel)] = names
    with open(out, 'w', encoding='utf-8', newline='') as f:
        f.write(VERSION + '\n' + key + '\n')
        for folder, names in new.items():
            f.write('/' + folder + '\n' + ''.join('=' + n + '\n' for n in sorted(names)))
        f.write('end %d %d\n' % (len(new), sum(map(len, new.values()))))
    assert read(out) == (key, new)
    gone = [k for k in old if k not in new]
    print('%d folders, %d names; %d folders new, %d gone, %d changed' % (
        len(new), sum(map(len, new.values())), len(new.keys() - old.keys()), len(gone),
        sum(1 for k in new.keys() & old.keys() if new[k] != old[k])))
    for k in sorted(new.keys() - old.keys())[:8]: print('  new', k)
    for k in sorted(gone)[:8]: print('  gone', k)
    for k in sorted(k for k in new.keys() & old.keys() if new[k] != old[k])[:12]:
        print('  changed', k, 'more', sorted(new[k] - old[k])[:4], 'less', sorted(old[k] - new[k])[:4])


if __name__ == '__main__':
    main(*sys.argv[1:3])
