#!/usr/bin/env python3
"""The Chromium Legacy releases this project knows, and what to expect in each.

Every patch site is found in the binaries by symbol + instruction pattern (fix_*.py,
find_offsets.py), so a new build usually needs only an entry here. The 'expect' values are
what was found when the build was last verified on 10.6; make_app.py compares and warns (or,
for required patches, stops) when a build differs, so a changed site is noticed before it
reaches a test machine. 'sha256' is the hash of the release archive as first downloaded:
GitHub release assets can be replaced (the 124 one sits under the moving 'stable' tag) and
Chromium Legacy's binaries are only ad-hoc signed, so build.sh refuses an archive that differs.

Release versions: <Chromium Legacy version>-<VERSION>, e.g. 124.0.6367.207.1-snow2. The
repository's VERSION file holds the snow release ('snow2'), shared by both builds; raise it for
every release. The GitHub tag is v<release version>. Field 'release' prints it.

usage: builds.py <version or alias> [field]   (prints the field, or everything)"""
import os, sys

BUILDS = {
    # stable release for 10.7 (tag 'stable')
    '124.0.6367.207.1': dict(
        url='https://github.com/blueboxd/chromium-legacy/releases/download/stable/124.0.6367.207.1.tar.xz',
        sha256='376e4ba89deef2defecbeffb5a21072f11974b390daa4d3e87b6299bf19721af',
        chromium='124.0.6367.207', out='124.0.6367.207.1',
        expect=dict(gs_tsd=30, host_offset=0x40, draggable_slot=0xa8),
    ),
    # newest Chromium Legacy build (2024-05-29, branch master.lion, LSMinimumSystemVersion 10.7)
    '1303823': dict(
        url='https://github.com/blueboxd/chromium-legacy/releases/download/1303823/1303823.tar.xz',
        sha256='5bf6697ffc28ac2180d6c30d6ee0de984b3c2114d71d1c6b81bdeab75070f65b',
        chromium='127.0.6494.0', out='127.0.6494.0',
        expect=dict(gs_tsd=59, host_offset=0x40, draggable_slot=0xa8),
    ),
}
ALIASES = {'124': '124.0.6367.207.1', '127': '1303823', '127.0.6494.0': '1303823'}
DEFAULT = '124.0.6367.207.1'

def snow_release():
    """The VERSION file: 'snow<N>'."""
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'VERSION')) as fh:
        r = fh.read().strip()
    if not (r.startswith('snow') and r[4:].isdigit()):
        sys.exit('VERSION must be snow<N>, not %r' % r)
    return r

def release(v):
    """e.g. 124.0.6367.207.1-snow2: file names, Info.plist, the launcher's log line."""
    return '%s-%s' % (get(v)[1]['out'], snow_release())

def get(v):
    v = ALIASES.get(v, v)
    if v not in BUILDS: sys.exit('unknown build %s (known: %s)' % (v, ', '.join(list(BUILDS) + list(ALIASES))))
    return v, BUILDS[v]

if __name__ == '__main__':
    v, b = get(sys.argv[1] if len(sys.argv) > 1 else DEFAULT)
    if len(sys.argv) > 2:
        f = sys.argv[2]
        print(v if f == 'name' else release(v) if f == 'release' else b[f])
    else:
        print(v, b)
