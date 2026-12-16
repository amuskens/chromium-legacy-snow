#!/usr/bin/env python3
"""Make the disk image: Chromium-Snow-<release>.dmg, for drag-install on Mac OS X 10.6.8.

The image is UDZO (zlib, which 10.6's DiskImages reads; not ULFO/LZFSE or APFS) holding an HFS+
volume "Chromium Snow <major>" with everything in the output folder (Chromium.app, Read Me.txt,
Credits and Licences.txt) and an Applications symlink. Needs hdiutil, so a Mac (any recent
macOS). The app is copied to a staging folder on the local disk first, without extended
attributes, resource forks or ACLs (an exFAT build folder keeps those as ._ files), with the
modes package.py gives the .tar.gz (755 for folders, Mach-O files and scripts, 644 for the rest); framework symlinks stay symlinks. SOURCE_DATE_EPOCH, if set,
is every file's mtime. (Current macOS tags files some processes write with a com.apple.provenance
attribute that can't be removed; it ends up in the image, and 10.6 ignores it.) hdiutil still writes its own dates and UUIDs into the image, so two
images of the same app differ in bytes: compare their contents (hdiutil attach + diff), not
their checksums. The image is then attached read-only and checked (format, file system, no
junk, every file and symlink of the app present), and its SHA-256 is written next to it.

usage: make_dmg.py <out dir with Chromium.app> <out.dmg> <build>"""
import os, sys, stat, shutil, subprocess, tempfile, hashlib, plistlib
import builds
from macbinary import wrap

JUNK = ('._', '.DS_Store', '.fseventsd', '.Spotlight-V100', '.Trashes', '.TemporaryItems')

def run(*cmd, **kw):
    return subprocess.run(cmd, check=True, stdout=subprocess.PIPE, **kw).stdout

def tree(top):
    """{relative path: ('l', target) | ('d', mode) | ('f', mode, size)} without following links."""
    out = {}
    for root, dirs, files in os.walk(top):
        for n in dirs + files:
            p = os.path.join(root, n); r = os.path.relpath(p, top); st = os.lstat(p)
            if stat.S_ISLNK(st.st_mode): out[r] = ('l', os.readlink(p))
            elif stat.S_ISDIR(st.st_mode): out[r] = ('d', st.st_mode & 0o7777)
            else: out[r] = ('f', st.st_mode & 0o7777, st.st_size)
    return out

# Mach-O (thin, fat) and scripts: the files that need the executable bit. The build folder may be
# on exFAT, which has no modes (everything reads back as rwx), so modes come from the contents.
EXEC_MAGIC = (b'\xcf\xfa\xed\xfe', b'\xce\xfa\xed\xfe', b'\xca\xfe\xba\xbe', b'#!')

def executable(path):
    with open(path, 'rb') as fh: head = fh.read(4)
    return any(head.startswith(m) for m in EXEC_MAGIC)

def du_mb(top):
    total = 0
    for root, dirs, files in os.walk(top):
        for n in files + dirs:
            st = os.lstat(os.path.join(root, n))
            total += (st.st_size + 4095) // 4096 * 4096 + 4096   # blocks plus catalog room
    return total >> 20

def junk(name):
    return any(name == j or (j == '._' and name.startswith(j)) for j in JUNK)

def stage(src, dst, epoch):
    """Copy src's entries into dst (a new folder on the local disk), normalised."""
    for name in sorted(os.listdir(src)):
        if junk(name) or name.endswith('.tar.gz') or name.endswith('.dmg'): continue
        run('ditto', '--norsrc', '--noextattr', '--noacl', os.path.join(src, name), os.path.join(dst, name))
    for root, dirs, files in os.walk(dst, topdown=False):
        for n in files + dirs:
            p = os.path.join(root, n)
            if junk(n):
                shutil.rmtree(p) if os.path.isdir(p) and not os.path.islink(p) else os.remove(p)
                continue
            st = os.lstat(p)
            if stat.S_ISLNK(st.st_mode):
                pass
            elif stat.S_ISDIR(st.st_mode) or executable(p):
                os.chmod(p, 0o755)
            else:
                os.chmod(p, 0o644)
    run('xattr', '-cr', dst)
    os.symlink('/Applications', os.path.join(dst, 'Applications'))
    if epoch:
        for root, dirs, files in os.walk(dst):
            for n in files + dirs:
                os.utime(os.path.join(root, n), (epoch, epoch), follow_symlinks=False)
        os.utime(dst, (epoch, epoch))

