#!/usr/bin/env python3
"""tar.gz an app (keeping symlinks and modes), write its SHA-256 next to it, and wrap it as
MacBinary for the Wrightly bridge. SOURCE_DATE_EPOCH, if set, is every member's mtime; the gzip
header carries no time or name. usage: package.py <app> <out.tar.gz>"""
import sys, os, tarfile, gzip, hashlib
from macbinary import wrap
from make_dmg import executable, junk
app, out = sys.argv[1], sys.argv[2]
epoch = os.environ.get('SOURCE_DATE_EPOCH')
def norm(ti):
    ti.uid = ti.gid = 501; ti.uname = ti.gname = ''
    if epoch: ti.mtime = int(epoch)
    if junk(os.path.basename(ti.name)): return None
    # modes from the contents, not the file system (exFAT has none): see make_dmg.py
    if ti.isdir() or (ti.isfile() and executable(os.path.join(os.path.dirname(app), ti.name))):
        ti.mode = (ti.mode & ~0o777) | 0o755
    elif not ti.issym(): ti.mode = (ti.mode & ~0o777) | 0o644
    return ti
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
