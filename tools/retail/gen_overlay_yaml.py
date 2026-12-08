#!/usr/bin/env python3
"""Generate config/splat/<ov>.retail.yaml from the prototype overlay config, so the retail overlay
(retail/<ov>.bin, see config/cd-dat-utils/config.retail.yaml) can be split into retail/asm.

  tools/retail/gen_overlay_yaml.py <ov> [...]      (default: every overlay that has a retail/<ov>.bin)

Subsegment offsets come from aligning game/<ov>.bin with retail/<ov>.bin (tools/retail/ovdiff.py
--syms, which also writes config/retail/symbol_addrs.<ov>.txt). <unit>-JLY14 names (prototype-only
copies) become <unit>. The import lists splat writes go to
build_retail/splat/ (config/retail/undefined_*_auto.<ov>.txt come from overlay_syms.py instead), and
the overlay-specific symbol list config/retail/symbol_addrs.<ov>.txt is used instead of the prototype
one when it exists.
"""
import hashlib, re, subprocess, sys
from pathlib import Path

def gen(ov):
  r = subprocess.run([sys.executable, 'tools/retail/ovdiff.py', ov, '--syms'], capture_output=True, text=True, check=True)
  m = re.search(r'subsegment offsets:(.*)', r.stdout)
  over = {int(a, 16): int(b, 16) for a, b in (x.split('=') for x in m[1].split())}
  s = Path('config/splat/%s.yaml' % ov).read_text()
  s = s.replace('-JLY14]', ']')
  data = Path('retail/%s.bin' % ov).read_bytes()

  ov_syms = 'config/retail/symbol_addrs.%s.txt' % ov
  if not Path(ov_syms).exists(): ov_syms = 'config/syms/symbol_addrs.%s.txt' % ov
  rep = [
      (r'^name: .*', 'name: %s (Overlay, retail)' % ov),
      (r'^sha1: .*', 'sha1: ' + hashlib.sha1(data).hexdigest()),
      (r'target_path: game/', 'target_path: retail/'),
      (r'ld_script_path: game/ld/(\w+)\.ld', r'ld_script_path: game/ld/\1.retail.ld'),
      (r'config/syms/symbol_addrs\.txt', 'config/retail/symbol_addrs.txt'),
      (r'config/syms/symbol_addrs\.%s\.txt' % ov, ov_syms),
      (r'undefined_(funcs|syms)_auto_path: config/syms/', r'undefined_\1_auto_path: build_retail/splat/'),
  ]
  for a, b in rep: s = re.sub(a, b, s, flags=re.M)
  s = re.sub(r'^(options:\n)', r'\1  asm_path: retail/asm\n', s, flags=re.M)
  def sub(m):
      o = int(m[2], 16)
      return '%s0x%06X%s' % (m[1], over.get(o, o), m[3])
  s = re.sub(r'^(\s*- \[)0x([0-9A-Fa-f]+)(.*)$', sub, s, flags=re.M)
  # end of the overlay is the retail file size
  s = re.sub(r'^(\s*- \[)0x[0-9A-Fa-f]+\]\s*$', lambda m: '%s0x%06X]' % (m[1], len(data)), s, flags=re.M)
  Path('build_retail/splat').mkdir(parents=True, exist_ok=True)
  Path('config/splat/%s.retail.yaml' % ov).write_text(s)
  print('wrote config/splat/%s.retail.yaml' % ov)

for ov in sys.argv[1:] or sorted(p.stem for p in Path('retail').glob('*.bin') if p.stem != 'SLUS_007'):
  gen(ov)
