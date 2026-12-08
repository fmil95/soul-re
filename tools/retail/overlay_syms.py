#!/usr/bin/env python3
"""Translate the prototype overlay import lists (config/syms/undefined_{syms,funcs}_auto.<ov>.txt)
into retail addresses, taken from the retail EXE link map (build it first with `make VERSION=RETAIL`).

  tools/retail/overlay_syms.py [overlay ...]      (default: every overlay that has an import list)
"""
import re, sys
from pathlib import Path

MAP = Path('build_retail/KAIN2.map')
SRC = Path('config/syms')
DST = Path('config/retail')

addr = {}
for l in MAP.read_text().splitlines():
    m = re.match(r'\s+0x([0-9a-f]{8,16})\s+([A-Za-z_]\w*)\s*$', l)
    if m: addr.setdefault(m[2], int(m[1], 16) & 0xFFFFFFFF)
# names with no symbol in the retail link (e.g. statics) fall back to the retail symbol list
for f in (DST / 'symbol_overrides.txt', DST / 'symbol_addrs.txt'):
    for l in f.read_text().splitlines():
        m = re.match(r'\s*(\w+)\s*=\s*(0x[0-9A-Fa-f]+)', l)
        if m: addr.setdefault(m[1], int(m[2], 16))

ovs = sys.argv[1:] or sorted({p.name.split('.')[1] for p in SRC.glob('undefined_*_auto.*.txt')})
missing = 0
for ov in ovs:
    for kind in ('syms', 'funcs'):
        src = SRC / ('undefined_%s_auto.%s.txt' % (kind, ov))
        if not src.exists(): continue
        out = []
        for l in src.read_text().splitlines():
            m = re.match(r'\s*(\w+)\s*=\s*(0x[0-9A-Fa-f]+);', l)
            if not m or not 0x80010000 <= int(m[2], 16) < 0x80200000:
                out.append(l); continue   # overlay-internal (0x88...) or hardware addresses stay as they are
            if m[1] not in addr:
                print('%s: %s not found in the retail EXE' % (ov, m[1])); missing += 1
                out.append('// MISSING IN RETAIL: ' + l.strip()); continue
            out.append('%s = 0x%08X;' % (m[1], addr[m[1]]))
        # hand-written retail-only link symbols (e.g. out-of-bounds table bases used by asm)
        extra = DST / ('undefined_%s_extra.%s.txt' % (kind, ov))
        if extra.exists(): out += extra.read_text().splitlines()
        (DST / src.name).write_text('\n'.join(out) + '\n')
print('%d overlay(s) written to %s, %d missing name(s)' % (len(ovs), DST, missing))
sys.exit(1 if missing else 0)
