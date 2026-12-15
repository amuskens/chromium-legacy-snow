#!/usr/bin/env python3
"""Wrap a file as MacBinary II (data fork only) so the Wrightly bridge can push it.
usage: macbinary.py <in> <out.bin> [TYPE] [CREA]"""
import sys, struct, binascii

def crc16_xmodem(data):
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else crc << 1
            crc &= 0xffff
    return crc

def wrap(path, out, ftype=b'BINA', creator=b'????', name=None):
    data = open(path, 'rb').read()
    name = (name or path.split('/')[-1]).encode('mac_roman', 'replace')[:63]
    h = bytearray(128)
    h[1] = len(name); h[2:2+len(name)] = name
    h[65:69] = ftype; h[69:73] = creator
    struct.pack_into('>I', h, 83, len(data))   # data fork length
    struct.pack_into('>I', h, 87, 0)           # resource fork length
    t = 2082844800 + 1765800000                 # some date (Mac epoch)
    struct.pack_into('>II', h, 91, t, t)
    h[122] = 129; h[123] = 129                  # MacBinary II version / min version
    struct.pack_into('>H', h, 124, crc16_xmodem(bytes(h[:124])))
    pad = (-len(data)) % 128
    open(out, 'wb').write(bytes(h) + data + b'\0' * pad)

if __name__ == '__main__':
    a = sys.argv
    wrap(a[1], a[2], (a[3] if len(a) > 3 else 'BINA').encode(), (a[4] if len(a) > 4 else '????').encode())
