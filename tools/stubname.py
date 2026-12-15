#!/usr/bin/env python3
"""Map __stubs addresses to imported symbol names. usage: stubname.py <macho> <hexaddr>..."""
import sys, struct
from macho import MachO, cstr
m = MachO(sys.argv[1]); d = m.d
dys = [o for c, o, s in m.cmds if c == 0xb][0]
indoff, nind = struct.unpack('<II', d[dys+56:dys+64])
symoff, nsyms, stroff, strsize = m.symtab
table = {}
for cmd, off, size in m.cmds:
    if cmd != 0x19: continue
    for k in range(struct.unpack('<I', d[off+64:off+68])[0]):
        so = off + 72 + 80*k
        if d[so:so+16].rstrip(b'\0') == b'__stubs':
            addr, sz = struct.unpack('<QQ', d[so+32:so+48]); r1, r2 = struct.unpack('<II', d[so+68:so+76])
            for i in range(sz // r2):
                si = struct.unpack('<I', d[indoff+4*(r1+i):indoff+4*(r1+i)+4])[0]
                if si & 0xC0000000: continue
                table[addr + i*r2] = cstr(d, stroff + struct.unpack('<I', d[symoff+16*si:symoff+16*si+4])[0])[0]
for a in sys.argv[2:]: print(a, table.get(int(a, 16)))
