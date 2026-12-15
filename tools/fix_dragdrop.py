#!/usr/bin/env python3
"""Fix a crash in Chromium Legacy's drag-and-drop code.

ui::OSExchangeDataProviderMac::GetURLs calls
    ui::ClipboardUtil::URLsAndTitlesFromPasteboard(pboard, &urls, /*titles=*/nil)
and URLsAndTitlesFromPasteboard stores the titles without checking the pointer. Any drag
carrying a URL over the browser's own views (tab strip, toolbar: BrowserRootView::OnDragEntered
asks for the URLs) crashed the browser with a write to address 0.

In GetURLs the third argument is set with  xor %edx,%edx  (31 d2). It becomes
push %rsp; pop %rdx  (54 5a): titles then points at the lowest slot of GetURLs' own frame
(rbp-0x150), which holds an NSFastEnumerationState that GetURLs zeroes before its first use.
The store is an __autoreleasing one, so nothing is released through it.

usage: fix_dragdrop.py <Chromium Framework> [--dry]"""
import sys
from macho import MachO, read_file
from fix_gs_tsd import text_range
from fix_availability import symbols

GETURLS = '__ZNK2ui25OSExchangeDataProviderMac7GetURLsENS_19FilenameToURLPolicyE'
# mov %rax,%rdi; mov %r14,%rsi; xor %edx,%edx; call URLsAndTitlesFromPasteboard
PAT = b'\x48\x89\xc7\x4c\x89\xf6\x31\xd2\xe8'
NEW = b'\x48\x89\xc7\x4c\x89\xf6\x54\x5a\xe8'
FRAME = b'\x48\x81\xec\x28\x01\x00\x00'   # sub $0x128,%rsp: 5 pushes + 0x128 = rbp-0x150

def fix(path, dry=False):
    m = MachO(path)
    r = text_range(m)
    syms = symbols(m, [GETURLS])
    if not r or GETURLS not in syms: return []
    lo, hi, addr = r
    d = bytearray(read_file(path))
    fo = lo + (syms[GETURLS] - addr)
    if d.find(FRAME, fo, fo + 0x20) < 0: return []
    if d.find(NEW, fo, fo + 0x80) >= 0: return ['GetURLs titles pointer (already)']
    i = d.find(PAT, fo, fo + 0x80)
    if i < 0: return []
    if not dry:
        d[i:i + len(NEW)] = NEW
        open(path, 'wb').write(d)
    return ['GetURLs titles pointer']

if __name__ == '__main__':
    for n in fix(sys.argv[1], '--dry' in sys.argv): print('patched', n)
