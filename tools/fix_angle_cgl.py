#!/usr/bin/env python3
"""Let ANGLE's OpenGL (CGL) backend create a context on Mac OS X 10.6.

rx::DisplayCGL::initialize asks CGLChoosePixelFormat for
    kCGLPFAOpenGLProfile (0x63), kCGLOGLPVersion_3_2_Core (0x3200), kCGLPFAAllowOfflineRenderers, 0
The profile attribute is 10.7+, so on 10.6 the call fails and Chromium falls back to
software (SwiftShader). 10.6 has only OpenGL 2.1 (legacy), which ANGLE's GL backend can
drive for OpenGL ES 2 / WebGL 1 and GPU compositing. The pair is replaced by two
kCGLPFAAccelerated (0x49) booleans, so a hardware renderer is still required.
usage: fix_angle_cgl.py <libGLESv2.dylib> [--dry]"""
import struct, sys
from macho import MachO, read_file
from fix_gs_tsd import text_range
from fix_availability import symbols

SYM = '__ZN2rx10DisplayCGL10initializeEPN3egl7DisplayE'
ACCEL = struct.pack('<I', 0x49)
PATTERNS = [  # (prefix, immediate) as emitted for this build
    (b'\xc7\x06', 0x63),                       # movl $0x63,(%rsi)
    (b'\xc7\x85\xa8\xfe\xff\xff', 0x3200),     # movl $0x3200,-0x158(%rbp)
    (b'\xc7\x00', 0x3200),                     # movl $0x3200,(%rax)
]

def fix(path, dry=False):
    m = MachO(path)
    r = text_range(m)
    syms = symbols(m, [SYM])
    if not r or SYM not in syms: return []
    lo, hi, addr = r
    d = bytearray(read_file(path))
    fo = lo + (syms[SYM] - addr)
    done = []
    for prefix, imm in PATTERNS:
        for new in (False, True):
            pat = prefix + struct.pack('<I', 0x49 if new else imm)
            i = d.find(pat, fo, fo + 0x300)
            if i >= 0:
                if not new and not dry: d[i + len(prefix):i + len(prefix) + 4] = ACCEL
                done.append('%#x %s' % (imm, 'already' if new else 'patched'))
                break
    if len(done) == 3 and not dry and any('patched' in x for x in done):
        open(path, 'wb').write(d)
    return done if len(done) == 3 else []

if __name__ == '__main__':
    print(fix(sys.argv[1], '--dry' in sys.argv) or 'pattern not found')
