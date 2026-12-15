#!/usr/bin/env python3
"""Minimal Mach-O reader for the Snow Leopard port.
Reads x86_64 slices: load commands, dylib deps, bind/lazy/weak imports, exports."""
import struct, sys

CPU_X86_64 = 0x01000007
LC = dict(SEGMENT_64=0x19, SYMTAB=0x2, DYSYMTAB=0xb, LOAD_DYLIB=0xc, ID_DYLIB=0xd,
          LOAD_WEAK_DYLIB=0x80000018, REEXPORT_DYLIB=0x8000001f, LAZY_LOAD_DYLIB=0x20,
          LOAD_UPWARD_DYLIB=0x80000023, DYLD_INFO=0x22, DYLD_INFO_ONLY=0x80000022,
          DYLD_CHAINED_FIXUPS=0x80000034, DYLD_EXPORTS_TRIE=0x80000033,
          VERSION_MIN_MACOSX=0x24, BUILD_VERSION=0x32, RPATH=0x8000001c, MAIN=0x80000028,
          SUB_UMBRELLA=0x13, SUB_LIBRARY=0x15, SUB_FRAMEWORK=0x12, CODE_SIGNATURE=0x1d)
LCNAME = {v: k for k, v in LC.items()}
DYLIB_CMDS = (LC['LOAD_DYLIB'], LC['LOAD_WEAK_DYLIB'], LC['REEXPORT_DYLIB'],
              LC['LAZY_LOAD_DYLIB'], LC['LOAD_UPWARD_DYLIB'])

def uleb(b, i):
    r = s = 0
    while True:
        x = b[i]; i += 1
        r |= (x & 0x7f) << s; s += 7
        if x < 0x80: return r, i

def sleb(b, i):
    r = s = 0
    while True:
        x = b[i]; i += 1
        r |= (x & 0x7f) << s; s += 7
        if x < 0x80:
            if x & 0x40: r -= 1 << s
            return r, i

def cstr(b, i):
    j = b.index(b'\0', i)
    return b[i:j].decode('utf-8', 'replace'), j + 1

def read_file(path, tries=20):
    # Some network/FUSE volumes briefly hide a file right after it is rewritten.
    import time
    for i in range(tries):
        try:
            with open(path, 'rb') as f: return f.read()
        except FileNotFoundError:
            if i == tries - 1: raise
            time.sleep(0.5)

