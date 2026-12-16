#!/usr/bin/env python3
"""Turn the static HSTS preload list back on.

net::TransportSecurityState::GetStaticSTSState starts with an inlined IsBuildTimely():
    if ((base::Time::Now() - base::GetBuildTime()).InDays() > 70) return false;
Chromium Legacy's last builds are from 2024, so the preload list (github.com, paypal.com,
all of .app/.dev, ...) was never consulted: http:// to a preloaded site went out in clear.

The check compiles to  cmp $0x45,%edx; jg <return false>  (83 fa 45, then 7f rel8 in 124,
0f 8f rel32 in 127). The jg becomes a NOP of the same length. Only the STS (HSTS) lookup is
changed: GetStaticPKPState (static pins) and Certificate Transparency keep their own
timeliness checks and stay off, since stale pins or a stale CT log list break sites.

usage: fix_hsts.py <Chromium Framework> [--dry]"""
import sys
from macho import MachO, read_file
from fix_gs_tsd import text_range
from fix_availability import symbols

STS = ('__ZNK3net22TransportSecurityState17GetStaticSTSStateERKNSt4__Cr12basic_string'
       'IcNS1_11char_traitsIcEENS1_9allocatorIcEEEEPNS0_8STSStateE')
CMP = b'\x83\xfa\x45'                                     # cmp $0x45,%edx (70 days)
NOP2, NOP6 = b'\x66\x90', b'\x66\x0f\x1f\x44\x00\x00'

def fix(path, dry=False):
    m = MachO(path)
    r = text_range(m)
    syms = symbols(m, [STS])
    if not r or STS not in syms: return []
    lo, hi, addr = r
    d = bytearray(read_file(path))
    fo = lo + (syms[STS] - addr)
    win = bytes(d[fo:fo + 0x100])
    i = win.find(CMP)
    if i < 0 or win.find(CMP, i + 1) >= 0: return []        # exactly one, near the start
    j = fo + i + 3
    if d[j] == 0x7f: n, nop = 2, NOP2
    elif d[j:j+2] == b'\x0f\x8f': n, nop = 6, NOP6
    elif d[j:j+2] == NOP2 or d[j:j+6] == NOP6: return ['GetStaticSTSState build-age check (already)']
    else: return []
    # the target must be the function's "return false" (xor %eax,%eax within a few bytes)
    rel = int.from_bytes(d[j+n-4 if n == 6 else j+1:j+n], 'little', signed=True)
    t = j + n + rel
    if b'\x31\xc0' not in bytes(d[t:t+8]): return []
    if not dry:
        d[j:j+n] = nop
        open(path, 'wb').write(d)
    return ['GetStaticSTSState build-age check']

if __name__ == '__main__':
    for n in fix(sys.argv[1], '--dry' in sys.argv): print('patched', n)
