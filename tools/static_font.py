#!/usr/bin/env python3
"""Make a static TrueType font from a variable one by dropping its variation tables.

The glyf/hmtx data of a variable font are its default instance, so without fvar, gvar and
the other variation tables it is an ordinary font with the default weight. 10.6 needs this:
its FontParser crashes copying a CGFont with variations (CFRetain on NULL in
TFPFont::TFPFont), which Skia does in SkCTFontCreateExactCopy, e.g. in the print compositor
when it writes a PDF.

usage: static_font.py <variable.ttf> <out.ttf>"""
import struct, sys

DROP = {b'fvar', b'gvar', b'avar', b'cvar', b'HVAR', b'VVAR', b'MVAR', b'STAT'}

def checksum(data):
    data += b'\0' * (-len(data) % 4)
    return sum(struct.unpack('>%dI' % (len(data) // 4), data)) & 0xffffffff

def make_static(src):
    version, num = struct.unpack('>IH', src[:6])
    if version not in (0x00010000, 0x74727565):
        raise ValueError('not a TrueType font')
    tables = {}
    for i in range(num):
        tag, _, off, length = struct.unpack('>4sIII', src[12 + 16*i: 28 + 16*i])
        if tag not in DROP: tables[tag] = bytearray(src[off:off+length])
    if b'head' not in tables: raise ValueError('no head table')
    tables[b'head'][8:12] = b'\0\0\0\0'                 # checkSumAdjustment, set below
    n = len(tables)
    es = n.bit_length() - 1
    sr = 16 << es
    out = bytearray(struct.pack('>IHHHH', version, n, sr, es, n * 16 - sr))
    off = 12 + 16 * n
    body = bytearray()
    for tag in sorted(tables):
        t = bytes(tables[tag])
        out += struct.pack('>4sIII', tag, checksum(t), off + len(body), len(t))
        body += t + b'\0' * (-len(t) % 4)
    out += body
    head = 12 + 16 * n + sum(len(tables[t]) + (-len(tables[t]) % 4) for t in sorted(tables) if t < b'head')
    struct.pack_into('>I', out, head + 8, (0xB1B0AFBA - checksum(bytes(out))) & 0xffffffff)
    return bytes(out)

if __name__ == '__main__':
    data = make_static(open(sys.argv[1], 'rb').read())
    with open(sys.argv[2], 'wb') as fh: fh.write(data)