def check(dmg, staged, volname):
    info = plistlib.loads(run('hdiutil', 'imageinfo', '-plist', dmg))
    fmt = info.get('Format')
    scheme = info.get('partitions', {}).get('partition-scheme')
    fss = [fs for p in info.get('partitions', {}).get('partitions', []) for fs in p.get('partition-filesystems', {})]
    print('image format %s (%s), %s partition map, file systems %s'
          % (fmt, info.get('Format Description'), scheme, ', '.join(fss)))
    if fmt != 'UDZO': sys.exit('%s: format %s, not UDZO' % (dmg, fmt))
    if fss != ['HFS+']: sys.exit('%s: file systems %s, not one HFS+' % (dmg, fss))
    mnt = tempfile.mkdtemp(prefix='snow-dmg-mnt-')
    run('hdiutil', 'attach', '-nobrowse', '-readonly', '-noautoopen', '-mountpoint', mnt, dmg)
    try:
        fs = run('diskutil', 'info', mnt).decode()
        personality = [l.split(':', 1)[1].strip() for l in fs.splitlines() if 'File System Personality' in l]
        name = [l.split(':', 1)[1].strip() for l in fs.splitlines() if l.strip().startswith('Volume Name')]
        print('volume %r, file system %s' % (name[0] if name else '?', personality[0] if personality else '?'))
        if not personality or 'HFS' not in personality[0] or 'APFS' in personality[0]:
            sys.exit('%s: file system %s, not HFS+' % (dmg, personality))
        if name and name[0] != volname: sys.exit('%s: volume %r, not %r' % (dmg, name[0], volname))
        want, got = tree(staged), tree(mnt)
        extra = sorted(r for r in got if r not in want)
        missing = sorted(r for r in want if r not in got)
        differ = sorted(r for r in want if r in got and want[r] != got[r])
        bad = [r for r in extra if junk(os.path.basename(r))]
        for what, rs in (('missing', missing), ('different', differ), ('extra', extra)):
            for r in rs[:10]: print('  %s: %s %s' % (what, r, got.get(r) or want.get(r)))
        if missing or differ or bad:
            sys.exit('%s: contents differ from the staged folder' % dmg)
        nlinks = sum(1 for v in got.values() if v[0] == 'l')
        print('contents check: %d entries (%d symlinks) as staged, no ._ or .DS_Store files'
              % (len(got), nlinks))
    finally:
        run('hdiutil', 'detach', mnt)
        os.rmdir(mnt)

def main():
    src, dmg, build = sys.argv[1], sys.argv[2], sys.argv[3]
    build, b = builds.get(build)
    release = builds.release(build)
    volname = 'Chromium Snow %s' % b['chromium'].split('.')[0]
    if not os.path.isdir(os.path.join(src, 'Chromium.app')): sys.exit('no Chromium.app in ' + src)
    epoch = int(os.environ['SOURCE_DATE_EPOCH']) if os.environ.get('SOURCE_DATE_EPOCH') else None
    work = tempfile.mkdtemp(prefix='snow-dmg-')     # local disk: HFS+/APFS semantics, no ._ files
    try:
        staged = os.path.join(work, volname)
        os.mkdir(staged)
        stage(src, staged, epoch)
        tmp = os.path.join(work, 'image.dmg')
        # A blank read-write HFS+ image (not journaled: the result is read-only) with room for the
        # files, filled with ditto, then converted to UDZO at zlib level 9. ('hdiutil create
        # -srcfolder' does the same in one step, but took 12 minutes here instead of 3.)
        mb = du_mb(staged) * 11 // 10 + 32
        rw = os.path.join(work, 'rw.dmg')
        run('hdiutil', 'create', '-quiet', '-size', '%dm' % mb, '-fs', 'HFS+', '-volname', volname,
            '-type', 'UDIF', '-layout', 'GPTSPUD', rw)
        mnt = os.path.join(work, 'mnt'); os.mkdir(mnt)
        run('hdiutil', 'attach', '-quiet', '-nobrowse', '-noautoopen', '-owners', 'off', '-mountpoint', mnt, rw)
        try:
            for name in sorted(os.listdir(staged)):
                if os.path.islink(os.path.join(staged, name)):
                    os.symlink(os.readlink(os.path.join(staged, name)), os.path.join(mnt, name))
                else:
                    run('ditto', '--norsrc', '--noextattr', '--noacl', os.path.join(staged, name), os.path.join(mnt, name))
            if epoch:
                for name in os.listdir(mnt):
                    os.utime(os.path.join(mnt, name), (epoch, epoch), follow_symlinks=False)
                os.utime(mnt, (epoch, epoch))
            # whatever the system put there while it was mounted (none seen so far)
            for name in os.listdir(mnt):
                if junk(name): print('removing', name); shutil.rmtree(os.path.join(mnt, name), ignore_errors=True)
        finally:
            run('hdiutil', 'detach', '-quiet', mnt)
        run('hdiutil', 'convert', '-quiet', rw, '-format', 'UDZO', '-imagekey', 'zlib-level=9', '-o', tmp)
        os.remove(rw)
        check(tmp, staged, volname)
        # build output on exFAT can read back as zeros: copy, then compare checksums
        if os.path.exists(dmg): os.remove(dmg)
        shutil.copyfile(tmp, dmg)
        def sha(p):
            h = hashlib.sha256()
            with open(p, 'rb') as fh:
                for chunk in iter(lambda: fh.read(1 << 20), b''): h.update(chunk)
            return h.hexdigest()
        digest = sha(tmp)
        if sha(dmg) != digest: sys.exit('%s does not read back as written' % dmg)
    finally:
        shutil.rmtree(work)
    with open(dmg + '.sha256', 'w') as fh: fh.write('%s  %s\n' % (digest, os.path.basename(dmg)))
    print('sha256', digest)
    # MacBinary copy for the Wrightly bridge (cdb push), like package.py's .tar.gz.bin
    wrap(dmg, dmg + '.bin', b'udif', b'ddsk')
    print(dmg, os.path.getsize(dmg), 'release', release)

if __name__ == '__main__':
    main()
