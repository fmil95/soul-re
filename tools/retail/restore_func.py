#!/usr/bin/env python3
"""Replace INCLUDE_ASM(..., FUNC) in the retail src/<unit>.c with FUNC's C from src/<unit>-JLY14.c,
optionally applying edits:  restore_func.py Game/PSX/MAIN MAIN_MainMenuInit [edits.py]
edits.py defines EDITS = [(old, new), ...] applied to the function text.
For functions in a file #included by the unit (e.g. RAZIEL.c includes HEALTH.c), set
SRC_UNIT to that file: SRC_UNIT=Game/RAZIEL/HEALTH restore_func.py Game/RAZIEL/RAZIEL BumpUpHealth"""
import re, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from split_unit import blocks

unit, func = sys.argv[1:3]
src_unit = __import__("os").environ.get("SRC_UNIT", unit)
retail_p, jly = Path("src/%s.c" % src_unit), Path("src/%s-JLY14.c" % src_unit).read_text()
s, e = blocks(jly)[func]
body = jly[s:e]
if len(sys.argv) > 3:
    g = {}; exec(Path(sys.argv[3]).read_text(), g)
    for old, new in g['EDITS']:
        assert old in body, 'edit not found: %r' % old
        body = body.replace(old, new)
r = retail_p.read_text()
m = re.search(r'(?:^[^\n;]*\b%s\s*\([^;\n]*\);\n)?INCLUDE_ASM\("[^"]*", %s\);' % (func, func), r, re.M)
assert m, 'INCLUDE_ASM for %s not found' % func
retail_p.write_text(r[:m.start()] + body + r[m.end():])
print('restored', func)
