#!/usr/bin/env python3
"""Patch a Chromium Legacy Mach-O so it can load on Mac OS X 10.6.

 * Load commands for frameworks that don't exist on 10.6 (CoreMedia, AVFoundation) are pointed
   at libsnow.dylib; otherwise a new LC_LOAD_DYLIB for libsnow is added (or a weak link to a
   framework 10.6 lacks is reused when there's no header room).
 * The regular bind stream is decoded and rewritten so chosen symbols bind to libsnow.
   Lazily bound ones are retargeted in place in the lazy-bind stream (same byte length), so the
   offsets baked into the stub helpers stay valid.
 * Compatibility versions 10.6 can't satisfy are lowered.
The new bind stream is appended to __LINKEDIT.
"""
import struct
from macho import MachO, uleb, sleb, cstr, LC, read_file

ABSENT_ON_10_6 = ('CoreMedia.framework', 'AVFoundation.framework')
REUSABLE_WEAK = ('Metal.framework', 'MetalKit.framework', 'VideoToolbox.framework', 'CoreML.framework',
                 'Vision.framework', 'ScreenCaptureKit.framework', 'UserNotifications.framework',
                 'UniformTypeIdentifiers.framework', 'GameController.framework', 'MediaPlayer.framework')

def enc_uleb(v):
    out = bytearray()
    while True:
        b = v & 0x7f; v >>= 7
        out.append(b | (0x80 if v else 0))
        if not v: return bytes(out)

def enc_sleb(v):
    out = bytearray()
    while True:
        b = v & 0x7f; v >>= 7
        done = (v == 0 and not b & 0x40) or (v == -1 and b & 0x40)
        out.append(b | (0 if done else 0x80))
        if done: return bytes(out)

def decode_binds(b, lazy=False):
    """-> list of dicts: seg, off, type, ord, sym, flags, addend"""
    recs = []; seg = off = 0; typ = 1; ordn = 0; sym = None; flags = 0; addend = 0; i = 0
    while i < len(b):
        x = b[i]; i += 1; op, imm = x & 0xf0, x & 0x0f
        def emit():
            recs.append(dict(seg=seg, off=off, type=typ, ord=ordn, sym=sym, flags=flags, addend=addend))
        if op == 0x00:
            if lazy: continue
            break
        elif op == 0x10: ordn = imm
        elif op == 0x20: ordn, i = uleb(b, i)
        elif op == 0x30: ordn = (imm | 0xf0) - 0x100 if imm else 0
        elif op == 0x40: flags = imm; sym, i = cstr(b, i)
        elif op == 0x50: typ = imm
        elif op == 0x60: addend, i = sleb(b, i)
        elif op == 0x70: seg = imm; off, i = uleb(b, i)
        elif op == 0x80: d, i = uleb(b, i); off = (off + d) & 0xffffffffffffffff
        elif op == 0x90: emit(); off += 8
        elif op == 0xA0: emit(); d, i = uleb(b, i); off = (off + 8 + d) & 0xffffffffffffffff
        elif op == 0xB0: emit(); off += 8 + imm * 8
        elif op == 0xC0:
            cnt, i = uleb(b, i); skip, i = uleb(b, i)
            for _ in range(cnt): emit(); off += 8 + skip
        else: raise ValueError('bind opcode %#x' % x)
    return recs

def encode_binds(recs):
    out = bytearray(); cur = dict(seg=None, off=None, type=None, ord=None, sym=None, flags=None, addend=0)
    for r in recs:
        if r['ord'] != cur['ord']:
            o = r['ord']
            if o <= 0: out.append(0x30 | (o & 0x0f))
            elif o < 16: out.append(0x10 | o)
            else: out += bytes([0x20]) + enc_uleb(o)
        if r['sym'] != cur['sym'] or r['flags'] != cur['flags']:
            out.append(0x40 | r['flags']); out += r['sym'].encode() + b'\0'
        if r['type'] != cur['type']: out.append(0x50 | r['type'])
        if r['addend'] != cur['addend']: out.append(0x60); out += enc_sleb(r['addend'])
        if r['seg'] != cur['seg'] or r['off'] != cur['off']:
            out.append(0x70 | r['seg']); out += enc_uleb(r['off'])
        out.append(0x90)
        cur = dict(r); cur['off'] = r['off'] + 8
    out.append(0x00)
    while len(out) % 8: out.append(0)
    return bytes(out)

