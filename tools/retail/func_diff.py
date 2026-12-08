#!/usr/bin/env python3
"""Show the instruction diff of one function between a C object and the retail split.
  func_diff.py <obj.c.o> <retail .s.o> <function>"""
import sys, difflib
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from check_units import funcs
a = funcs(Path(sys.argv[1]))[sys.argv[3]]; b = funcs(Path(sys.argv[2]))[sys.argv[3]]
for l in difflib.unified_diff(a, b, 'ours', 'retail', lineterm='', n=3): print(l)
