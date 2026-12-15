#!/usr/bin/env python3
"""Fix a crash in Chromium Legacy's drag-and-drop code.

ui::OSExchangeDataProviderMac::GetURLs calls
    ui::ClipboardUtil::URLsAndTitlesFromPasteboard(pboard, &urls, /*titles=*/nil)
and URLsAndTitlesFromPasteboard stores the titles without checking the pointer. Any drag
carrying a URL over the browser's own views (tab strip, toolbar: BrowserRootView::OnDragEntered
asks for the URLs) crashed the browser with a write to address 0.

In GetURLs the third argument is set with  xor %edx,%edx  (31 d2). It becomes
push %rsp; pop %rdx  (54 5a): titles then points at the lowest slot of GetURLs' own frame
(rbp-0x150 in 124, rbp-0x140 in 127), which holds an NSFastEnumerationState that GetURLs zeroes before its first use.
The store is an __autoreleasing one, so nothing is released through it.

usage: fix_dragdrop.py <Chromium Framework> [--dry]"""
import struct, sys
from macho import MachO, read_file
from fix_gs_tsd import text_range
from fix_availability import symbols

GETURLS = '__ZNK2ui25OSExchangeDataProviderMac7GetURLsENS_19FilenameToURLPolicyE'
# the call's argument setup ends  mov %rax,%rdi; [mov %r14,%rsi;] xor %edx,%edx; call
PATS = [b'\x48\x89\xc7\x4c\x89\xf6\x31\xd2\xe8',       # 124
        b'\x48\x89\xc7\x31\xd2\xe8']                       # 127 (urls via lea earlier)
XOR, PUSHPOP = b'\x31\xd2', b'\x54\x5a'
PUSHES = 0x28                                             # push %rbp + 5 callee-saved: rbp-0x28

def lowest_slot_zeroed(d, fo, call_end, disp):
    """the first use of rbp+disp after the call must zero it (NSFastEnumerationState):
    movaps %xmm,disp(%rbp)  or  lea disp(%rbp),%rbx; movaps %xmm,(%rbx)"""
    dp = struct.pack('<i', disp)
    i = d.find(dp, call_end, fo + 0x400)
    if i < 0: return False
    return d[i-3:i] == b'\x0f\x29\x85' or (d[i-3:i] == b'\x48\x8d\x9d' and d[i+4:i+7] == b'\x0f\x29\x03')

def fix(path, dry=False):
    m = MachO(path)
    r = text_range(m)
    syms = symbols(m, [GETURLS])
    if not r or GETURLS not in syms: return []
    lo, hi, addr = r
    d = bytearray(read_file(path))
    fo = lo + (syms[GETURLS] - addr)
    f = d.find(b'\x48\x81\xec', fo, fo + 0x20)              # sub $imm32,%rsp
    if f < 0: return []
    disp = -(PUSHES + struct.unpack('<I', bytes(d[f+3:f+7]))[0])   # what push %rsp; pop %rdx points at
    for pat in PATS:
        for state, p in (('', pat), (' (already)', pat.replace(XOR, PUSHPOP))):
            i = d.find(p, fo, fo + 0x80)
            if i < 0: continue
            if not lowest_slot_zeroed(d, fo, i + len(p) + 4, disp): return []
            if not state and not dry:
                j = i + p.index(XOR); d[j:j+2] = PUSHPOP
                open(path, 'wb').write(d)
            return ['GetURLs titles pointer' + state]
    return []

if __name__ == '__main__':
    for n in fix(sys.argv[1], '--dry' in sys.argv): print('patched', n)
