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

ANGLE's desktop-GL format table (formatutilsgl.cpp) requires "GL_ARB_texture_rg ARB_texture_float"
for GL_R16F and GL_RG16F below OpenGL 3.0: the second name lacks its "GL_" prefix, so it never
matches and both formats count as unsupported. Since ANGLE exposes OES_texture_half_float, its
DetermineRGTextureSupport then also wants R16F/RG16F and GL_EXT_texture_rg is not exposed, although
10.6's drivers have GL_ARB_texture_rg. Without EXT_texture_rg Chromium has no format for the UV
plane of an NV12 video frame (GLFormatCaps gives GL_ZERO for RG8), Skia refuses the promise image
("Failed to create the yuv promise sk image") and IOSurface video frames are black. The compiler
inlined the 35-byte std::string: two 16-byte loads from the string plus "loat" as an immediate at
offset 31, in two places (R16F, RG16F). Both become "GL_ARB_texture_rg GL_ARB_texture_rg": the
float requirement is dropped. For GL_EXT_texture_rg that is harmless (ANGLE only asks about
R16F/RG16F once RGBA16F, i.e. GL_ARB_texture_float, works); a driver with texture_rg but without
texture_float would now advertise R16F/RG16F textures it can't make (the Radeon has both).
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

RG_OLD = b'GL_ARB_texture_rg ARB_texture_float\0'
RG_NEW = b'GL_ARB_texture_rg GL_ARB_texture_rg\0'
assert len(RG_OLD) == len(RG_NEW) == 36

def fix_rg(path, dry=False):
    """GL_EXT_texture_rg on OpenGL 2.1 (see above) -> 'patched', 'already' or None"""
    m = MachO(path); r = text_range(m)
    if not r: return None
    lo, hi, addr = r
    d = bytearray(read_file(path))
    for state, s in (('patched', RG_OLD), ('already', RG_NEW)):
        i = d.find(s)
        if i < 0: continue
        # __cstring is in __TEXT, so file offsets and addresses differ by the same amount as in __text
        va = i - lo + addr
        tail_old, tail_new = RG_OLD[31:35], RG_NEW[31:35]
        # Each copy of the string: movups from it (0f 10 /r, rip-relative, at the string and at
        # string+16), then movl $imm32,0x1f(%rax) with its last four characters. The lea of the
        # string's address can be far away (127), so the loads are the anchor.
        tail = tail_old if state == 'patched' else tail_new
        sites = set()
        for k in range(lo, hi - 7):
            if d[k] == 0x0f and d[k+1] == 0x10 and (d[k+2] & 0xc7) == 0x05 and \
               (k + 7 - lo + addr) + struct.unpack('<i', bytes(d[k+3:k+7]))[0] in (va, va + 16):
                j = d.find(b'\xc7\x40\x1f' + tail, k, k + 0x20)
                if j >= 0: sites.add(j + 3)
        if len(sites) != 2: return None
        if state == 'patched' and not dry:
            d[i:i+len(RG_NEW)] = RG_NEW
            for j in sites: d[j:j+4] = tail_new
            open(path, 'wb').write(d)
        return state
    return None

def fix(path, dry=False):
    """-> list of what was (or already is) patched; empty if nothing matched"""
    out = []
    a = fix_profile(path, dry)
    if a: out.append('no 3.2 Core profile request (%s)' % ('already' if a == ['already'] else 'patched ' + ' '.join(a)))
    c = fix_caps(path, dry)
    if c: out.append('fragment uniform limit from the driver (%s)' % c)
    rg = fix_rg(path, dry)
    if rg: out.append('GL_EXT_texture_rg (R16F/RG16F requirement typo) (%s)' % rg)
    return out

if __name__ == '__main__':
    print(fix(sys.argv[1], '--dry' in sys.argv) or 'pattern not found')
