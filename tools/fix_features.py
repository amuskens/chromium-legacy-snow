#!/usr/bin/env python3
"""Change the default state of base::Features that can't work on 10.6.

A base::Feature is { const char* name; FeatureState default_state; } in __DATA. The struct
is found by its symbol (features::kSystemNotifications etc., non-external but in the symbol
table), its name pointer is checked against the expected string, and the state word is set.
Being a default, it can still be changed with --enable-features or in chrome://flags.

SystemNotifications (on: notifications go to the OS). On the Mac that means
UNUserNotificationCenter (10.14) or NSUserNotificationCenter (10.8); 10.6 has neither, so
web notifications were reported as shown and never appeared. Off, Chromium shows them with
its own message center (popups in the top-right corner of the screen).

usage: fix_features.py <Chromium Framework> [--dry]"""
import struct, sys
from macho import MachO, read_file
from fix_availability import symbols

# (symbol, feature name, wanted default state: 0 = disabled, 1 = enabled)
FEATURES = [('__ZN8features20kSystemNotificationsB15logically_constE', b'SystemNotifications', 0)]

def segments(m):
    out = []
    for cmd, off, size in m.cmds:
        if cmd == 0x19:
            vmaddr, vmsize, fileoff, filesize = struct.unpack('<QQQQ', m.d[off+24:off+56])
            out.append((vmaddr, vmsize, fileoff, filesize))
    return out

def file_offset(segs, addr):
    for vmaddr, vmsize, fileoff, filesize in segs:
        if vmaddr <= addr < vmaddr + filesize: return fileoff + (addr - vmaddr)
    return None

def fix(path, dry=False):
    m = MachO(path)
    syms = symbols(m, [s for s, _, _ in FEATURES])
    if not syms: return []
    segs = segments(m)
    d = bytearray(read_file(path))
    done, changed = [], False
    for sym, name, want in FEATURES:
        if sym not in syms: continue
        fo = file_offset(segs, syms[sym])
        if fo is None: continue
        ptr, state = struct.unpack('<QI', bytes(d[fo:fo+12]))
        so = file_offset(segs, ptr)
        if so is None or bytes(d[so:so+len(name)+1]) != name + b'\0' or state not in (0, 1): continue
        if state == want:
            done.append('%s default %s (already)' % (name.decode(), 'on' if want else 'off'))
            continue
        d[fo+8:fo+12] = struct.pack('<I', want)
        changed = True
        done.append('%s default %s' % (name.decode(), 'on' if want else 'off'))
    if changed and not dry:
        open(path, 'wb').write(d)
    return done

if __name__ == '__main__':
    for n in fix(sys.argv[1], '--dry' in sys.argv): print('patched', n)
