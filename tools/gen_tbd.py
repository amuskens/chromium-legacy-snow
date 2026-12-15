#!/usr/bin/env python3
"""Write .tbd link stubs from real Mac OS X 10.6 binaries (exports incl. re-exports).
usage: gen_tbd.py <10.6 lib dir> <out dir>"""
import sys, os, glob, struct
from macho import MachO

libdir, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)
idx = {}
for f in glob.glob(libdir + '/*'):
    try:
        m = MachO(f)
        if m.install_name: idx[m.install_name] = m
    except Exception: pass

def idver(m):
    for cmd, off, size in m.cmds:
        if cmd == 0xd:
            _, _, cur, compat = struct.unpack('<4I', m.d[off+8:off+24])
            return MachO.ver(cur), MachO.ver(compat)

def closure(name, seen=None):
    seen = seen if seen is not None else set()
    if name in seen or name not in idx: return set()
    seen.add(name)
    m = idx[name]; s = {k for k, v in m.exports().items()}
    for r in m.reexports: s |= closure(r, seen)
    return s

WANT = {
 'libSystem': '/usr/lib/libSystem.B.dylib', 'libobjc': '/usr/lib/libobjc.A.dylib',
 'CoreFoundation': '/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation',
 'Foundation': '/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation',
 'AppKit': '/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit',
 'ApplicationServices': '/System/Library/Frameworks/ApplicationServices.framework/Versions/A/ApplicationServices',
 'CoreServices': '/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices',
 'Security': '/System/Library/Frameworks/Security.framework/Versions/A/Security',
 'QuartzCore': '/System/Library/Frameworks/QuartzCore.framework/Versions/A/QuartzCore',
}
for short, path in WANT.items():
    m = idx[path]; cur, compat = idver(m)
    syms = sorted(s for s in closure(path) if s)
    with open(os.path.join(out, short + '.tbd'), 'w') as f:
        f.write('--- !tapi-tbd-v3\narchs: [ x86_64 ]\nplatform: macosx\n')
        f.write('install-name: %s\ncurrent-version: %s\ncompatibility-version: %s\n' % (path, cur, compat))
        f.write('exports:\n  - archs: [ x86_64 ]\n    symbols: [ ')
        f.write(', '.join("'%s'" % s for s in syms))
        f.write(' ]\n...\n')
    print(short, cur, compat, len(syms))
