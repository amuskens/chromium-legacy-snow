#!/usr/bin/env python3
"""Build Chromium-Snow.app from a Chromium Legacy release.
usage: make_app.py <vendor Chromium.app> <out dir> <libsnow.dylib> <10.6 lib dir> <gap.json> [build] [emoji font dir]
<build> is a version from builds.py; its expected patch sites are checked (default: the 124 build).
<emoji font dir> holds NotoColorEmoji.ttf, NotoEmoji.ttf and OFL.txt (build.sh downloads them);
without it pages show empty boxes for emoji on 10.6."""
import os, sys, json, glob, shutil, struct, plistlib, tarfile, stat
from macho import MachO
from patch_macho import patch
from fix_gs_tsd import fix as fix_gs
from fix_availability import fix as fix_avail
from fix_angle_cgl import fix as fix_angle
from fix_dragdrop import fix as fix_dnd
from fix_hsts import fix as fix_hsts
from fix_features import fix as fix_feat
from color_emoji import main as make_color_emoji
from strip_signature import strip as strip_sig
from find_offsets import find as find_offsets
import builds, release_files

src, outdir, libsnow, sl, gapj = sys.argv[1:6]
build, binfo = builds.get(sys.argv[6] if len(sys.argv) > 6 else builds.DEFAULT)
emoji_dir = sys.argv[7] if len(sys.argv) > 7 else None
expect = binfo['expect']
release = builds.release(build)     # e.g. 124.0.6367.207.1-snow2 (VERSION file)
here = os.path.dirname(os.path.abspath(__file__))
problems = []      # required patch sites not found: the app would not work on 10.6
app = os.path.join(outdir, 'Chromium.app')
if os.path.exists(app):
    sys.exit('remove %s first (deletion is off in this folder; use a new out dir)' % app)
os.makedirs(outdir, exist_ok=True)
shutil.copytree(src, app, symlinks=True, ignore=shutil.ignore_patterns('._*', '_CodeSignature'))
C = os.path.join(app, 'Contents')

# Chromium's updater helper (installed with SMJobBless as a root launchd daemon when the user asks
# for automatic updates for all users). There is no Chromium updater for this app and 10.6 could
# not install it (the app is unsigned, Info.plist has no SMPrivilegedExecutables): it is dead
# weight that runs as root if it ever runs, so it is not shipped.
for helper in glob.glob(os.path.join(C, 'Library', 'LaunchServices', '*UpdaterPrivilegedHelper*')):
    os.remove(helper)
    print('removed', os.path.relpath(helper, C))

# 10.6 compatibility versions
sl_compat = {}
for f in glob.glob(sl + '/*'):
    try:
        m = MachO(f)
        for cmd, off, size in m.cmds:
            if cmd == 0xd: sl_compat[m.install_name] = struct.unpack('<I', m.d[off+20:off+24])[0]
    except Exception: pass

# What binds to libsnow, derived from the gap report of this build:
#  - every non-weak import 10.6 lacks (gap.py 'HARD'; verify_app.py fails if libsnow lacks one);
#  - every weak import 10.6 lacks that libsnow exports: Chromium uses some without a null check
#    (124: kCGColorSpaceExtendedSRGB & co. and IOSurfaceSetPurgeable in the GPU compositor;
#    127 adds aligned_alloc in Dawn and kSecAttrAccessible in the passkey enclave code), and
#    where libsnow implements one it is meant to be used;
#  - the 10.6 functions libsnow wraps (below).
gap = json.load(open(gapj))
snow_exports = set(MachO(libsnow).exports())
redirect = {g['sym'] for g in gap if g['kind'] == 'HARD'}
redirect |= {g['sym'] for g in gap if g['kind'] != 'HARD' and g['sym'] in snow_exports}
redirect.update({'_posix_spawnattr_setflags', '_syscall',
                 # POSIX_SPAWN_CLOEXEC_DEFAULT emulation: children get only the descriptors
                 # Chromium names (libc.c), not every descriptor of the browser
                 '_posix_spawn', '_posix_spawnp', '_mach_error_string', '_fileport_makeport', '_fileport_makefd',
                 # Mojo's out-of-line message data: private pages, not copy-on-write (machmsg.c)
                 '_mach_msg',
                 # 10.6 CoreAudio answers 'who?' for global-scope stream lists; libsnow fixes it
                 '_AudioObjectGetPropertyData', '_AudioObjectGetPropertyDataSize', '_AudioObjectHasProperty',
                 # 10.6 libsandbox: compile with 10.6 substitutions, 4-field profile for apply
                 '_sandbox_compile_string', '_sandbox_apply',
                 # 10.6 sandbox_set_param overruns its array (realloc in bytes, not pointers)
                 '_sandbox_create_params', '_sandbox_set_param', '_sandbox_free_params',
                 # colour emoji: the bundled font reports colour glyphs and its bitmaps' bounds (emoji.c)
                 '_CTFontGetSymbolicTraits', '_CTFontGetBoundingRectsForGlyphs'})
