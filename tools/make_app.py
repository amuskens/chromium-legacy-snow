#!/usr/bin/env python3
"""Build Chromium-Snow.app from a Chromium Legacy release.
usage: make_app.py <vendor Chromium.app> <out dir> <libsnow.dylib> <10.6 lib dir> <gap.json>"""
import os, sys, json, glob, shutil, struct, plistlib, tarfile, stat
from macho import MachO
from patch_macho import patch
from fix_gs_tsd import fix as fix_gs

src, outdir, libsnow, sl, gapj = sys.argv[1:6]
app = os.path.join(outdir, 'Chromium.app')
if os.path.exists(app):
    sys.exit('remove %s first (deletion is off in this folder; use a new out dir)' % app)
os.makedirs(outdir, exist_ok=True)
shutil.copytree(src, app, symlinks=True, ignore=shutil.ignore_patterns('._*', '_CodeSignature'))
C = os.path.join(app, 'Contents')

# 10.6 compatibility versions
sl_compat = {}
for f in glob.glob(sl + '/*'):
    try:
        m = MachO(f)
        for cmd, off, size in m.cmds:
            if cmd == 0xd: sl_compat[m.install_name] = struct.unpack('<I', m.d[off+20:off+24])[0]
    except Exception: pass

redirect = {g['sym'] for g in json.load(open(gapj)) if g['kind'] == 'HARD'}
redirect.update({'_posix_spawnattr_setflags', '_syscall', '_mach_error_string', '_fileport_makeport', '_fileport_makefd'})

fw = os.path.realpath(os.path.join(C, 'Frameworks', 'Chromium Framework.framework', 'Versions', 'Current'))
snow_dst = os.path.join(fw, 'Libraries', 'libsnow.dylib')
shutil.copy2(libsnow, snow_dst)

machos = []
for root, dirs, files in os.walk(C):
    for fn in files:
        p = os.path.join(root, fn)
        if os.path.islink(p) or fn == 'libsnow.dylib' or os.path.getsize(p) < 10000: continue
        with open(p, 'rb') as fh:
            if fh.read(4) == b'\xcf\xfa\xed\xfe': machos.append(p)
for p in sorted(machos):
    rel = os.path.relpath(snow_dst, os.path.dirname(os.path.realpath(p)))
    try:
        for line in patch(p, '@loader_path/' + rel, redirect, sl_compat):
            print('%-28s %s' % (os.path.basename(p)[:28], line))
    except Exception as e:
        print('%-28s SKIPPED: %s' % (os.path.basename(p)[:28], e))
    n = len(fix_gs(p))
    if n: print('%-28s fixed %d inlined %%gs TSD reads for 10.6' % (os.path.basename(p)[:28], n))

# Info.plists: allow 10.6
for pl in [os.path.join(C, 'Info.plist')] + glob.glob(os.path.join(fw, 'Helpers', '*.app', 'Contents', 'Info.plist')) \
          + [os.path.join(fw, 'Resources', 'Info.plist')]:
    if not os.path.exists(pl): continue
    with open(pl, 'rb') as fh: d = plistlib.load(fh)
    if 'LSMinimumSystemVersion' in d: d['LSMinimumSystemVersion'] = '10.6.0'
    d.pop('LSArchitecturePriority', None)
    if pl == os.path.join(C, 'Info.plist'):
        d['CFBundleName'] = 'Chromium'
        d['CFBundleExecutable'] = 'Chromium-Snow'
    with open(pl, 'wb') as fh: plistlib.dump(d, fh, fmt=plistlib.FMT_XML)

# launcher: flags 10.6 needs, plus a log for debugging
launcher = os.path.join(C, 'MacOS', 'Chromium-Snow')
with open(launcher, 'w') as fh:
    fh.write('''#!/bin/sh
# Chromium for Mac OS X 10.6 (chromium-legacy-snow). Starts the real browser with the flags
# Snow Leopard needs and logs to ~/Library/Logs/ChromiumSnow.log.
#  --no-sandbox   10.6 can't load Chromium's sandbox profiles
#  --disable-gpu  10.6 only offers OpenGL 2.1; software compositing for now
#  --single-process  10.6's kernel has no fileports, which Mojo needs to pass files between
#                    processes; libsnow emulates them inside one process
DIR="$(cd "$(dirname "$0")" && pwd)"
LOG="$HOME/Library/Logs/ChromiumSnow.log"
echo "=== $(date) ===" >> "$LOG"
exec "$DIR/Chromium" --single-process --no-sandbox --disable-gpu --enable-logging=stderr --v=0 $CHROMIUM_SNOW_FLAGS "$@" >> "$LOG" 2>&1
''')
os.chmod(launcher, 0o755)
print('app ready:', app)
