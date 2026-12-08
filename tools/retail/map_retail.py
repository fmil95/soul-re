#!/usr/bin/env python3
"""Map the July 14 prototype EXE layout onto the retail EXE.

Aligns both executables word by word (with relocatable immediates masked out),
then derives retail addresses for every prototype symbol from matching code
(jal targets, $gp-relative and %hi/%lo references, data pointers).

Outputs (into config/retail/ by default):
  symbol_addrs.txt   prototype symbol names at their retail addresses
  offsets.txt        prototype file offset -> retail file offset for each splat subsegment start
  report.txt         anything that could not be mapped automatically
"""
import argparse, bisect, difflib, hashlib, json, re, struct, collections
from pathlib import Path

VRAM = 0x80010000
HDR = 0x800

def load_words(path):
    d = Path(path).read_bytes()
    return list(struct.unpack_from('<%dI' % ((len(d) - HDR) // 4), d, HDR))

def sig(w):
    op = w >> 26
    if op == 0: return w
    if op in (2, 3): return op << 26
    if 0x80010000 <= w < 0x80100000: return 0xDEAD
    return w & 0xFFFF0000

def find_gp(words, entry):
    i = (entry - VRAM) // 4
    for k in range(i, i + 64):
        if words[k] >> 16 == 0x3C1C and words[k + 1] >> 16 == 0x279C:
            hi, lo = words[k] & 0xFFFF, words[k + 1] & 0xFFFF
            return ((hi << 16) + (lo - 0x10000 if lo & 0x8000 else lo)) & 0xFFFFFFFF
    raise SystemExit('gp setup not found')

def bss_start(words, entry):
    i = (entry - VRAM) // 4
    w0, w1 = words[i], words[i + 1]
    assert w0 >> 16 == 0x3C02 and w1 >> 16 == 0x2442, 'unexpected entry code'
    return (((w0 & 0xFFFF) << 16) + s16(w1 & 0xFFFF)) & 0xFFFFFFFF

def s16(x): return x - 0x10000 if x & 0x8000 else x

LOADSTORE_ADDI = {0x08, 0x09, 0x20, 0x21, 0x23, 0x24, 0x25, 0x28, 0x29, 0x2B, 0x32, 0x3A, 0x22, 0x26}

def refs(words, i, n, gp):
    """Yield (index, address) for every address reference in words[i:i+n]."""
    hi = {}
    for k in range(i, i + n):
        w = words[k]; op = w >> 26
        if op == 3:
            yield k, (VRAM & 0xF0000000) | ((w & 0x3FFFFFF) << 2), True
            continue
        if op == 0x0F:
            hi[(w >> 16) & 31] = (w & 0xFFFF) << 16
            continue
        if op in LOADSTORE_ADDI:
            rs = (w >> 21) & 31
            if rs == 28:
                yield k, (gp + s16(w & 0xFFFF)) & 0xFFFFFFFF, True
            elif rs in hi:
                yield k, (hi[rs] + s16(w & 0xFFFF)) & 0xFFFFFFFF, False
        if 0x80010000 <= w < 0x80100000 and op not in (0, 2, 3):
            pass

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--proto', default='game/SLUS_007.08')
    ap.add_argument('--retail', default='retail/SLUS_007.08')
    ap.add_argument('--yaml', default='config/splat/SLUS_007.08.yaml')
    ap.add_argument('--syms', default='config/syms/symbol_addrs.txt')
    ap.add_argument('--out', default='config/retail')
    ap.add_argument('--cache', default='build/retail_align.json')
    a = ap.parse_args()
    out = Path(a.out); out.mkdir(parents=True, exist_ok=True)

    P, R = load_words(a.proto), load_words(a.retail)
    pd, rd = Path(a.proto).read_bytes(), Path(a.retail).read_bytes()
    gp_p = find_gp(P, struct.unpack_from('<I', pd, 0x10)[0])
    gp_r = find_gp(R, struct.unpack_from('<I', rd, 0x10)[0])
    data_end_p = bss_start(P, struct.unpack_from('<I', pd, 0x10)[0])
    data_end_r = bss_start(R, struct.unpack_from('<I', rd, 0x10)[0])

    cache = Path(a.cache)
    key = hashlib.sha1(Path(a.proto).read_bytes() + Path(a.retail).read_bytes()).hexdigest()
    if cache.exists() and json.loads(cache.read_text())['key'] == key:
        blocks = [tuple(b) for b in json.loads(cache.read_text())['blocks']]
    else:
        sm = difflib.SequenceMatcher(None, [sig(w) for w in P], [sig(w) for w in R], autojunk=False)
        blocks = [tuple(b) for b in sm.get_matching_blocks() if b[2] > 0]
        cache.parent.mkdir(parents=True, exist_ok=True)
        cache.write_text(json.dumps({'key': key, 'blocks': blocks}))
    starts = [b[0] for b in blocks]

    def map_word(w):
        i = bisect.bisect_right(starts, w) - 1
        if i >= 0 and w < blocks[i][0] + blocks[i][2]:
            return blocks[i][1] + (w - blocks[i][0]), True
        # in a gap: if the previous block ends here, its end maps exactly
        if i >= 0:
            pa, ra, n = blocks[i]
            return ra + n + (w - pa - n), False
        return w, False

    # address pairs from code / data references inside matching blocks
    pairs = collections.defaultdict(collections.Counter)       # jal / $gp references (reliable)
    dpairs = collections.defaultdict(collections.Counter)      # %hi/%lo pairs and pointer words in data (weaker)
    for pa, ra, n in blocks:
        for (kp, ap_, strong), (kr, ar, _) in zip(refs(P, pa, n, gp_p), refs(R, ra, n, gp_r)):
            if kp - pa == kr - ra:
                (pairs if strong else dpairs)[ap_][ar - ap_] += 1
        for k in range(n):
            wp, wr = P[pa + k], R[ra + k]
            if 0x80010000 <= wp < 0x80100000 and 0x80010000 <= wr < 0x80100000 and sig(wp) == 0xDEAD:
                dpairs[wp][wr - wp] += 1
    paddrs, dpaddrs = sorted(pairs), sorted(dpairs)

    # symbols
    sym_re = re.compile(r'^(\S+)\s*=\s*(0x[0-9A-Fa-f]+);(.*)$')
    syms = []
    for line in Path(a.syms).read_text().splitlines():
        m = sym_re.match(line.strip())
        if m: syms.append((m.group(1), int(m.group(2), 16), m.group(3)))
    order = sorted({s[1] for s in syms})
    text_end = VRAM + (len(R) * 4)
    report, lines = [], []
    for name, addr, rest in syms:
        if not (0x80010000 <= addr < 0x80100000):
            lines.append('%-40s = 0x%08X;%s' % (name, addr, rest)); continue
        nxt = order[bisect.bisect_right(order, addr)] if bisect.bisect_right(order, addr) < len(order) else addr + 4
        delta = None
        foff = (addr - VRAM) // 4
        in_image = addr < data_end_p
        exact_map = False
        def votes(pl, pd):
            c = collections.Counter()
            for pv in pl[bisect.bisect_left(pl, addr):bisect.bisect_left(pl, nxt)]:
                for d, cnt in pd[pv].items(): c[d] += cnt
            return c
        code = votes(paddrs, pairs)
        if in_image:
            r, exact = map_word(foff)
            if exact:
                delta = (r - foff) * 4; exact_map = True
                # code references beat a word alignment that may have matched look-alike code
                if len(code) == 1 and sum(code.values()) >= 2 and code.most_common(1)[0][0] != delta:
                    report.append('%s: alignment %+d overridden by code references %s' % (name, delta, dict(code)))
                    delta = code.most_common(1)[0][0]; exact_map = False
        if delta is None:
            c = code or votes(dpaddrs, dpairs)
            if c:
                delta = c.most_common(1)[0][0]
                if len(c) > 1: report.append('%s: conflicting reference deltas %s' % (name, dict(c)))
            elif in_image:
                r, exact = map_word(foff)
                delta = (r - foff) * 4
                report.append('%s 0x%08X: inside a changed region, guessed 0x%08X from gap edge (left commented out)' % (name, addr, addr + delta))
                lines.append('// GUESSED %-30s = 0x%08X;%s' % (name, addr + delta, rest)); continue
        if delta is None:
            report.append('UNMAPPED %s 0x%08X' % (name, addr))
            lines.append('// UNMAPPED %-30s = 0x%08X;%s' % (name, addr, rest)); continue
        if not exact_map:   # sizes are re-validated below for variables that moved independently
            rest += ' __CHECKSIZE__'
        auto = re.match(r'^(D|func|jtbl|jlabel|L|B|RO|switch)_([0-9A-Fa-f]{8})(.*)$', name)
        if auto:   # address-derived name: rename after the retail address to avoid clashing with splat's own names
            name = '%s_%08X%s' % (auto.group(1), addr + delta, auto.group(3))
        lines.append('%-40s = 0x%08X;%s' % (name, addr + delta, rest))
    # keep a prototype size only if the variable still fits before the next retail symbol
    addrs_r = sorted({int(mm.group(2), 16) for l in lines for mm in [sym_re.match(l)] if mm} | {data_end_r})
    for i, l in enumerate(lines):
        if '__CHECKSIZE__' not in l: continue
        l = l.replace(' __CHECKSIZE__', '')
        mm, sz = sym_re.match(l), re.search(r'size:(0x[0-9A-Fa-f]+|\d+)', l)
        if mm and sz:
            ad = int(mm.group(2), 16)
            k = bisect.bisect_right(addrs_r, ad)
            nxt = addrs_r[k] if k < len(addrs_r) else 0xFFFFFFFF
            if ad < data_end_r <= nxt: nxt = 0xFFFFFFFF if ad >= data_end_r else data_end_r
            if ad + int(sz.group(1), 0) > nxt:
                l = re.sub(r'\s*size:(0x[0-9A-Fa-f]+|\d+)', '', l)
        lines[i] = l
    # hand-resolved symbols (config/retail/symbol_overrides.txt)
    ov = Path(a.out) / 'symbol_overrides.txt'
    if ov.exists():
        force, drop = {}, set()
        for l in ov.read_text().splitlines():
            l = l.split('//')[0].strip()
            if l.startswith('!'): drop.add(l[1:].strip())
            elif '=' in l:
                n, v = l.rstrip(';').split('=')
                force[n.strip()] = int(v.strip(), 16)
        forced_addrs = set(force.values())
        placed = set()
        for i, l in enumerate(lines):
            raw = re.sub(r'^// (DUPLICATE|GUESSED|UNMAPPED) ', '', l)
            mm = sym_re.match(raw)
            if not mm: continue
            n = mm.group(1)
            if n in drop or (n not in force and int(mm.group(2), 16) in forced_addrs):
                lines[i] = '// OVERRIDDEN ' + raw
            elif n in force:
                lines[i] = '%-40s = 0x%08X;%s' % (n, force[n], raw[mm.end():])
                placed.add(n)
        # names absent from the prototype (retail-only functions/data) are added as new symbols
        for n, ad in force.items():
            if n not in placed:
                lines.append('%-40s = 0x%08X; // retail only' % (n, ad))
                syms.append((n, None, None))
    # two names must not land on the same retail address unless they shared one in the prototype
    seen, proto_addr = {}, {n: ad for n, ad, _ in syms}
    for i, l in enumerate(lines):
        mm = sym_re.match(l)
        if not mm: continue
        n, ad = mm.group(1), int(mm.group(2), 16)
        if ad in seen and proto_addr[seen[ad]] != proto_addr[n]:
            report.append('DUPLICATE %s -> 0x%08X clashes with %s (left commented out)' % (n, ad, seen[ad]))
            lines[i] = '// DUPLICATE ' + l; continue
        seen.setdefault(ad, n)
    (out / 'symbol_addrs.txt').write_text('\n'.join(lines) + '\n')

    # subsegment starts
    offs = []
    for line in Path(a.yaml).read_text().splitlines():
        m = re.match(r'\s*- \[0x([0-9A-Fa-f]+),', line)
        if m:
            off = int(m.group(1), 16)
            if off < HDR: offs.append('%06X %06X exact' % (off, off)); continue
            r, exact = map_word((off - HDR) // 4)
            offs.append('%06X %06X %s' % (off, r * 4 + HDR, 'exact' if exact else 'gap'))
            if not exact: report.append('subsegment at proto 0x%06X mapped from gap edge -> 0x%06X (check)' % (off, r * 4 + HDR))
    (out / 'offsets.txt').write_text('gp %08X %08X\nbss %08X %08X\n' % (gp_p, gp_r, data_end_p, data_end_r) + '\n'.join(offs) + '\n')
    (out / 'report.txt').write_text('\n'.join(report) + '\n')
    print('gp proto %08X retail %08X; %d symbols, %d issues' % (gp_p, gp_r, len(syms), len(report)))

if __name__ == '__main__':
    main()