print('build %s (Chromium %s): %d symbols bind to libsnow' % (build, binfo['chromium'], len(redirect)))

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
nsig = 0
fw_bin = os.path.join(fw, 'Chromium Framework')
found = {'avail': [], 'angle': [], 'gs_tsd': 0, 'hsts': [], 'features': [], 'gles_dlsym': False}
for p in sorted(machos):
    rel = os.path.relpath(snow_dst, os.path.dirname(os.path.realpath(p)))
    # ANGLE (libGLESv2) loads OpenGL's functions with dlsym; libsnow's dlsym hands it a
    # glReadPixels that works around 10.6 dropping reads of IOSurface textures (glreadback.c)
    extra = {'_dlsym'} if os.path.basename(p) == 'libGLESv2.dylib' else set()
    try:
        for line in patch(p, '@loader_path/' + rel, redirect | extra, sl_compat):
            print('%-28s %s' % (os.path.basename(p)[:28], line))
    except Exception as e:
        print('%-28s SKIPPED: %s' % (os.path.basename(p)[:28], e))
    n = len(fix_gs(p))
    if n: print('%-28s fixed %d inlined %%gs TSD reads for 10.6' % (os.path.basename(p)[:28], n))
    if os.path.realpath(p) == os.path.realpath(fw_bin): found['gs_tsd'] = n
    for name in fix_avail(p):
        print('%-28s check patched: %s' % (os.path.basename(p)[:28], name[:70]))
        found['avail'].append(name)
    for name in fix_dnd(p):
        print('%-28s drag and drop: %s' % (os.path.basename(p)[:28], name))
    for name in fix_hsts(p):
        print('%-28s HSTS preload: %s' % (os.path.basename(p)[:28], name))
        found['hsts'].append(name)
    for name in fix_feat(p):
        print('%-28s feature: %s' % (os.path.basename(p)[:28], name))
        found['features'].append(name)
    # every patch above breaks the signature; an app that fails its signature check can't
    # add keychain items on 10.6 (no Safe Storage key: "Encryption is not available")
    if strip_sig(p): nsig += 1
    if os.path.basename(p) == 'libGLESv2.dylib':
        found['gles_dlsym'] = any(sym == '_dlsym' and lib.endswith('/libsnow.dylib') for lib, sym, _ in MachO(p).imports())
        for what in fix_angle(p):
            print('%-28s ANGLE on OpenGL 2.1: %s' % (os.path.basename(p), what))
            found['angle'].append(what)

print('signatures removed from %d binaries' % nsig)

# Every patch site is found by symbol + pattern; check they all were, and compare with what
# builds.py recorded for this build.
for want in ('GetBoundsForTabStripRegion', '10.10 in _ChromeMain', '10.8 in _ChromeMain', 'RemoteLayerAPISupported',
             'base::LaunchProcess (POSIX_SPAWN_CLOEXEC_DEFAULT)'):
    if not any(want in x for x in found['avail']):
        problems.append('availability/return patch not found: ' + want)
if not found['gles_dlsym']:
    problems.append("libGLESv2's dlsym not bound to libsnow: canvases would print as stale memory in GPU mode (glreadback.c)")
if not found['hsts']:
    problems.append('HSTS preload patch not found (fix_hsts.py): http:// to preloaded sites would not be upgraded')
