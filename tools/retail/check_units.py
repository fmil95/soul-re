#!/usr/bin/env python3
"""Report which C units' code is identical between the prototype and retail.

Compares the .text of each prototype C object (build/src/...c.o) with the retail split's
object for the same unit (build_retail/retail/asm/...s.o), ignoring relocated fields
(symbol addresses legitimately differ between the two builds). Code only: .rodata/.data
differences still need a real link to confirm.
"""
import re, subprocess, sys
from pathlib import Path

def text(obj):
    out = subprocess.run(['mips-linux-gnu-objdump', '-dr', '--no-show-raw-insn', '-M', 'no-aliases', '-j', '.text', str(obj)],
                         capture_output=True, text=True).stdout.splitlines()
    ins = []
    for l in out:
        if re.match(r'^\s+[0-9a-f]+: R_MIPS_', l):
            if ins: ins[-1] = re.sub(r'(-?0x[0-9a-f]+|-?\d+)(\(\w+\))?$', r'R\2', ins[-1]); ins[-1] = re.sub(r'^(jal|j)\t.*', r'\1\tR', ins[-1])
            continue
        m = re.match(r'^\s+[0-9a-f]+:\t(.*)$', l)
        if m:
            x = re.sub(r'\s*<.*>$', '', m.group(1))
            x = re.sub(r'^(b\w*\t(?:\w+,)*)[0-9a-f]+$', r'\1T', x)   # branch targets: relative, compare by structure only
            ins.append(x)
    return ins

units = re.findall(r'\[0x[0-9A-Fa-f]+, _c, (Game/[\w/]+)\]', Path('config/splat/SLUS_007.08.yaml').read_text())
same, diff, missing = [], [], []
for u in units:
    p, r = Path('build/src/%s.c.o' % u), Path('build_retail/retail/asm/%s.s.o' % u)
    if not p.exists() or not r.exists(): missing.append(u); continue
    a, b = text(p), text(r)
    (same if a == b else diff).append((u, len(a), len(b)))
print('identical code (%d):' % len(same), ' '.join(u for u, *_ in same))
print('\ndifferent (%d):' % len(diff))
for u, n, m in diff: print('  %-28s proto %5d insns, retail %5d' % (u, n, m))
if missing: print('\nnot comparable (absent in one build): ' + ' '.join(missing))
