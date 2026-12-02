#!/usr/bin/env python3
"""List which object files the differing words of a built EXE belong to (via the linker map)."""
import re, struct, sys, collections
exe, ref, mapf = sys.argv[1:4]
a, b = open(exe, 'rb').read(), open(ref, 'rb').read()
secs = []
for l in open(mapf):
    m = re.match(r'^ (\.\w+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+\.o)$', l)
    if m and int(m.group(3), 16): secs.append((int(m.group(2), 16), int(m.group(3), 16), m.group(1), m.group(4)))
secs.sort()
cnt = collections.Counter()
for off in range(0x800, min(len(a), len(b)), 4):
    if a[off:off+4] != b[off:off+4]:
        v = off - 0x800 + 0x80010000
        hit = [s for s in secs if s[0] <= v < s[0] + s[1]]
        cnt[(hit[0][3], hit[0][2]) if hit else ('?', '?')] += 1
for (o, s), n in cnt.most_common(): print('%5d words  %-8s %s' % (n, s, o))
if len(a) != len(b): print('size differs: %d vs %d' % (len(a), len(b)))
