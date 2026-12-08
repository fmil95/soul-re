#!/usr/bin/env python3
"""Show where a retail overlay's code differs from the prototype one.

  tools/retail/ovdiff.py <ov> [context]

Aligns game/<ov>.bin with retail/<ov>.bin word by word (jal targets, lui/addiu/lw/sw immediates and
0x88xxxxxx pointers are masked, so code that only moved compares equal) and prints the differing
hunks with the prototype function they fall in (from build/<ov>.map). Pairs of proto -> retail
function addresses that the alignment proves are printed at the end, for symbol_addrs.<ov>.txt.
"""
import difflib, re, struct, subprocess, sys, tempfile
from pathlib import Path

ov = sys.argv[1]
args = [x for x in sys.argv[2:] if not x.startswith('--')]
ctx = int(args[0]) if args else 0
BASE = 0x88000000
# compare the retail build of the shared sources when there is one (no struct-offset noise);
# --syms always aligns the prototype binary, since it translates prototype addresses
SRC = 'build_retail' if Path('build_retail/%s.bin' % ov).exists() and '--syms' not in sys.argv else 'game'
MAPF = 'build_retail/%s.map' % ov if SRC == 'build_retail' else 'build/%s.map' % ov
print('# comparing %s/%s.bin with retail/%s.bin' % (SRC, ov, ov))
a = Path('%s/%s.bin' % (SRC, ov)).read_bytes()
b = Path('retail/%s.bin' % ov).read_bytes()
wa = struct.unpack('<%dI' % (len(a) // 4), a[:len(a) // 4 * 4])
wb = struct.unpack('<%dI' % (len(b) // 4), b[:len(b) // 4 * 4])

def norm(w):
    op = w >> 26
    if op == 3 or op == 2: return w & 0xFC000000              # jal/j target
    if (w & 0xFF000000) == 0x88000000: return 0x88000000       # pointer into the overlay
    if op in (0x0F, 0x09, 0x23, 0x2B, 0x21, 0x25, 0x20, 0x24, 0x29, 0x28): return w & 0xFFFF0000
    return w

funcs = []
for l in Path(MAPF).read_text().splitlines():
    m = re.match(r'\s+0x0*(88[0-9a-f]{6})\s+([A-Za-z_]\w*)\s*$', l)
    if m: funcs.append((int(m[1], 16), m[2]))
funcs.sort()
def fname(addr):
    best = '?'
    for x, n in funcs:
        if x <= addr: best = '%s+0x%X' % (n, addr - x)
        else: break
    return best

def dis(words, base):
    with tempfile.NamedTemporaryFile(suffix='.bin') as f:
        f.write(struct.pack('<%dI' % len(words), *words)); f.flush()
        p = subprocess.run(['mipsel-linux-gnu-objdump', '-D', '-b', 'binary', '-m', 'mips:3000', '-EL',
                            '--adjust-vma=0x%X' % base, f.name], capture_output=True)
    return [l.split('\t', 2)[-1].replace('\t', ' ') for l in p.stdout.decode().splitlines() if re.match(r'\s*[0-9a-f]+:\t', l)]

sm = difflib.SequenceMatcher(None, [norm(w) for w in wa], [norm(w) for w in wb], autojunk=False)
pairs = {}
for tag, i1, i2, j1, j2 in sm.get_opcodes():
    if tag == 'equal':
        for k in range(i2 - i1):
            x = BASE + (i1 + k) * 4
            for fx, n in funcs:
                if fx == x: pairs[n] = (x, BASE + (j1 + k) * 4)
        continue
    i1c, j1c = max(0, i1 - ctx), max(0, j1 - ctx)
    print('== %s  proto %08X..%08X (%s)  retail %08X..%08X' % (tag, BASE + i1 * 4, BASE + i2 * 4, fname(BASE + i1 * 4), BASE + j1 * 4, BASE + j2 * 4))
    da, db = dis(wa[i1c:i2 + ctx], BASE + i1c * 4), dis(wb[j1c:j2 + ctx], BASE + j1c * 4)
    for x in difflib.unified_diff(da, db, 'proto', 'retail', n=ctx, lineterm=''):
        if not x.startswith(('---', '+++')): print('   ', x)
print('\n# proto -> retail function addresses')
for n, (x, y) in sorted(pairs.items(), key=lambda t: t[1]):
    print('%-40s 0x%08X -> 0x%08X%s' % (n, x, y, '' if x == y else '  (moved)'))

# --syms: translate config/syms/symbol_addrs.<ov>.txt and the splat subsegment offsets through the
# alignment (addresses inside a changed hunk keep their offset from the hunk start)
if '--syms' in sys.argv:
    ops = sm.get_opcodes()
    # references that the alignment pairs up (jal targets, pointers into the overlay) say exactly
    # where a prototype address went; they win over the positional translation below
    from collections import Counter, defaultdict
    votes = defaultdict(Counter)
    for tag, i1, i2, j1, j2 in ops:
        if tag != 'equal': continue
        for k in range(i2 - i1):
            x, y = wa[i1 + k], wb[j1 + k]
            if x >> 26 == 3 and y >> 26 == 3:
                tx, ty = (x & 0x3FFFFFF) << 2 | 0x80000000, (y & 0x3FFFFFF) << 2 | 0x80000000
                if tx >> 24 == 0x88: votes[tx | 0x08000000][ty | 0x08000000] += 1
            elif (x & 0xFF000000) == BASE and (y & 0xFF000000) == BASE:
                votes[x][y] += 1
    best = {a: c.most_common(1)[0] for a, c in votes.items()}
    # a call site where retail calls a different function pairs two prototype functions with the
    # same retail one: keep the pairing with more evidence, the other falls back to its position
    owner = {}
    for a, (t, n) in best.items():
        if t not in owner or n > best[owner[t]][1]: owner[t] = a
    refs = {a: t for a, (t, n) in best.items() if owner[t] == a}
    def position(addr):
        i = (addr - BASE) // 4
        for tag, i1, i2, j1, j2 in ops:
            if i1 <= i < i2:
                return BASE + (j1 + min(i - i1, max(j2 - j1 - 1, 0))) * 4 + (addr & 3)
        return BASE + len(wb) * 4 if i >= len(wa) else None
    # a paired reference wins, unless its target is where another prototype symbol lands by
    # position (then retail calls a different function at that site)
    sym_addrs = set()
    for f in ('config/syms/symbol_addrs.%s.txt' % ov,):
        sym_addrs |= {int(m[1], 16) for m in re.finditer(r'=\s*0x([0-9A-Fa-f]+);', Path(f).read_text())}
    sym_addrs |= {int(m[1], 16) for m in re.finditer(r'0x0*(88[0-9a-f]{6})\s+func_', Path('build/%s.map' % ov).read_text())}
    taken = {}
    for x in sym_addrs:
        if x >= BASE: taken.setdefault(position(x), set()).add(x)
    def xlate(addr):
        t = refs.get(addr)
        if t is not None and not (taken.get(t, set()) - {addr}): return t
        return position(addr)
    src = Path('config/syms/symbol_addrs.%s.txt' % ov)
    out = []
    for l in src.read_text().splitlines():
        m = re.match(r'(\s*\w+\s*=\s*)0x([0-9A-Fa-f]+)(;.*)$', l)
        if m and int(m[2], 16) >= BASE:
            out.append('%s0x%08X%s' % (m[1], xlate(int(m[2], 16)), m[3]))
        else: out.append(l)
    # functions splat named by address in the prototype (func_XXXXXXXX) keep that name in retail,
    # so INCLUDE_ASM in the shared source still finds them
    known = {m[1] for m in (re.match(r'\s*(\w+)\s*=', l) for l in out) if m}
    for l in Path('build/%s.map' % ov).read_text().splitlines():
        m = re.match(r'\s+0x0*(88[0-9a-f]{6})\s+(func_88[0-9A-F]{6})\s*$', l)
        if m and m[2] not in known:
            known.add(m[2])
            out.append('%-53s = 0x%08X; // type:func (prototype name)' % (m[2], xlate(int(m[1], 16))))
    # hand-written retail-only names (new functions/data) survive regeneration
    extra = Path('config/retail/symbol_addrs.%s.extra.txt' % ov)
    if extra.exists(): out += extra.read_text().splitlines()
    Path('config/retail/symbol_addrs.%s.txt' % ov).write_text('\n'.join(out) + '\n')
    offs = re.findall(r'^\s*- \[0x([0-9A-Fa-f]+),', Path('config/splat/%s.yaml' % ov).read_text(), re.M)
    print('# wrote config/retail/symbol_addrs.%s.txt; subsegment offsets:' % ov,
          ' '.join('0x%X=0x%X' % (int(o, 16), xlate(BASE + int(o, 16)) - BASE) for o in offs if int(o, 16)))
