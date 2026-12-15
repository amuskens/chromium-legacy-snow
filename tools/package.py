#!/usr/bin/env python3
"""tar.gz an app (keeping symlinks and modes) and wrap it as MacBinary for the Wrightly bridge.
usage: package.py <app> <out.tar.gz>"""
import sys, os, tarfile
from macbinary import wrap
app, out = sys.argv[1], sys.argv[2]
def norm(ti):
    ti.uid = ti.gid = 501; ti.uname = ti.gname = ''
    if ti.isdir() or ti.mode & 0o100: ti.mode = (ti.mode & ~0o777) | 0o755
    else: ti.mode = (ti.mode & ~0o777) | 0o644
    return None if os.path.basename(ti.name).startswith('._') else ti
with tarfile.open(out, 'w:gz', format=tarfile.GNU_FORMAT, compresslevel=1) as t:
    t.add(app, arcname=os.path.basename(app), filter=norm)
wrap(out, out + '.bin', b'Gzip', b'arch' if False else b'????')
print(out, os.path.getsize(out))
