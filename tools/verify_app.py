#!/usr/bin/env python3
"""After patching: every non-weak import must resolve on 10.6 (+ libsnow), and nothing of the
10.6 lib dir (Apple's binaries: linked against, never shipped) may be in the app.
usage: verify_app.py <app> <10.6 lib dir>"""
import os, sys, glob, struct, hashlib
from macho import MachO
app, sl = sys.argv[1], sys.argv[2]
idx = {}
for f in glob.glob(sl + '/*'):
    try:
        m = MachO(f)
        if m.install_name: idx[m.install_name] = m
    except Exception: pass
cache = {}
def ex(n, seen=None):
    if n in cache: return cache[n]
    seen = seen or set()
    if n in seen or n not in idx: return None
    seen.add(n); m = idx[n]; s = set(m.exports())
    for r in m.reexports:
        e = ex(r, seen)
        if e: s |= e
    cache[n] = s; return s
problems = 0
for root, dirs, files in os.walk(os.path.join(app, 'Contents')):
    for fn in files:
        p = os.path.join(root, fn)
        if os.path.islink(p) or os.path.getsize(p) < 4096: continue
        with open(p, 'rb') as fh:
            if fh.read(4) != b'\xcf\xfa\xed\xfe': continue
        m = MachO(p); here = os.path.dirname(os.path.realpath(p))
        weak_libs = {d[0] for d in m.dylibs if d[1] == 'LOAD_WEAK_DYLIB'}
        missing_libs = []
        for name, kind, cur, compat in m.dylibs:
            if name.startswith('@loader_path/'):
                q = os.path.normpath(os.path.join(here, name[len('@loader_path/'):]))
                if not os.path.exists(q): missing_libs.append(name)
                else: idx.setdefault(name, MachO(q)); cache.pop(name, None)
            elif name.startswith('@'):
                pass
            elif name not in idx and kind != 'LOAD_WEAK_DYLIB':
                missing_libs.append(name)
            elif name in idx:
                if compat > struct.unpack('<I', [idx[name].d[o+20:o+24] for c, o, s in idx[name].cmds if c == 0xd][0])[0]:
                    missing_libs.append('compat ' + name)
        bad = []
        for lib, sym, weak in m.imports():
            if not lib.startswith('/') and not lib.startswith('@loader_path'): continue
            if weak or lib in weak_libs: continue
            e = ex(lib)
            if e is None or sym not in e: bad.append((lib.split('/')[-1], sym))
        status = 'OK' if not bad and not missing_libs else 'PROBLEM'
        if status != 'OK': problems += 1
        print('%-7s %s %s %s' % (status, os.path.basename(p), missing_libs or '', bad[:8] or ''))
print('problems:', problems)

# Apple's 10.6 libraries must never ship: no file of the app may be a copy of one, or a Mach-O
# claiming one's install name.
def digest(p):
    h = hashlib.sha256()
    with open(p, 'rb') as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b''): h.update(chunk)
    return h.hexdigest()
apple = {}
for f in glob.glob(sl + '/*'):
    if os.path.isfile(f): apple.setdefault(os.path.getsize(f), {})[digest(f)] = f
apple_names = {n for n in idx if n.startswith('/')}
shipped = []
for root, dirs, files in os.walk(app):
    for fn in files:
        p = os.path.join(root, fn)
        if os.path.islink(p): continue
        size = os.path.getsize(p)
        if size in apple and digest(p) in apple[size]:
            shipped.append('%s is a copy of %s' % (p, apple[size][digest(p)]))
        elif size >= 4096:
            with open(p, 'rb') as fh:
                if fh.read(4) != b'\xcf\xfa\xed\xfe': continue
            if MachO(p).install_name in apple_names:
                shipped.append('%s has the install name of a 10.6 library' % p)
for x in shipped: print('APPLE FILE IN APP:', x)
if shipped: sys.exit('the app contains files from %s: they must not ship' % sl)
print('no 10.6 library from %s in the app' % sl)