for want in ('3.2 Core profile', 'fragment uniform limit'):
    if not any(want in x for x in found['angle']):
        problems.append('ANGLE patch not found: ' + want + ' (GPU mode would fail; software mode still works)')
# The %gs TSD fix is a pattern over all of __text, not anchored to functions: a different count
# means it matched something it shouldn't, or missed a read that would crash. Stop either way.
if 'gs_tsd' in expect and found['gs_tsd'] != expect['gs_tsd']:
    problems.append('%d %%gs TSD reads patched in the framework, %d expected: check fix_gs_tsd.py'
                    % (found['gs_tsd'], expect['gs_tsd']))
if not any('SystemNotifications' in x for x in found['features']):
    print('WARNING: SystemNotifications feature not found: web notifications will not appear (see fix_features.py)')
offsets = find_offsets(fw_bin)
for k, v in offsets.items():
    print('%-28s %s = %s' % ('Chromium Framework', k, hex(v) if v is not None else 'NOT FOUND'))
    if v is None:
        print('WARNING: %s not found: dragging the window by the tab strip is off' % k)
    elif k in expect and v != expect[k]:
        print('WARNING: %s is %#x, builds.py expects %#x for %s' % (k, v, expect[k], build))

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
        # read by libsnow/titlebar.c (0 = unknown: no dragging by the tab strip)
        d['SnowWindowHostOffset'] = offsets['host_offset'] or 0
        d['SnowDraggableSlot'] = offsets['draggable_slot'] or 0
        d['SnowChromiumLegacyBuild'] = build
        # shown by the Finder's Get Info (10.6 reads CFBundleGetInfoString)
        d['SnowVersion'] = release
        d['CFBundleGetInfoString'] = ('Chromium Snow %s: Chromium Legacy %s for Mac OS X 10.6. '
                                      'Credits and licences: Resources/CREDITS.txt, chrome://credits' % (release, build))
    with open(pl, 'wb') as fh: plistlib.dump(d, fh, fmt=plistlib.FMT_XML)

# Emoji: 10.6 has no emoji font; libsnow registers this one at start and draws its colour
# bitmaps (emoji.c). The font is Noto Color Emoji's cmap/GSUB/metrics with Noto Emoji's outlines,
# the bitmaps a separate file (color_emoji.py). The font is static: 10.6's FontParser crashes
# copying a font with variations (see static_font.py).
if emoji_dir and os.path.exists(os.path.join(emoji_dir, 'NotoColorEmoji.ttf')):
    dst = os.path.join(fw, 'Resources', 'snow-emoji')
    os.makedirs(dst, exist_ok=True)
    # (only the black-and-white font's outlines are used: its variation tables don't matter)
    make_color_emoji(os.path.join(emoji_dir, 'NotoColorEmoji.ttf'), os.path.join(emoji_dir, 'NotoEmoji.ttf'), dst)
    # both fonts come from googlefonts/noto-emoji with the same OFL text (Copyright 2013 Google LLC)
    shutil.copy2(os.path.join(emoji_dir, 'OFL.txt'), os.path.join(dst, 'OFL.txt'))
    # Noto Color Emoji's own copy (fonts/LICENSE in googlefonts/noto-emoji): the same OFL 1.1
    if os.path.exists(os.path.join(emoji_dir, 'OFL-NotoColorEmoji.txt')):
        shutil.copy2(os.path.join(emoji_dir, 'OFL-NotoColorEmoji.txt'), os.path.join(dst, 'OFL-NotoColorEmoji.txt'))
    else:
        print('WARNING: OFL-NotoColorEmoji.txt missing: the colour font\'s licence file is not shipped')
else:
    print('WARNING: no emoji font given: pages will show empty boxes for emoji on 10.6')

# Credits and licences (Chromium, Chromium Legacy, this project, the emoji fonts); Chromium's
# third-party notices are chrome://credits, inside resources.pak
shutil.copy2(os.path.join(here, '..', 'CREDITS.txt'), os.path.join(C, 'Resources', 'CREDITS.txt'))

