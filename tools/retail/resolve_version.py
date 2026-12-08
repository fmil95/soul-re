#!/usr/bin/env python3
"""Resolve `#ifdef VERSION_RETAIL` / `#ifndef VERSION_RETAIL` blocks (with optional #else) in a C file
for one version, leaving every other preprocessor conditional alone.

  tools/retail/resolve_version.py <file.c> retail|proto [-o out.c]
"""
import argparse, re
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument('file'); ap.add_argument('version', choices=['retail', 'proto']); ap.add_argument('-o')
a = ap.parse_args()
retail = a.version == 'retail'

out = []
# stack entries: None for conditionals we don't touch, else [keep_current_branch]
stack = []
def emitting():
    return all(s is None or s[0] for s in stack)
for l in Path(a.file).read_text().splitlines():
    m = re.match(r'\s*#\s*(ifdef|ifndef|if|else|elif|endif)\b\s*(\w*)', l)
    if m:
        d, arg = m[1], m[2]
        if d in ('ifdef', 'ifndef') and arg == 'VERSION_RETAIL':
            stack.append([retail if d == 'ifdef' else not retail]); continue
        if d in ('ifdef', 'ifndef', 'if'):
            stack.append(None)
        elif d == 'else' and stack and stack[-1] is not None:
            stack[-1][0] = not stack[-1][0]; continue
        elif d == 'elif' and stack and stack[-1] is not None:
            raise SystemExit('#elif inside a VERSION_RETAIL block is not supported')
        elif d == 'endif':
            if stack.pop() is not None: continue
    if emitting(): out.append(l)
assert not stack, 'unbalanced conditionals'
Path(a.o or a.file).write_text('\n'.join(out) + '\n')
