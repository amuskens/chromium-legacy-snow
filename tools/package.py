#!/usr/bin/env python3
"""tar.gz an app (keeping symlinks and modes), write its SHA-256 next to it, and wrap it as
MacBinary for the Wrightly bridge. SOURCE_DATE_EPOCH, if set, is every member's mtime; the gzip
header carries no time or name. usage: package.py <app> <out.tar.gz>"""
import sys, os, tarfile, gzip, hashlib
from macbinary import wrap
app, out = sys.argv[1], sys.argv[2]
epoch = os.environ.get('SOURCE_DATE_EPOCH')
def norm(ti):
    ti.uid = ti.gid = 501; ti.uname = ti.gname = ''
    if epoch: ti.mtime = int(epoch)
    if ti.isdir() or ti.mode & 0o100: ti.mode = (ti.mode & ~0o777) | 0o755
    else: ti.mode = (ti.mode & ~0o777) | 0o644
    return None if os.path.basename(ti.name).startswith('._') else ti
with open(out, 'wb') as raw, gzip.GzipFile(filename='', mode='wb', fileobj=raw, compresslevel=1, mtime=0) as gz, \
        tarfile.open(fileobj=gz, mode='w', format=tarfile.GNU_FORMAT) as t:
    t.add(app, arcname=os.path.basename(app), filter=norm)
h = hashlib.sha256()
with open(out, 'rb') as fh:
    for chunk in iter(lambda: fh.read(1 << 20), b''): h.update(chunk)
with open(out + '.sha256', 'w') as fh: fh.write('%s  %s\n' % (h.hexdigest(), os.path.basename(out)))
print('sha256', h.hexdigest())
wrap(out, out + '.bin', b'Gzip', b'arch' if False else b'????')
print(out, os.path.getsize(out))
