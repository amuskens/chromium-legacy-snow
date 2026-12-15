#!/usr/bin/env python3
"""Remove the LC_CODE_SIGNATURE load command from a patched Mach-O.

Chromium Legacy's binaries are signed, and every patch we make (binds appended to
__LINKEDIT, inlined %gs reads, availability checks) breaks that signature. On 10.6 a process
whose signature doesn't verify can't create keychain items: Chromium's
SecKeychainAddGenericPassword for "Chromium Safe Storage" fails, OSCrypt has no key, and the
password manager reports "Encryption is not available". Without the load command the binary
is simply unsigned, which 10.6 accepts: the keychain identifies the app by its path.

The signature blob stays in the file (dyld ignores it); only the load command goes.
usage: strip_signature.py <Mach-O> [--dry]"""
import struct, sys
from macho import read_file

LC_CODE_SIGNATURE = 0x1d

def strip(path, dry=False):
    """-> True if a signature load command was removed"""
    d = bytearray(read_file(path))
    if struct.unpack('<I', d[:4])[0] != 0xfeedfacf: return False
    ncmds, sizeofcmds = struct.unpack('<II', d[16:24])
    off = 32
    for _ in range(ncmds):
        cmd, size = struct.unpack('<II', d[off:off+8])
        if cmd == LC_CODE_SIGNATURE:
            end = 32 + sizeofcmds
            d[off:end] = d[off+size:end] + b'\0' * size      # close the gap
            struct.pack_into('<II', d, 16, ncmds - 1, sizeofcmds - size)
            if not dry: open(path, 'wb').write(d)
            return True
        off += size
    return False

if __name__ == '__main__':
    print('removed' if strip(sys.argv[1], '--dry' in sys.argv) else 'no signature')
