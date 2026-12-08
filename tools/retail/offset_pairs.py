#!/usr/bin/env python3
"""Collect (prototype offset, retail offset) pairs for memory accesses that differ only in their
immediate between a prototype C unit and the same unit in the retail split. Used to work out
which struct fields moved between the builds."""
import re, subprocess, sys, difflib, collections
from pathlib import Path

def dis(obj):
    out = subprocess.run(['mips-linux-gnu-objdump', '-dr', '--no-show-raw-insn', '-M', 'no-aliases', '-j', '.text', str(obj)],
                         capture_output=True, text=True).stdout.splitlines()
    ins = []
    for l in out:
        if re.match(r'^\s+[0-9a-f]+: R_MIPS_', l):
            if ins: ins[-1] = ins[-1] + ' @R'
            continue
        m = re.match(r'^\s+[0-9a-f]+:\t(.*)$', l)
        if m: ins.append(re.sub(r'\s*<.*>$', '', m.group(1)))
    return ins

MEM = re.compile(r'^(l[bhw]u?|s[bhw]|lwl|lwr|swl|swr|lwc2|swc2)\t(\$?\w+),(-?\d+)\((\w+)\)$')
ADDI = re.compile(r'^(addiu)\t(\w+),(\w+),(-?\d+)$')
def key(x):
    if x.endswith(' @R'): return 'R'
    m = MEM.match(x)
    if m and m.group(4) != 'sp': return '%s %s,?(%s)' % (m.group(1), m.group(2), m.group(4))
    if m: return x
    m = ADDI.match(x)
    if m and m.group(3) not in ('sp', 'gp', 'zero'): return 'addiu %s,%s,?' % (m.group(2), m.group(3))
    return re.sub(r'^(b\w*\t(?:\w+,)*)[0-9a-f]+$', r'\1T', x)
def imm(x):
    m = MEM.match(x) or ADDI.match(x)
    return int(m.group(3) if MEM.match(x) else m.group(4)) if m else None

units = [a for a in sys.argv[1:] if not a.startswith('--')] or re.findall(r'\[0x[0-9A-Fa-f]+, _c, (Game/[\w/]+)\]', Path('config/splat/SLUS_007.08.yaml').read_text())
pairs = collections.Counter()
per_unit = {}
for u in units:
    p, r = Path(('build_retail/src/%s.c.o' if '--retail' in sys.argv else 'build/src/%s.c.o') % u), Path('build_retail/retail/asm/%s.s.o' % u)
    if not p.exists() or not r.exists(): continue
    a, b = dis(p), dis(r)
    ka, kb = [key(x) for x in a], [key(x) for x in b]
    sm = difflib.SequenceMatcher(None, ka, kb, autojunk=False)
    c = collections.Counter()
    for i, j, n in sm.get_matching_blocks():
        for k in range(n):
            x, y = a[i + k], b[j + k]
            if x != y and imm(x) is not None and imm(y) is not None and imm(x) != imm(y):
                c[(imm(x), imm(y))] += 1
    per_unit[u] = c
    pairs.update(c)
for (p, r), n in sorted(pairs.items()):
    print('%5d -> %5d  (%+4d)  x%d  %s' % (p, r, r - p, n, ' '.join(sorted(u.split('/')[-1] for u, c in per_unit.items() if (p, r) in c))[:120]))
