#!/usr/bin/env python3
"""Split a C unit whose code changed between the prototype and retail.

  tools/retail/split_unit.py Game/EVENT

- src/Game/EVENT.c        -> src/Game/EVENT-JLY14.c  (prototype version, untouched apart from asm paths)
- config/splat/SLUS_007.08.yaml: Game/EVENT -> Game/EVENT-JLY14 (all of its subsegments)
- Makefile: per-file flags for EVENT.c.o also apply to EVENT-JLY14.c.o
- new src/Game/EVENT.c for retail, in retail function order: unchanged functions keep their C,
  changed and retail-only functions become INCLUDE_ASM (to decompile later), prototype-only
  functions are dropped.

Needs a retail build where the unit is still split as asm (build_retail/retail/asm/<unit>.s.o)
and the unit compiled for retail (build_retail/src/<unit>.c.o); check_units.py --retail produces both.
"""
import re, subprocess, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from check_units import funcs

def c_functions(src):
    """[(name, start, end)] for top-level function definitions (end exclusive, in chars)."""
    out, i, n = [], 0, len(src)
    pat = re.compile(r'^(?![#/\s{}])[^;{}\n]*?\b(\w+)\s*\([^;{}]*\)\s*\n\{', re.M)
    for m in pat.finditer(src):
        name = m.group(1)
        if name in ('if', 'while', 'for', 'switch', 'return'): continue
        j = m.end() - 1; depth = 0
        while j < n:
            if src[j] == '{': depth += 1
            elif src[j] == '}':
                depth -= 1
                if depth == 0: break
            j += 1
        out.append((name, m.start(), j + 1))
    return out

def blocks(src):
    """Functions plus any NON_MATCHING wrapper around them: name -> (start, end)."""
    res = {}
    for name, s, e in c_functions(src):
        pre = src.rfind('#ifndef NON_MATCHING', 0, s)
        if pre != -1 and 'INCLUDE_ASM' in src[pre:s] and '#endif' not in src[pre:s]:
            post = src.find('#endif', e)
            res[name] = (pre, post + len('#endif'))
        else:
            res[name] = (s, e)
    return res

def main():
    unit = sys.argv[1]
    src_p, jly_p = Path('src/%s.c' % unit), Path('src/%s-JLY14.c' % unit)
    asm_dir = 'asm/nonmatchings/%s' % unit
    assert src_p.exists() and not jly_p.exists(), 'already split?'
    proto_src = src_p.read_text()

    ours = funcs(Path('build_retail/src/%s.c.o' % unit))
    theirs_obj = Path('build_retail/retail/asm/%s.s.o' % unit)
    theirs = funcs(theirs_obj)
    retail_order = [l.split()[1] for l in Path('retail/asm/%s.s' % unit).read_text().splitlines() if l.startswith('glabel ')]
    retail_order = [f for f in retail_order if f in theirs]

    # 1. prototype copy (its own nonmatchings live under the new unit name)
    jly = proto_src.replace('"%s"' % asm_dir, '"%s-JLY14"' % asm_dir)
    jly_p.write_text(jly)

    # 2. retail file
    bl = blocks(proto_src)
    order = sorted(bl, key=lambda f: bl[f][0])
    head = proto_src[:bl[order[0]][0]] if order else proto_src
    tail = proto_src[bl[order[-1]][1]:] if order else ''
    # helpers that never become global functions (static inline etc.) stay, ahead of the code
    helpers = [f for f in order if f not in ours and f not in theirs]
    parts = []
    for f in retail_order:
        if f in bl and f in ours and ours[f] == theirs[f]:
            parts.append(proto_src[bl[f][0]:bl[f][1]])
        elif f in bl:
            # keep the prototype so later callers in the file still see a declaration
            a, b = bl[f]
            fs = next(x for x in c_functions(proto_src) if x[0] == f)
            proto = re.sub(r'\s+', ' ', proto_src[fs[1]:proto_src.index('{', fs[1])]).strip() + ';'
            parts.append('%s\nINCLUDE_ASM("%s", %s);' % (proto, asm_dir, f))
        else:
            parts.append('INCLUDE_ASM("%s", %s);' % (asm_dir, f))
    # anything between functions in the prototype (statics, data) is kept ahead of the code
    between = []
    for a, b in zip(order, order[1:]):
        gap = proto_src[bl[a][1]:bl[b][0]].strip()
        if gap: between.append(gap)
    pre = between + [proto_src[bl[f][0]:bl[f][1]] for f in helpers]
    pre.sort(key=lambda t: proto_src.find(t))
    body = head.rstrip() + '\n\n' + ('\n\n'.join(pre) + '\n\n' if pre else '') + '\n\n'.join(parts) + '\n' + tail.lstrip('\n')
    src_p.write_text(body)

    # 3. prototype splat config
    y = Path('config/splat/SLUS_007.08.yaml'); s = y.read_text()
    s2 = re.sub(r'(, |name: )%s([\]}])' % re.escape(unit), r'\g<1>%s-JLY14\2' % unit, s)
    y.write_text(s2)

    # 4. Makefile per-file flags
    mk = Path('Makefile'); m = mk.read_text()
    m = re.sub(r'^\$\(BUILD_DIR\)/src/%s\.c\.o:' % re.escape(unit),
               '$(BUILD_DIR)/src/%s.c.o $(BUILD_DIR)/src/%s-JLY14.c.o:' % (unit, unit), m, flags=re.M)
    mk.write_text(m)

    kept = sum(1 for f in retail_order if f in bl and f in ours and ours[f] == theirs[f])
    print('%s: %d functions kept as C, %d INCLUDE_ASM, %d prototype-only dropped' % (
        unit, kept, len(retail_order) - kept, len([f for f in bl if f in ours and f not in theirs])))

if __name__ == '__main__':
    main()