def patch(path, snow_path, redirect, sl_compat=None, extra_retarget=()):
    """redirect: set of symbol names to bind to libsnow. sl_compat: install name -> compat version on 10.6."""
    m = MachO(path)
    d = bytearray(read_file(path))
    if struct.unpack('<I', d[:4])[0] != 0xfeedfacf: raise ValueError('expect thin x86_64')
    ncmds, sizeofcmds = struct.unpack('<II', d[16:24])
    dyl = []  # (ordinal, offset, cmd, name)
    for cmd, off, size in m.cmds:
        if cmd in (LC['LOAD_DYLIB'], LC['LOAD_WEAK_DYLIB'], LC['REEXPORT_DYLIB'], LC['LAZY_LOAD_DYLIB'], LC['LOAD_UPWARD_DYLIB']):
            noff = struct.unpack('<I', d[off+8:off+12])[0]
            dyl.append([len(dyl) + 1, off, size, cmd, cstr(d, off + noff)[0]])
    log = []

    def set_name(entry, name):
        ordn, off, size, cmd, old = entry
        noff = struct.unpack('<I', d[off+8:off+12])[0]
        room = size - noff
        nb = name.encode() + b'\0'
        if len(nb) > room: return False
        d[off+noff:off+size] = nb + b'\0' * (room - len(nb))
        struct.pack_into('<III', d, off + 12, 0, 0x10000, 0x10000)  # timestamp, cur 1.0, compat 1.0
        entry[4] = name
        return True

    snow_ord = None
    for e in dyl:                      # already patched: reuse the existing libsnow link
        if e[4].endswith('/libsnow.dylib'):
            snow_ord = snow_ord or e[0]
    for e in dyl:
        if any(a in e[4] for a in ABSENT_ON_10_6 + tuple(extra_retarget)):
            old = e[4]
            if set_name(e, snow_path):
                log.append('retarget %s -> libsnow (ordinal %d)' % (old.split('/')[-1], e[0]))
                if e[3] == LC['LOAD_WEAK_DYLIB']: struct.pack_into('<I', d, e[1], LC['LOAD_DYLIB'])
                snow_ord = snow_ord or e[0]
    if snow_ord is None:
        # first section offset = header room limit
        first = min(s for s in [struct.unpack('<I', d[so+48:so+52])[0]
                    for cmd, off, size in m.cmds if cmd == 0x19
                    for so in [off + 72 + 80*k for k in range(struct.unpack('<I', d[off+64:off+68])[0])]] if s)
        nb = snow_path.encode() + b'\0'
        csize = (24 + len(nb) + 7) & ~7
        at = 32 + sizeofcmds
        if at + csize <= first and len(dyl) + 1 < 16:
            cmdb = struct.pack('<IIIIII', LC['LOAD_DYLIB'], csize, 24, 0, 0x10000, 0x10000) + nb
            cmdb += b'\0' * (csize - len(cmdb))
            d[at:at+csize] = cmdb
            struct.pack_into('<II', d, 16, ncmds + 1, sizeofcmds + csize)
            snow_ord = len(dyl) + 1
            log.append('added LC_LOAD_DYLIB libsnow (ordinal %d)' % snow_ord)
        else:
            for e in dyl:
                if e[3] == LC['LOAD_WEAK_DYLIB'] and any(a in e[4] for a in REUSABLE_WEAK):
                    old = e[4]
                    if set_name(e, snow_path):
                        struct.pack_into('<I', d, e[1], LC['LOAD_DYLIB'])
                        snow_ord = e[0]
                        log.append('reused weak %s -> libsnow (ordinal %d)' % (old, snow_ord))
                        break
    if snow_ord is None: raise RuntimeError('%s: no room for libsnow load command' % path)

    # compatibility versions
    if sl_compat:
        for e in dyl:
            need = struct.unpack('<I', d[e[1]+20:e[1]+24])[0]
            have = sl_compat.get(e[4])
            if have is not None and need > have:
                struct.pack_into('<I', d, e[1]+20, have)
                log.append('compat %s %s -> %s' % (e[4].split('/')[-1], MachO.ver(need), MachO.ver(have)))

    # binds
    ro, rs, bo, bs, wo, ws, lo, ls, eo, es = m.dyld_info
    binds = decode_binds(bytes(d[bo:bo+bs])) if bs else []
    n_red = 0
    for r in binds:
        if r['sym'] in redirect and r['ord'] > 0 and r['ord'] != snow_ord:
            r['ord'] = snow_ord; n_red += 1
    # lazy binds: rewrite the ordinal in place (same byte length) so even RTLD_NOW / forced
    # binding resolves them in libsnow; stub helpers keep their offsets into this stream.
    n_lazy = 0; lb = d[lo:lo+ls]; i = 0; ord_pos = None; ord_len = 0
    while i < len(lb):
        x = lb[i]; op, imm = x & 0xf0, x & 0x0f
        if op == 0x10: ord_pos, ord_len = i, 1; i += 1
        elif op == 0x20:
            ord_pos = i; _, j = uleb(lb, i + 1); ord_len = j - i; i = j
        elif op == 0x30: ord_pos, ord_len = i, 1; i += 1
        elif op == 0x40:
            sym, j = cstr(lb, i + 1)
            if sym in redirect and ord_pos is not None and not (lb[ord_pos] & 0xf0 == 0x30):
                if ord_len == 1:
                    if snow_ord >= 16: raise RuntimeError('lazy ordinal %d does not fit for %s' % (snow_ord, sym))
                    lb[ord_pos] = 0x10 | snow_ord
                else:
                    n = ord_len - 1; v = snow_ord; enc = []
                    for k in range(n):
                        enc.append((v & 0x7f) | (0x80 if k < n - 1 else 0)); v >>= 7
                    if v: raise RuntimeError('lazy ordinal too big')
                    lb[ord_pos:ord_pos+ord_len] = bytes([0x20] + enc)
                n_lazy += 1
            i = j
        elif op == 0x50: i += 1
        elif op == 0x60: _, i = sleb(lb, i + 1)
        elif op == 0x70: _, i = uleb(lb, i + 1)
        elif op == 0x80: _, i = uleb(lb, i + 1)
        elif op in (0x00, 0x90, 0xB0): i += 1
        elif op == 0xA0: _, i = uleb(lb, i + 1)
        elif op == 0xC0: _, i = uleb(lb, i + 1); _, i = uleb(lb, i)
        else: raise ValueError('lazy opcode %#x' % x)
    d[lo:lo+ls] = lb
    newb = encode_binds(binds)
    # append to end of file, inside __LINKEDIT
    while len(d) % 16: d.append(0)
    new_off = len(d); d += newb
    for cmd, off, size in m.cmds:
        if cmd in (LC['DYLD_INFO'], LC['DYLD_INFO_ONLY']):
            struct.pack_into('<II', d, off + 16, new_off, len(newb))
        if cmd == LC['SEGMENT_64'] and d[off+8:off+24].rstrip(b'\0') == b'__LINKEDIT':
            vmaddr, vmsize, fileoff, filesize = struct.unpack('<4Q', d[off+24:off+56])
            filesize = len(d) - fileoff
            vmsize = (filesize + 0xfff) & ~0xfff
            struct.pack_into('<QQ', d, off + 32, vmsize, fileoff)
            struct.pack_into('<Q', d, off + 48, filesize)
    log.append('redirected %d binds + %d lazy binds to libsnow; bind stream %d -> %d bytes' % (n_red, n_lazy, bs, len(newb)))
    open(path, 'wb').write(d)
    return log

if __name__ == '__main__':
    import sys
    print(patch(sys.argv[1], sys.argv[2], set(sys.argv[3].split(','))))
