#!/usr/bin/env python3
"""Compare a Chromium Legacy build's imports with what Snow Leopard exports.
usage: gap.py <Chromium.app/Contents> <dir with 10.6 binaries> [--json out.json]"""
import os, sys, glob, json, collections
from macho import MachO

contents, libdir = sys.argv[1], sys.argv[2]
idx = {}
for f in glob.glob(libdir + '/*'):
    try:
        m = MachO(f)
        if m.install_name: idx[m.install_name] = m
    except Exception:
        pass
# also index by leaf name for /usr/lib symlink aliases
leaf = {k.split('/')[-1]: v for k, v in idx.items()}
ALIASES = {'/usr/lib/libc++.1.dylib': None}

_exp = {}
def exports(name, seen=None):
    """All symbols visible through two-level lookup in library `name` (incl. reexports)."""
    if name in _exp: return _exp[name]
    seen = seen or set()
    if name in seen: return set()
    seen.add(name)
    m = idx.get(name) or leaf.get(name.split('/')[-1])
    if m is None: return None
    s = set(m.exports().keys())
    for r in m.reexports:
        e = exports(r, seen)
        if e: s |= e
    _exp[name] = s
    return s

def needed_files():
    want, todo = set(), []
    for f in machos:
        for d in MachO(f).dylibs:
            if d[0].startswith('/'): todo.append(d[0])
    while todo:
        n = todo.pop()
        if n in want: continue
        want.add(n)
        m = idx.get(n)
        if m: todo += m.reexports
    return sorted(w for w in want if w not in idx and w.split('/')[-1] not in leaf)

machos = []
for root, dirs, files in os.walk(contents):
    if '/Versions/Current' in root: continue
    for fn in files:
        p = os.path.join(root, fn)
        if os.path.islink(p) or os.path.getsize(p) < 10000: continue
        with open(p, 'rb') as fh: h = fh.read(4)
        if h in (b'\xcf\xfa\xed\xfe', b'\xca\xfe\xba\xbe'): machos.append(p)

report = collections.OrderedDict()
missing_libs = collections.Counter()
for f in sorted(machos):
    m = MachO(f)
    weak_libs = {d[0] for d in m.dylibs if d[1] == 'LOAD_WEAK_DYLIB'}
    rel = os.path.relpath(f, contents)
    for lib, sym, weak in m.imports():
        if not lib.startswith('/'): continue
        e = exports(lib)
        if e is None:
            if lib not in weak_libs: missing_libs[lib] += 1
            continue
        if sym not in e:
            kind = 'weak' if (weak or lib in weak_libs) else 'HARD'
            report.setdefault((lib, sym), [kind, set()])[1].add(rel.split('/')[-1])

print('== libraries not available on 10.6 (non-weak links) ==')
for l, c in missing_libs.most_common(): print('  %4d  %s' % (c, l))
nf = needed_files()
print('== 10.6 files not pulled yet:', len(nf))
for n in nf: print('  ', n)
hard = [(k, v) for k, v in report.items() if v[0] == 'HARD']
print('== missing symbols: %d hard, %d weak ==' % (len(hard), len(report) - len(hard)))
bylib = collections.defaultdict(list)
for (lib, sym), (kind, who) in report.items():
    bylib[lib].append((kind, sym, sorted(who)))
for lib in sorted(bylib):
    items = bylib[lib]
    print('\n--', lib.split('/')[-1], '(%d hard / %d weak)' % (sum(1 for i in items if i[0]=='HARD'), sum(1 for i in items if i[0]!='HARD')))
    for kind, sym, who in sorted(items):
        if kind == 'HARD': print('   ', sym, '  <-', ','.join(w[:20] for w in who))
if '--json' in sys.argv:
    out = sys.argv[sys.argv.index('--json') + 1]
    json.dump([{'lib': l, 'sym': s, 'kind': k, 'in': sorted(w)} for (l, s), (k, w) in report.items()], open(out, 'w'), indent=1)
