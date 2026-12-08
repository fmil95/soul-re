#!/usr/bin/env python3
"""Report which C units' code is identical between the prototype and retail.

Compares the .text of each prototype C object (build/src/...c.o) with the retail split's
object for the same unit (build_retail/retail/asm/...s.o), ignoring relocated fields
(symbol addresses legitimately differ between the two builds). Code only: .rodata/.data
differences still need a real link to confirm.
"""
import re, subprocess, sys
from pathlib import Path

def funcs(obj):
    """name -> normalized instructions, per global function."""
    out = subprocess.run(['mips-linux-gnu-objdump', '-dr', '--no-show-raw-insn', '-M', 'no-aliases', '-j', '.text', str(obj)],
                         capture_output=True, text=True).stdout.splitlines()
    res, cur, glob = {}, None, set()
    for l in subprocess.run(['mips-linux-gnu-nm', str(obj)], capture_output=True, text=True).stdout.splitlines():
        p = l.split()
        if len(p) == 3 and p[1] == 'T': glob.add(p[2])
    for l in out:
        m = re.match(r'^[0-9a-f]+ <(\S+)>:$', l)
        if m and m.group(1) in glob: cur = m.group(1); res[cur] = []; continue
        if cur is None: continue
        if re.match(r'^\s+[0-9a-f]+: R_MIPS_', l):
            if res[cur]: res[cur][-1] = re.sub(r'(-?0x[0-9a-f]+|-?\d+)(\(\w+\))?$', r'R\2', res[cur][-1]); res[cur][-1] = re.sub(r'^(jal|j)\t.*', r'\1\tR', res[cur][-1])
            continue
        m = re.match(r'^\s+[0-9a-f]+:\t(.*)$', l)
        if m:
            x = re.sub(r'\s*<.*>$', '', m.group(1))
            res[cur].append(re.sub(r'^(b\w*\t(?:\w+,)*)[0-9a-f]+$', r'\1T', x))
    return res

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

def main():
    retail = '--retail' in sys.argv   # compile the C with VERSION=RETAIL instead of using the prototype objects
    units = re.findall(r'\[0x[0-9A-Fa-f]+, _c, (Game/[\w/-]+)\]', Path('config/splat/SLUS_007.08.yaml').read_text())
    units = [u.replace('-JLY14', '') for u in units]
    same, diff, missing, failed = [], [], [], []
    if retail:
        objs = ['build_retail/src/%s.c.o' % u for u in units if Path('src/%s.c' % u).exists()]
        subprocess.run(['make', 'VERSION=RETAIL', '-k', '-j12'] + objs, capture_output=True)
    for u in units:
        p = Path(('build_retail/src/%s.c.o' if retail else 'build/src/%s.c.o') % u)
        r = Path('build_retail/retail/asm/%s.s.o' % u)
        if retail and not p.exists() and Path('src/%s.c' % u).exists(): failed.append(u); continue
        if not p.exists() or not r.exists(): missing.append(u); continue
        a, b = text(p), text(r)
        (same if a == b else diff).append((u, len(a), len(b)))
    print('identical code (%d):' % len(same), ' '.join(u for u, *_ in same))
    print('\ndifferent (%d):' % len(diff))
    for u, n, m in diff:
        print('  %-28s ours %5d insns, retail %5d' % (u, n, m))
        if '-v' in sys.argv:
            fa = funcs(Path(('build_retail/src/%s.c.o' if retail else 'build/src/%s.c.o') % u))
            fb = funcs(Path('build_retail/retail/asm/%s.s.o' % u))
            changed = [f for f in fa if f in fb and fa[f] != fb[f]]
            gone = [f for f in fa if f not in fb]
            new = [f for f in fb if f not in fa]
            print('      changed: %s' % ' '.join(changed))
            if gone: print('      prototype only: %s' % ' '.join(gone))
            if new: print('      retail only: %s' % ' '.join(new))
    if failed: print('\ndoes not compile for retail (%d): ' % len(failed) + ' '.join(failed))
    if missing: print('\nnot comparable (absent in one build): ' + ' '.join(missing))


if __name__ == '__main__':
    main()
