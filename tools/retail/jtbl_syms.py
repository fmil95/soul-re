#!/usr/bin/env python3
"""After splitting retail, define every jump-table target label referenced from data/rodata
(splat keeps `jlabel`s local to their text file) as an absolute linker symbol."""
import re, sys
from pathlib import Path

asm_dir = Path(sys.argv[1] if len(sys.argv) > 1 else 'retail/asm')
out = Path(sys.argv[2] if len(sys.argv) > 2 else 'config/retail/undefined_syms.txt')
labels = set()
for f in (asm_dir / 'data').rglob('*.s'):
    labels.update(re.findall(r'\.word (\.L([0-9A-F]{8}))\b', f.read_text()))
header = [l for l in out.read_text().splitlines() if not l.startswith('.L')] if out.exists() else []
body = ['%s = 0x%s;' % (l, a) for l, a in sorted(labels, key=lambda x: x[1])]
out.write_text('\n'.join([l for l in header if l.strip()] + [''] + body) + '\n')
print('%d jump table labels -> %s' % (len(body), out))
