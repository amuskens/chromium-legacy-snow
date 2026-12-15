#!/usr/bin/env python3
"""Rewrite inlined thread-specific-data reads for Mac OS X 10.6.

Code built for 10.7+ inlines pthread_getspecific() as  movq %gs:(,%reg,8), %reg  because %gs
points at TSD slot 0 there. On 10.6 the TSD array starts at %gs:0x60 (see 10.6's
pthread_getspecific: movq %gs:0x60(,%rdi,8),%rax). The disp32 of each such instruction is
patched from 0 to 0x60 (same length). Only __TEXT,__text is scanned.
usage: fix_gs_tsd.py <macho> [--dry]"""
import re, struct, sys
from macho import MachO, read_file

TSD_OFFSET_10_6 = 0x60
# gs prefix, REX.W(+R/X), mov r64,r/m64, modrm mod=00 rm=100 (SIB), SIB scale=8 base=101 (none), disp32=0
PAT = re.compile(rb'\x65([\x48-\x4f])\x8b([\x04\x0c\x14\x1c\x24\x2c\x34\x3c])([\xc5\xcd\xd5\xdd\xe5\xed\xf5\xfd])\x00\x00\x00\x00')

def text_range(m):
    for cmd, off, size in m.cmds:
        if cmd != 0x19: continue
        n = struct.unpack('<I', m.d[off+64:off+68])[0]
        for k in range(n):
            so = off + 72 + 80*k
            if m.d[so:so+16].rstrip(b'\0') == b'__text':
                addr, sz = struct.unpack('<QQ', m.d[so+32:so+48])
                fo = struct.unpack('<I', m.d[so+48:so+52])[0]
                return fo, fo + sz, addr
    return None

def fix(path, dry=False):
    m = MachO(path)
    r = text_range(m)
    if not r: return []
    lo, hi, addr = r
    d = bytearray(read_file(path))
    hits = []
    for mt in PAT.finditer(d, lo, hi):
        hits.append(addr + (mt.start() - lo))
        if not dry:
            struct.pack_into('<I', d, mt.start() + 5, TSD_OFFSET_10_6)
    if hits and not dry:
        open(path, 'wb').write(d)
    return hits

if __name__ == '__main__':
    for a in fix(sys.argv[1], '--dry' in sys.argv): print(hex(a))
