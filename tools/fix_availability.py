#!/usr/bin/env python3
"""Turn selected @available(macOS 10.10, *) checks in Chromium into 'true' for Mac OS X 10.6.

Chromium Legacy guards some 10.10-only behaviour with __isPlatformVersionAtLeast(macOS, 10, 10).
Where libsnow emulates the feature on 10.6, the guard has to pass. Only the functions listed
in SITES are touched: in each, the call
    mov $1,%edi; mov $10,%esi; mov $<minor>,%edx; xor %ecx,%ecx; call ___isPlatformVersionAtLeast
has its 5-byte call replaced by  mov $1,%eax  (same length).

SITES
  BrowserNonClientFrameViewMac::GetBoundsForTabStripRegion  10.10: leave room for the traffic
      lights at the leading edge of the tab strip (libsnow/titlebar.c puts them there).
  ChromeMain  Chromium Legacy appends --disable-gpu-compositing below 10.10 and
      --use-gl=angle --use-angle=swiftshader-webgl below 10.8, after the user's switches, so
      the GPU could never be turned on. Both checks pass; the launcher (make_app.py) passes
      the same switches unless CHROMIUM_SNOW_GPU=1. Only the first 10.8 check in ChromeMain is
      touched: the second one guards SetUpMissingMethods(), which 10.6 still needs.
  base::LaunchProcess  Chromium Legacy asks for POSIX_SPAWN_CLOEXEC_DEFAULT only from 10.8 on
      (flags = @available(macOS 10.8) ? POSIX_SPAWN_CLOEXEC_DEFAULT : 0), so on 10.6 every
      child process (renderers, GPU, utilities) inherited every descriptor of the browser,
      including the profile's databases, past the sandbox. The check passes; libsnow's
      posix_spawnattr_setflags emulates the flag on 10.6 (shim/src/libc.c). Only the first
      10.8 check in the function is touched (the one that computes the flags).

RETURNS: functions made to return a constant (xor %eax,%eax; ret)
  ui::RemoteLayerAPISupported -> false. With it true, the GPU process puts its layer tree in a
      CAContext made with contextWithCGSConnection:options: and the browser shows it with a
      CALayerHost. 10.6 has both classes, but its window server doesn't host another
      process's context: the window stays empty. With it false Chromium sends each frame as an
      IOSurface and the browser sets it as a CALayer's contents, which 10.6 does display.
Sites are found by function symbol and the call pattern inside the function, so they follow the
build (same in 124 and 127). usage: fix_availability.py <Chromium Framework> [--dry]"""
import struct, sys
from macho import MachO, read_file
from fix_gs_tsd import text_range

LAUNCH_PROCESS = ('__ZN4base13LaunchProcessERKNSt4__Cr6vectorINS0_12basic_stringIcNS0_11char_traitsIcEENS0_9'
                  'allocatorIcEEEENS5_IS7_EEEERKNS_13LaunchOptionsE')
SITES = [('__ZNK28BrowserNonClientFrameViewMac26GetBoundsForTabStripRegionERKN3gfx4SizeE', 10),
         ('_ChromeMain', 10), ('_ChromeMain', 8), (LAUNCH_PROCESS, 8)]
MOV_EAX_1 = b'\xb8\x01\x00\x00\x00'
RETURNS = [('__ZN2ui23RemoteLayerAPISupportedEv', 0)]
RET_0 = b'\x31\xc0\xc3'

def symbols(m, wanted):
    out = {}
    if not m.symtab: return out
    symoff, nsyms, stroff, strsize = m.symtab
    names = {w.encode() for w in wanted}
    for k in range(nsyms):
        strx, ntype, sect, desc, val = struct.unpack('<IBBHQ', m.d[symoff+16*k: symoff+16*k+16])
        if ntype & 0xe0 or (ntype & 0x0e) != 0x0e: continue
        end = m.d.index(b'\0', stroff + strx)
        name = bytes(m.d[stroff + strx:end])
        if name in names: out[name.decode()] = val
    return out

def fix(path, dry=False):
    m = MachO(path)
    r = text_range(m)
    syms = symbols(m, [s for s, _ in SITES + RETURNS])
    if not r or not syms: return []
    lo, hi, addr = r
    d = bytearray(read_file(path))
    done = []
    for name, minor in SITES:
        if name not in syms: continue
        fo = lo + (syms[name] - addr)
        pat = b'\xbf\x01\x00\x00\x00\xbe\x0a\x00\x00\x00\xba' + struct.pack('<I', minor) + b'\x31\xc9'
        i = d.find(pat, fo, fo + 0x400)
        if i < 0: continue
        call = i + len(pat)
        label = 'base::LaunchProcess (POSIX_SPAWN_CLOEXEC_DEFAULT)' if name == LAUNCH_PROCESS else name
        if d[call] == 0xe8:
            if not dry: d[call:call+5] = MOV_EAX_1
            done.append('10.%d in %s' % (minor, label))
        elif d[call:call+5] == MOV_EAX_1:
            done.append('10.%d in %s (already)' % (minor, label))
    for name, value in RETURNS:
        if name not in syms: continue
        fo = lo + (syms[name] - addr)
        if d[fo:fo+3] == RET_0: done.append('returns %d: %s (already)' % (value, name))
        elif d[fo] == 0x55:                       # push %rbp: the unpatched prologue
            if not dry: d[fo:fo+3] = RET_0
            done.append('returns %d: %s' % (value, name))
    if done and not dry:
        open(path, 'wb').write(d)
    return done

if __name__ == '__main__':
    for n in fix(sys.argv[1], '--dry' in sys.argv): print('patched', n)
