#!/usr/bin/env python3
"""Let ANGLE's OpenGL (CGL) backend create a context on Mac OS X 10.6.

rx::DisplayCGL::initialize asks CGLChoosePixelFormat for
    kCGLPFAOpenGLProfile (0x63), kCGLOGLPVersion_3_2_Core (0x3200), kCGLPFAAllowOfflineRenderers, 0
The profile attribute is 10.7+, so on 10.6 the call fails and Chromium falls back to
software (SwiftShader). 10.6 has only OpenGL 2.1 (legacy), which ANGLE's GL backend can
drive for OpenGL ES 2 / WebGL 1 and GPU compositing. Every  movl $0x63 / $0x3200, <mem>  in
the attribute-building code is changed to store kCGLPFAAccelerated (0x49), a boolean
attribute, so a hardware renderer is still required. (The compiler stores the attributes
differently from build to build: to the vector's end pointer, or to a stack temporary first,
so the instructions are decoded rather than matched byte for byte.)

rx::nativegl_gl::GenerateCaps has a bug that only shows below OpenGL 4.1 without
GL_ARB_ES2_compatibility: it sets maxFragmentUniformVectors from
maxShaderUniformComponents[Fragment] / 4 before that value has been queried, so both end up 0
and every fragment shader with a uniform is rejected ("uniforms count exceeds
MAX_FRAGMENT_UNIFORM_VECTORS(0)"). The final clamp
    vectors = min(1024, vectors); components = min(vectors * 4, components)
is rewritten as  vectors = min(1024, components / 4); components = min(vectors * 4, components),
where components is the value read from the driver (still in %esi). The caps pointer lives in
whichever register the compiler chose (%r12 in 124, %rbx in 127): it is taken from the code.
usage: fix_angle_cgl.py <libGLESv2.dylib> [--dry]"""
import re, struct, sys
from macho import MachO, read_file
from fix_gs_tsd import text_range
from fix_availability import symbols

SYM = '__ZN2rx10DisplayCGL10initializeEPN3egl7DisplayE'
CAPS = '__ZN2rx11nativegl_gl12GenerateCapsEPKNS_11FunctionsGLERKN5angle10FeaturesGLEPN2gl4CapsEPNS8_14TextureCapsMapEPNS8_10ExtensionsEPNS8_11LimitationsEPNS8_7VersionEPNS_29MultiviewImplementationTypeGLEP26ShPixelLocalStorageOptions'
ACCEL = 0x49
PROFILE_IMMS = (0x63, 0x3200)

def movl_imm_stores(d, lo, hi):
    """(offset of imm32, imm) for each  [REX] c7 /0 <mem>, imm32  in d[lo:hi] (memory forms)"""
    out = []
    for i in range(lo, hi - 6):
        j = i + 1 if 0x40 <= d[i] <= 0x4f and d[i+1] == 0xc7 else i
        if d[j] != 0xc7 or (j != i and d[i] & 0x08): continue       # movl only (no REX.W)
        modrm = d[j+1]; mod, reg, rm = modrm >> 6, (modrm >> 3) & 7, modrm & 7
        if mod == 3 or reg != 0: continue
        n = 2
        if rm == 4:
            sib = d[j+2]; n += 1
            if mod == 0 and sib & 7 == 5: n += 4
        if mod == 0 and rm == 5: n += 4
        n += {0: 0, 1: 1, 2: 4}[mod]
        out.append((j + n, struct.unpack('<I', d[j+n:j+n+4])[0]))
    return out

def fix_profile(path, dry=False):
    m = MachO(path); r = text_range(m); syms = symbols(m, [SYM])
    if not r or SYM not in syms: return []
    d = bytearray(read_file(path))
    fo = r[0] + (syms[SYM] - r[2])
    stores = movl_imm_stores(d, fo, fo + 0x300)
    hits = [(at, imm) for at, imm in stores if imm in PROFILE_IMMS]
    if {imm for _, imm in hits} != set(PROFILE_IMMS):
        # already patched: no profile request left, at least two Accelerated stores
        return ['already'] if not hits and sum(1 for _, i in stores if i == ACCEL) >= 2 else []
    for at, imm in hits:
        struct.pack_into('<I', d, at, ACCEL)
    if not dry: open(path, 'wb').write(d)
    return ['%#x' % imm for _, imm in hits]

# vectors = min(0x400, caps->vectors); caps->vectors = vectors;
# components = min(vectors * 4, %esi); caps->components = components
STORE = rb'(\x41?\x89[\x88-\x8f]\x24?....)'    # mov %ecx, disp32(base)
CAPS_RE = re.compile(rb'(\x41?\x8b[\x80-\x87]\x24?(....))\x3d\x00\x04\x00\x00\x0f\x4c\xc8' + STORE +
                     rb'\xc1\xe1\x02\x39\xce\x0f\x4c\xce' + STORE, re.S)
CAPS_HEAD_NEW = bytes.fromhex('89f0' 'c1f802' '39c8' '0f4cc8')   # eax = esi >> 2; ecx = min(ecx, eax)
NOPS = {1: b'\x90', 2: b'\x66\x90', 3: b'\x0f\x1f\x00', 4: b'\x0f\x1f\x40\x00', 5: b'\x0f\x1f\x44\x00\x00'}

def nops(n):
    out = b''
    while n: k = min(n, 5); out += NOPS[k]; n -= k
    return out

def fix_caps(path, dry=False):
    m = MachO(path); r = text_range(m); syms = symbols(m, [CAPS])
    if not r or CAPS not in syms: return None
    d = bytearray(read_file(path)); fo = r[0] + (syms[CAPS] - r[2])
    for mt in CAPS_RE.finditer(d, fo, fo + 0x6000):
        load, vdisp, st1, st2 = mt.group(1), mt.group(2), mt.group(3), mt.group(4)
        if st1[-4:] != vdisp: continue                 # must store back to the same field
        new = CAPS_HEAD_NEW + st1 + b'\xc1\xe1\x02\x39\xce\x0f\x4c\xce' + st2
        new += nops(len(mt.group(0)) - len(new))
        if not dry: d[mt.start():mt.end()] = new; open(path, 'wb').write(d)
        return 'patched'
    if d.find(CAPS_HEAD_NEW, fo, fo + 0x6000) >= 0: return 'already'
    return None

def fix(path, dry=False):
    """-> list of what was (or already is) patched; empty if nothing matched"""
    out = []
    a = fix_profile(path, dry)
    if a: out.append('no 3.2 Core profile request (%s)' % ('already' if a == ['already'] else 'patched ' + ' '.join(a)))
    c = fix_caps(path, dry)
    if c: out.append('fragment uniform limit from the driver (%s)' % c)
    return out

if __name__ == '__main__':
    print(fix(sys.argv[1], '--dry' in sys.argv) or 'pattern not found')
