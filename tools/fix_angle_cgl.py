#!/usr/bin/env python3
"""Let ANGLE's OpenGL (CGL) backend create a context on Mac OS X 10.6.

rx::DisplayCGL::initialize asks CGLChoosePixelFormat for
    kCGLPFAOpenGLProfile (0x63), kCGLOGLPVersion_3_2_Core (0x3200), kCGLPFAAllowOfflineRenderers, 0
The profile attribute is 10.7+, so on 10.6 the call fails and Chromium falls back to
software (SwiftShader). 10.6 has only OpenGL 2.1 (legacy), which ANGLE's GL backend can
drive for OpenGL ES 2 / WebGL 1 and GPU compositing. The pair is replaced by two
kCGLPFAAccelerated (0x49) booleans, so a hardware renderer is still required.

rx::nativegl_gl::GenerateCaps has a bug that only shows below OpenGL 4.1 without
GL_ARB_ES2_compatibility: it sets maxFragmentUniformVectors from
maxShaderUniformComponents[Fragment] / 4 before that value has been queried, so both end up 0
and every fragment shader with a uniform is rejected ("uniforms count exceeds
MAX_FRAGMENT_UNIFORM_VECTORS(0)"). The final clamp
    vectors = min(1024, vectors); components = min(vectors * 4, components)
is rewritten as  vectors = min(1024, components / 4); components = min(vectors * 4, components),
where components is the value read from the driver (still in %esi).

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

CAPS = '__ZN2rx11nativegl_gl12GenerateCapsEPKNS_11FunctionsGLERKN5angle10FeaturesGLEPN2gl4CapsEPNS8_14TextureCapsMapEPNS8_10ExtensionsEPNS8_11LimitationsEPNS8_7VersionEPNS_29MultiviewImplementationTypeGLEP26ShPixelLocalStorageOptions'
# %ecx = 1024, %esi = maxShaderUniformComponents[Fragment], %r12 = caps (0x24c vectors, 0x1c0 components)
CAPS_OLD = bytes.fromhex('418b84244c020000' '3d00040000' '0f4cc8' '41898c244c020000'
                         'c1e102' '39ce' '0f4cce' '41898c24c0010000')
CAPS_NEW = bytes.fromhex('89f0' 'c1f802' '39c8' '0f4cc8' '41898c244c020000'   # eax = esi >> 2; ecx = min(ecx, eax)
                         'c1e102' '39ce' '0f4cce' '41898c24c0010000' '0f1f440000' '90')
assert len(CAPS_OLD) == len(CAPS_NEW) == 40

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
        sites = []
        for k in range(lo, hi - 7):
            if d[k] == 0x48 and d[k+1] == 0x8d and (d[k+2] & 0xc7) == 0x05 and \
               (k + 7 - lo + addr) + struct.unpack('<i', bytes(d[k+3:k+7]))[0] == va:
                # movl $imm32,0x1f(%rax) storing the last four characters, shortly after
                j = d.find(b'\xc7\x40\x1f' + (tail_old if state == 'patched' else tail_new), k, k + 0x60)
                if j < 0: return None
                sites.append(j + 3)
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
    if a: out.append('no 3.2 Core profile request (%s)' % ('already' if all('already' in x for x in a) else 'patched'))
    rg = fix_rg(path, dry)
    if rg: out.append('GL_EXT_texture_rg (R16F/RG16F requirement typo) (%s)' % rg)
    m = MachO(path); r = text_range(m); syms = symbols(m, [CAPS])
    if r and CAPS in syms:
        d = bytearray(read_file(path)); fo = r[0] + (syms[CAPS] - r[2])
        i = d.find(CAPS_OLD, fo, fo + 0x5000)
        if i >= 0:
            if not dry: d[i:i+40] = CAPS_NEW; open(path, 'wb').write(d)
            out.append('fragment uniform limit from the driver (patched)')
        elif d.find(CAPS_NEW, fo, fo + 0x5000) >= 0:
            out.append('fragment uniform limit from the driver (already)')
    return out

def fix_profile(path, dry=False):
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
