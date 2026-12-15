#!/usr/bin/env python3
"""List Objective-C selectors a binary sends that it doesn't implement itself
and that no 10.6 system library mentions. usage: objcsel.py <binary> <10.6 lib dir>"""
import sys, glob, struct
from macho import MachO

def sections(m):
    out = {}
    for cmd, off, size in m.cmds:
        if cmd != 0x19: continue
        n = struct.unpack('<I', m.d[off+64:off+68])[0]
        for k in range(n):
            so = off + 72 + 80*k
            sect = m.d[so:so+16].rstrip(b'\0').decode()
            seg = m.d[so+16:so+32].rstrip(b'\0').decode()
            addr, size2 = struct.unpack('<QQ', m.d[so+32:so+48])
            fo = struct.unpack('<I', m.d[so+48:so+52])[0]
            out[(seg, sect)] = (addr, size2, fo)
    return out

def v2o(m, va):
    for name, vmaddr, vmsize, fileoff, filesize in m.segs:
        if vmaddr <= va < vmaddr + filesize: return va - vmaddr + fileoff
    return None

def cstr_at(m, va):
    o = v2o(m, va)
    if o is None: return None
    return m.d[o:m.d.index(b'\0', o)].decode('utf-8', 'replace')

def q(m, va):
    o = v2o(m, va)
    return struct.unpack('<Q', m.d[o:o+8])[0] if o is not None else 0

def methnames(m):
    s = set()
    for key, (addr, size, fo) in sections(m).items():
        if key[1] in ('__objc_methname', '__cstring'):
            for x in m.d[fo:fo+size].split(b'\0'):
                if x: s.add(x.decode('utf-8', 'replace'))
    return s

def method_list(m, va, out):
    if not va: return
    o = v2o(m, va)
    if o is None: return
    entsize, count = struct.unpack('<II', m.d[o:o+8])
    rel = entsize & 0x80000000
    entsize &= 0xfffc
    for k in range(count):
        e = o + 8 + entsize*k
        if rel:
            off = struct.unpack('<i', m.d[e:e+4])[0]
            out.add('<rel>')
        else:
            out.add(cstr_at(m, struct.unpack('<Q', m.d[e:e+8])[0]))

def defined(m):
    secs = sections(m); out = set()
    def cls(va, meta_too=True):
        if not va: return
        data = q(m, va + 32) & ~7
        if data: method_list(m, q(m, data + 32), out)
        if meta_too:
            isa = q(m, va)
            if isa: cls(isa, False)
    for key in (('__DATA', '__objc_classlist'), ('__DATA_CONST', '__objc_classlist')):
        if key in secs:
            addr, size, fo = secs[key]
            for k in range(size // 8):
                cls(struct.unpack('<Q', m.d[fo+8*k:fo+8*k+8])[0])
    for key in (('__DATA', '__objc_catlist'), ('__DATA_CONST', '__objc_catlist')):
        if key in secs:
            addr, size, fo = secs[key]
            for k in range(size // 8):
                c = struct.unpack('<Q', m.d[fo+8*k:fo+8*k+8])[0]
                method_list(m, q(m, c + 16), out); method_list(m, q(m, c + 24), out)
    # protocol method names (optional delegate methods implemented by others)
    return out

def selrefs(m):
    secs = sections(m); out = set()
    for key in (('__DATA', '__objc_selrefs'), ('__DATA_CONST', '__objc_selrefs')):
        if key in secs:
            addr, size, fo = secs[key]
            for k in range(size // 8):
                out.add(cstr_at(m, struct.unpack('<Q', m.d[fo+8*k:fo+8*k+8])[0]))
    return out

if __name__ == '__main__':
    m = MachO(sys.argv[1])
    sys_names = set()
    for f in glob.glob(sys.argv[2] + '/*'):
        try: sys_names |= methnames(MachO(f))
        except Exception: pass
    refs = selrefs(m); mine = defined(m)
    missing = sorted(r for r in refs if r and r not in mine and r not in sys_names)
    print('# selrefs %d, defined here %d, 10.6 names %d, unknown on 10.6: %d' % (len(refs), len(mine), len(sys_names), len(missing)))
    for s in missing: print(s)
