#!/usr/bin/env python3
"""Compare struct field lists in include/Game/TYPES.h with the remaster PDB dump (research/sr1.txt),
which was built from the retail code. Prints, per struct, fields that only exist in one of them.
The remaster is a PC port, so additions on its side are hints, not proof; removals are strong hints."""
import re, sys
from pathlib import Path

def types_h(path):
    s = Path(path).read_text()
    out = {}
    for m in re.finditer(r'typedef struct (\w+)\s*\{(.*?)\n\}\s*(\w+);', s, re.S):
        body = re.sub(r'#.*', '', m.group(2))
        body = re.sub(r'//.*', '', body)
        fields = re.findall(r'(\w+)\s*(?:\[[^\]]*\])*\s*;', re.sub(r'\([^;]*\)\s*\(', 'X(', body))
        fields = [f for f in re.findall(r'[\s\*](\(?\*?(\w+)\)?(?:\[[^\]]*\])*)\s*(?:\([^;]*\))?\s*;', body)]
        names = []
        for decl in body.split(';'):
            mm = re.search(r'\(\s*\*\s*(\w+)\s*\)', decl) or re.search(r'(\w+)\s*(?:\[[^\]]*\]\s*)*(?::\s*\d+)?\s*$', decl.strip())
            if mm and decl.strip(): names.append(mm.group(1))
        out[m.group(1).lstrip('_')] = names
        out[m.group(3)] = names
    return out

def pdb(path):
    out, cur = {}, None
    for l in open(path, errors='replace'):
        m = re.match(r'^UserDefinedType: (\S+)\s*$', l)
        if m:
            cur = m.group(1).lstrip('_')
            if cur in out: cur = None
            else: out[cur] = []
            continue
        m = re.match(r'^Data\s*:\s*this\+0x[0-9A-F]+, Member, Type: .*, (\w+)\s*$', l)
        if m and cur is not None: out[cur].append(m.group(1))
        elif cur is not None and not l.startswith(('Data', 'UserDefinedType:  ', 'Function', 'Base')) and l.strip() and not l.startswith(' '):
            pass
    return out

t = types_h('include/Game/TYPES.h')
p = pdb(sys.argv[1] if len(sys.argv) > 1 else 'research/sr1.txt')
names = sys.argv[2:] or sorted(set(t) & set(p))
for n in names:
    if n not in t or n not in p or not p[n]: continue
    only_t = [f for f in t[n] if f not in p[n]]
    only_p = [f for f in p[n] if f not in t[n]]
    if only_t or only_p:
        print('%-28s proto-only: %s' % (n, ' '.join(only_t)))
        if only_p: print('%-28s remaster-only: %s' % ('', ' '.join(only_p)))