class MachO:
    def __init__(self, path):
        self.path = path
        data = read_file(path)
        magic = struct.unpack('>I', data[:4])[0]
        if magic in (0xcafebabe,):
            n = struct.unpack('>I', data[4:8])[0]
            off = None
            for k in range(n):
                cpu, sub, o, sz, al = struct.unpack('>5I', data[8 + 20*k: 28 + 20*k])
                if cpu == CPU_X86_64: off, size = o, sz
            if off is None: raise ValueError('no x86_64 slice')
            data = data[off:off+size]
        if struct.unpack('<I', data[:4])[0] != 0xfeedfacf:
            raise ValueError('not 64-bit Mach-O')
        self.d = data
        _, cpu, sub, self.filetype, ncmds, sizeofcmds, self.flags, _ = struct.unpack('<8I', data[:32])
        self.cmds = []; self.dylibs = []; self.install_name = None
        self.segs = []; self.dyld_info = None; self.symtab = None
        self.chained = None; self.exports_trie = None; self.minos = None; self.sdk = None
        self.reexports = []; self.sub_umbrellas = []; self.rpaths = []
        i = 32
        for _ in range(ncmds):
            cmd, size = struct.unpack('<2I', data[i:i+8])
            body = data[i:i+size]
            self.cmds.append((cmd, i, size))
            if cmd in DYLIB_CMDS or cmd == LC['ID_DYLIB']:
                noff, ts, cur, compat = struct.unpack('<4I', body[8:24])
                name = cstr(body, noff)[0]
                if cmd == LC['ID_DYLIB']: self.install_name = name
                else:
                    self.dylibs.append((name, LCNAME[cmd], cur, compat))
                    if cmd == LC['REEXPORT_DYLIB']: self.reexports.append(name)
            elif cmd == LC['SEGMENT_64']:
                segname = body[8:24].rstrip(b'\0').decode()
                vmaddr, vmsize, fileoff, filesize = struct.unpack('<4Q', body[24:56])
                self.segs.append((segname, vmaddr, vmsize, fileoff, filesize))
            elif cmd in (LC['DYLD_INFO'], LC['DYLD_INFO_ONLY']):
                self.dyld_info = struct.unpack('<10I', body[8:48])
            elif cmd == LC['SYMTAB']:
                self.symtab = struct.unpack('<4I', body[8:24])
            elif cmd == LC['DYLD_CHAINED_FIXUPS']:
                self.chained = struct.unpack('<2I', body[8:16])
            elif cmd == LC['DYLD_EXPORTS_TRIE']:
                self.exports_trie = struct.unpack('<2I', body[8:16])
            elif cmd == LC['VERSION_MIN_MACOSX']:
                v, s = struct.unpack('<2I', body[8:16]); self.minos = v; self.sdk = s
            elif cmd == LC['BUILD_VERSION']:
                plat, v, s = struct.unpack('<3I', body[8:20]); self.minos = v; self.sdk = s
            elif cmd == LC['SUB_UMBRELLA'] or cmd == LC['SUB_LIBRARY']:
                off = struct.unpack('<I', body[8:12])[0]
                self.sub_umbrellas.append(cstr(body, off)[0])
            elif cmd == LC['RPATH']:
                off = struct.unpack('<I', body[8:12])[0]
                self.rpaths.append(cstr(body, off)[0])
            i += size

    @staticmethod
    def ver(v):
        return '%d.%d.%d' % (v >> 16, (v >> 8) & 0xff, v & 0xff) if v is not None else '?'

    # ---- imports -------------------------------------------------------
    def _binds(self, off, size, lazy=False, weak=False):
        b = self.d[off:off+size]; i = 0
        ordinal = 0; sym = None; flags = 0; out = []
        while i < len(b):
            x = b[i]; i += 1
            op, imm = x & 0xf0, x & 0x0f
            if op == 0x00:
                if lazy: continue
                break
            elif op == 0x10: ordinal = imm
            elif op == 0x20: ordinal, i = uleb(b, i)
            elif op == 0x30: ordinal = -imm if imm else 0  # special (0, -1, -2)
            elif op == 0x40:
                flags = imm; sym, i = cstr(b, i)
            elif op == 0x50: pass  # type
            elif op == 0x60: _, i = sleb(b, i)  # addend
            elif op == 0x70: _, i = uleb(b, i)  # seg+offset
            elif op == 0x80: _, i = uleb(b, i)  # add addr
            elif op in (0x90, 0xB0):
                out.append((ordinal, sym, flags))
            elif op == 0xA0:
                out.append((ordinal, sym, flags)); _, i = uleb(b, i)
            elif op == 0xC0:
                out.append((ordinal, sym, flags)); _, i = uleb(b, i); _, i = uleb(b, i)
            else:
                raise ValueError('bad bind opcode %x' % x)
        return out

    def imports(self):
        """[(libname or special, symbol, weak_import)]"""
        res = set()
        if self.dyld_info:
            ro, rs, bo, bs, wo, ws, lo, ls, eo, es = self.dyld_info
            for o, s, lz in ((bo, bs, False), (lo, ls, True)):
                if s:
                    for ordn, sym, fl in self._binds(o, s, lazy=lz):
                        res.add((self._lib(ordn), sym, bool(fl & 1)))
        elif self.chained:
            res |= self._chained_imports()
        return sorted(res)

    def _lib(self, ordn):
        if ordn > 0: return self.dylibs[ordn-1][0]
        return {0: '<self>', -1: '<main>', -2: '<flat>'}.get(ordn, '<%d>' % ordn)

    def _chained_imports(self):
        off, size = self.chained
        h = self.d[off:off+size]
        ver, starts, imp_off, sym_off, cnt, fmt, symfmt = struct.unpack('<7I', h[:28])
        out = set()
        for k in range(cnt):
            if fmt == 1:
                v = struct.unpack('<I', h[imp_off+4*k: imp_off+4*k+4])[0]
                ordn = v & 0xff; weak = (v >> 8) & 1; no = v >> 9
            elif fmt == 2:
                v, add = struct.unpack('<Ii', h[imp_off+8*k: imp_off+8*k+8])
                ordn = v & 0xff; weak = (v >> 8) & 1; no = v >> 9
            else:
                v, add = struct.unpack('<QQ', h[imp_off+16*k: imp_off+16*k+16])
                ordn = v & 0xffff; weak = (v >> 16) & 1; no = v >> 32
            if ordn >= 0xf0 and fmt != 3: ordn -= 0x100
            sym = cstr(h, sym_off + no)[0]
            out.add((self._lib(ordn), sym, bool(weak)))
        return out

    # ---- exports -------------------------------------------------------
    def exports(self):
        """dict symbol -> None, or symbol -> (reexport_lib, imported_name)"""
        ex = {}
        trie = None
        if self.dyld_info and self.dyld_info[9]:
            trie = (self.dyld_info[8], self.dyld_info[9])
        elif self.exports_trie:
            trie = self.exports_trie
        if trie:
            b = self.d[trie[0]:trie[0]+trie[1]]
            stack = [(0, '')]
            seen = set()
            while stack:
                node, prefix = stack.pop()
                if node in seen: continue
                seen.add(node)
                tsize, i = uleb(b, node)
                if tsize:
                    j = i
                    flags, j = uleb(b, j)
                    if flags & 0x08:  # reexport
                        ordn, j = uleb(b, j)
                        name, j = cstr(b, j)
                        ex[prefix] = (self.dylibs[ordn-1][0] if 0 < ordn <= len(self.dylibs) else '?', name or prefix)
                    else:
                        ex[prefix] = None
                i += tsize
                n = b[i]; i += 1
                for _ in range(n):
                    edge, i = cstr(b, i)
                    child, i = uleb(b, i)
                    stack.append((child, prefix + edge))
        if self.symtab:
            symoff, nsyms, stroff, strsize = self.symtab
            for k in range(nsyms):
                strx, ntype, sect, desc, val = struct.unpack('<IBBHQ', self.d[symoff+16*k: symoff+16*k+16])
                if ntype & 0xe0: continue  # stab
                if (ntype & 0x01) and (ntype & 0x0e) in (0x0e, 0x02, 0x0a):  # N_EXT & (N_SECT|N_ABS|N_INDR)
                    name = cstr(self.d, stroff + strx)[0]
                    ex.setdefault(name, None)
        return ex

if __name__ == '__main__':
    m = MachO(sys.argv[1])
    print('filetype', m.filetype, 'minos', m.ver(m.minos), 'sdk', m.ver(m.sdk),
          'install_name', m.install_name, 'chained' if m.chained else 'dyld_info' if m.dyld_info else 'none')
    for d in m.dylibs: print('  dep', d[1], d[0], m.ver(d[2]))
    for r in m.rpaths: print('  rpath', r)
    for c, o, s in m.cmds: print('  lc', LCNAME.get(c, hex(c)))
