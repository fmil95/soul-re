#!/usr/bin/env python3
"""Generate the retail splat config from the prototype one, using map_retail.py output.

  --c-files Game/LIST,... | @file   only these units stay C in the retail split; every other
                            subsegment is turned into extracted asm/data (bring-up mode).
  --all-c                   keep the prototype's segment types (final mode).
"""
import argparse, hashlib, re
from pathlib import Path

TYPE_ASM = {'_c': 'asm', 'c': 'asm', 'hasm': 'asm', '.rodata': 'rodata', 'rodata': 'rodata',
            '.data': 'data', 'data': 'data', '.sdata': 'sdata', 'sdata': 'sdata',
            '.sbss': 'sbss', 'sbss': 'sbss', '.bss': 'bss', 'bss': 'bss', 'asm': 'asm'}

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--proto-yaml', default='config/splat/SLUS_007.08.yaml')
    ap.add_argument('--retail', default='retail/SLUS_007.08')
    ap.add_argument('--mapdir', default='config/retail')
    ap.add_argument('--out', default='config/splat/SLUS_007.08.retail.yaml')
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument('--c-files', default=None, help='comma-separated units, or @file (see config/retail/c_units.txt)')
    g.add_argument('--all-c', action='store_true')
    a = ap.parse_args()

    if a.all_c: keep_c = None
    elif a.c_files.startswith('@'):
        keep_c = {l.split('#')[0].strip() for l in Path(a.c_files[1:]).read_text().splitlines()} - {''}
    else: keep_c = set(a.c_files.split(','))
    m = Path(a.mapdir)
    lines = (m / 'offsets.txt').read_text().splitlines()
    gp_r = int(lines[0].split()[2], 16)
    bss_p, bss_r = (int(x, 16) for x in lines[1].split()[1:])
    offmap = {}
    for l in lines[2:]:
        p, r, _ = l.split(); offmap[int(p, 16)] = int(r, 16)

    # proto vram -> retail vram for sbss/bss subsegment starts, via the remapped symbols
    sym_re = re.compile(r'^(\S+)\s*=\s*(0x[0-9A-Fa-f]+);')
    proto_syms = {}
    for l in Path('config/syms/symbol_addrs.txt').read_text().splitlines():
        mm = sym_re.match(l.strip())
        if mm: proto_syms.setdefault(int(mm.group(2), 16), mm.group(1))
    retail_syms = {}
    for l in (m / 'symbol_addrs.txt').read_text().splitlines():
        mm = sym_re.match(l.strip())
        if mm: retail_syms[mm.group(1)] = int(mm.group(2), 16)
    # each .sbss/.bss subsegment start is mapped from the first remapped symbol inside that
    # file's own prototype range; files with nothing mappable are folded into the previous one
    bss_starts = sorted(int(x, 16) for x in re.findall(r'type: *\.?s?bss, vram: 0x([0-9A-Fa-f]+)', Path(a.proto_yaml).read_text()))
    def map_vram(v):
        if v == bss_p: return bss_r
        nxt = [x for x in bss_starts if x > v]
        end = nxt[0] if nxt else 0xFFFFFFFF
        for pv in sorted(k for k in proto_syms if v <= k < end):
            n = proto_syms[pv]
            if n in retail_syms: return retail_syms[n] - (pv - v)
        return None
    rdata = Path(a.retail).read_bytes()
    sha1 = hashlib.sha1(rdata).hexdigest()
    entry = int.from_bytes(rdata[0x10:0x14], 'little')
    end_r = bss_r - 0x80010000 + 0x800
    bss_end_r = None
    import struct
    i = entry - 0x80010000 + 0x800
    w2, w3 = struct.unpack_from('<2I', rdata, i + 8)
    bss_end_r = ((w2 & 0xFFFF) << 16) + ((w3 & 0xFFFF) - 0x10000 if w3 & 0x8000 else (w3 & 0xFFFF))

    seg_over = {}
    so = m / 'segment_overrides.txt'
    if so.exists():
        for l in so.read_text().splitlines():
            l = l.split('#')[0].split()
            if len(l) == 3: seg_over[(l[0], l[1])] = int(l[2], 16)
    def kind(t):
        t = t.lstrip('.')
        return 'text' if t in ('c', '_c', 'asm', 'hasm') else t

    out = []
    last_bss = [0]
    for l in Path(a.proto_yaml).read_text().splitlines():
        s = l
        s = re.sub(r'^name: .*', 'name: SLUS_007.08 (retail)', s)
        s = re.sub(r'^sha1: .*', 'sha1: ' + sha1, s)
        s = s.replace('target_path: game/SLUS_007.08', 'target_path: retail/SLUS_007.08')
        s = s.replace('asm_path: asm', 'asm_path: retail/asm')
        s = s.replace('ld_script_path: game/ld/KAIN2.ld', 'ld_script_path: game/ld/KAIN2.retail.ld')
        s = s.replace('config/syms/symbol_addrs.txt', 'config/retail/symbol_addrs.txt')
        s = re.sub(r'gp_value: 0x[0-9A-Fa-f]+', 'gp_value: 0x%08X' % gp_r, s)
        s = re.sub(r'bss_size: 0x[0-9A-Fa-f]+', 'bss_size: 0x%X' % (bss_end_r - bss_r), s)
        mm = re.match(r'^(\s*- \[)0x([0-9A-Fa-f]+), *([.\w]+), *([^\]]+)\](.*)$', s)
        if mm:
            off, typ, name = int(mm.group(2), 16), mm.group(3), mm.group(4).strip()
            name = name.replace('-JLY14', '')   # prototype-only variant: retail uses the plain unit
            if keep_c is not None and name not in keep_c: typ = TYPE_ASM.get(typ, typ)
            roff = seg_over.get((name, kind(typ)), offmap[off])
            s = '%s0x%06X, %s, %s]%s' % (mm.group(1), roff, typ, name, mm.group(5))
        mm = re.match(r'^(\s*- \{start: )0x([0-9A-Fa-f]+), type: *([.\w]+), vram: 0x([0-9A-Fa-f]+), name: ([^}]+)\}(.*)$', s)
        if mm:
            typ, name = mm.group(3), mm.group(5).strip().replace('-JLY14', '')
            if keep_c is not None and name not in keep_c: typ = TYPE_ASM.get(typ, typ)
            rv = map_vram(int(mm.group(4), 16))
            if rv is None or rv <= last_bss[0]:
                out.append('      # %s %s: no mapped symbols, folded into the previous subsegment' % (typ, name)); continue
            last_bss[0] = rv
            s = '%s0x%06X, type: %s, vram: 0x%08X, name: %s}%s' % (mm.group(1), end_r, typ, rv, name, mm.group(6))
        mm = re.match(r'^(\s*- \[)0x0C28AC\]$', s)
        if mm: s = '%s0x%06X]' % (mm.group(1), end_r)
        out.append(s)
    # subsegments that ended up empty were removed in retail (e.g. SCRIPT2's code)
    pos = [(i, int(mm.group(1), 16)) for i, l in enumerate(out)
           for mm in [re.match(r'^\s*- \[0x([0-9A-Fa-f]+)', l)] if mm]
    for (i, o), (_, o2) in zip(pos, pos[1:]):
        if o == o2:
            out[i] = '      # absent in retail: ' + out[i].strip()
    Path(a.out).write_text('\n'.join(out) + '\n')
    print('wrote', a.out, 'gp %08X bss %08X-%08X' % (gp_r, bss_r, bss_end_r))

if __name__ == '__main__':
    main()
