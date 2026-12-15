#!/usr/bin/env python3
"""Check a dylib's imports resolve against 10.6 binaries and list them.
usage: check_lib.py <dylib> <10.6 lib dir> [gap.json]"""
import sys, glob, json
from macho import MachO
idx = {}
for f in glob.glob(sys.argv[2] + '/*'):
    try:
        m = MachO(f)
        if m.install_name: idx[m.install_name] = m
    except Exception: pass
cache = {}
def ex(n, seen=None):
    if n in cache: return cache[n]
    seen = seen or set()
    if n in seen or n not in idx: return set()
    seen.add(n); m = idx[n]; s = set(m.exports())
    for r in m.reexports: s |= ex(r, seen)
    cache[n] = s; return s
m = MachO(sys.argv[1])
print('minos', m.ver(m.minos), 'deps', [d[0].split('/')[-1] for d in m.dylibs], 'chained' if m.chained else 'dyld_info')
bad = [(l, s) for l, s, w in m.imports() if l.startswith('/') and s not in ex(l) and not w]
print('unresolved imports:', bad)
if len(sys.argv) > 3:
    mine = set(m.exports())
    need = {g['sym'] for g in json.load(open(sys.argv[3])) if g['kind'] == 'HARD'}
    print('hard-missing symbols NOT provided by libsnow:', sorted(need - mine))