# YouTube: prefer H.264 (cheap to decode in software) over VP9/AV1
ext_src = os.path.join(here, '..', 'extensions', 'youtube-h264')
shutil.copytree(ext_src, os.path.join(C, 'Resources', 'snow-youtube-h264'), dirs_exist_ok=True,
                ignore=shutil.ignore_patterns('._*'))

# launcher: flags 10.6 needs, plus a log for debugging
launcher = os.path.join(C, 'MacOS', 'Chromium-Snow')
with open(launcher, 'w') as fh:
    fh.write('''#!/bin/sh
# Chromium Snow %(release)s: Chromium for Mac OS X 10.6 (chromium-legacy-snow).
# Starts the real browser with the flags Snow Leopard needs and logs to
# ~/Library/Logs/ChromiumSnow.log.
# Pages are drawn and composited on the graphics card, through ANGLE's OpenGL backend on
# 10.6's OpenGL 2.1 (WebGL 1 only). To composite in software instead (WebGL 1 and 2 through
# SwiftShader), set CHROMIUM_SNOW_GPU=0 or run
#   defaults write org.chromium.Chromium SnowGPU -bool NO
# Multi-process and sandboxed: libsnow emulates the fileports Mojo uses to pass files between
# processes and adapts Chromium's Seatbelt profiles to 10.6's sandbox compiler.
# Environment knobs (export before launching, or set in CHROMIUM_SNOW_FLAGS):
#  CHROMIUM_SNOW_FLAGS=--no-sandbox      run without the sandbox
#  CHROMIUM_SNOW_FLAGS=--single-process  everything in one process (no fileports needed)
#  SNOW_SANDBOX_AUDIO=0      run the audio service unsandboxed (if an audio driver needs it)
#  SNOW_CLASSIC_TITLEBAR=1   keep the 10.6 title bar above the tab strip
DIR="$(cd "$(dirname "$0")" && pwd)"
LOG="$HOME/Library/Logs/ChromiumSnow.log"
# The log can name pages and files: readable by this user only.
( umask 077; touch "$LOG" ); chmod 600 "$LOG" 2>/dev/null
echo "=== $(date) === Chromium Snow %(release)s" >> "$LOG"
# (Chromium Legacy adds the software switches itself below 10.10; fix_availability.py turns
# that off so that the choice is made here.)
# GPU: --ignore-gpu-blocklist because Chromium's list knows nothing this old. Decoded video
# frames go to the card in IOSurfaces (NV12), which needs GL_ARB_texture_rg; if video is black
# on a card whose driver lacks it, add --disable-gpu-memory-buffer-video-frames to
# CHROMIUM_SNOW_FLAGS.
# --snow-version does nothing in Chromium: it shows the release on chrome://version (Command Line).
SOFT="--disable-gpu --disable-gpu-compositing --use-gl=angle --use-angle=swiftshader-webgl"
GPU="--use-gl=angle --use-angle=gl --ignore-gpu-blocklist"
[ "$(defaults read org.chromium.Chromium SnowGPU 2>/dev/null)" = 0 ] && GPU="$SOFT"
[ "$CHROMIUM_SNOW_GPU" = 0 ] && GPU="$SOFT"
[ "$CHROMIUM_SNOW_GPU" = 1 ] && GPU="--use-gl=angle --use-angle=gl --ignore-gpu-blocklist"
# YouTube in H.264 rather than VP9/AV1 (much cheaper without hardware decoding);
# CHROMIUM_SNOW_YT_VP9=1 turns this off.
EXT="--load-extension=$DIR/../Resources/snow-youtube-h264"
[ "$CHROMIUM_SNOW_YT_VP9" = 1 ] && EXT="--no-default-browser-check"
exec "$DIR/Chromium" --snow-version=%(release)s $GPU "$EXT" --enable-logging=stderr --v=0 $CHROMIUM_SNOW_FLAGS "$@" >> "$LOG" 2>&1
''' % {'release': release})
os.chmod(launcher, 0o755)
# next to the app (and in the .tar.gz and disk image): Read Me.txt, Credits and Licences.txt
release_files.write(outdir, build)
if problems:
    for x in problems: print('ERROR:', x)
    sys.exit('%s built, but %d required patch site(s) were not found in %s' % (app, len(problems), build))
print('app ready:', app)
