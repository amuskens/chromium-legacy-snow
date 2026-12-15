#!/usr/bin/env python3
"""Find the C++ layout libsnow's title bar needs, in a given Chromium Framework.

libsnow/titlebar.c asks Chromium whether a click in the tab strip may drag the window:
    host = *(bridge + host_offset)          remote_cocoa::NativeWidgetNSWindowBridge::host_
    host->vtable[draggable_slot / 8](host, &point, &result)
                                            mojom::NativeWidgetNSWindowHost::
                                            GetIsDraggableBackgroundAt(const gfx::Point&, bool*)
Both are found from symbols, so they follow the build:
  host_offset     NativeWidgetNSWindowBridge's constructor takes the host as its 3rd argument
                  (%rdx); it copies it to a callee-saved register and stores it at this+disp8.
  draggable_slot  the mojom interface's own vtable (__ZTV...NativeWidgetNSWindowHostE) holds the
                  default implementation of the synchronous GetIsDraggableBackgroundAt; its
                  index minus the two header words is the slot.
make_app.py writes them to the app's Info.plist (SnowWindowHostOffset, SnowDraggableSlot),
where libsnow reads them. usage: find_offsets.py <Chromium Framework>"""
import struct, sys
from macho import MachO
from fix_availability import symbols

CTOR = '__ZN12remote_cocoa26NativeWidgetNSWindowBridgeC2EyPNS_5mojom24NativeWidgetNSWindowHostEPNS_30NativeWidgetNSWindowHostHelperEPNS1_13TextInputHostE'
VTABLE = '__ZTVN12remote_cocoa5mojom24NativeWidgetNSWindowHostE'
METHOD = '__ZN12remote_cocoa5mojom24NativeWidgetNSWindowHost26GetIsDraggableBackgroundAtERKN3gfx5PointEPb'

def v2o(m, va):
    for name, vmaddr, vmsize, fileoff, filesize in m.segs:
        if vmaddr <= va < vmaddr + filesize: return va - vmaddr + fileoff
    return None

def host_offset(m, syms):
    if CTOR not in syms: return None
    fo = v2o(m, syms[CTOR]); code = m.d[fo:fo + 0x100]
    this = arg = None
    for i in range(len(code) - 3):
        if code[i] == 0x49 and code[i+1] == 0x89:          # mov %r64, %r8-r15
            modrm = code[i+2]
            if modrm >> 6 != 3: continue
            src, dst = (modrm >> 3) & 7, modrm & 7
            if src == 7 and this is None: this = dst       # mov %rdi, %r(8+dst)
            if src == 2 and arg is None: arg = dst         # mov %rdx, %r(8+dst)
    if this is None or arg is None: return None
    want = 0x40 | (arg << 3) | this                         # mov %r(8+arg), disp8(%r(8+this))
    for i in range(len(code) - 3):
        if code[i] == 0x4d and code[i+1] == 0x89 and code[i+2] == want and (this & 7) != 4:
            return code[i+3]
    return None

def draggable_slot(m, syms):
    if VTABLE not in syms or METHOD not in syms: return None
    fo = v2o(m, syms[VTABLE])
    for k in range(2, 200):
        if struct.unpack('<Q', m.d[fo + 8*k: fo + 8*k + 8])[0] == syms[METHOD]:
            return (k - 2) * 8
    return None

def find(path):
    m = MachO(path)
    syms = symbols(m, [CTOR, VTABLE, METHOD])
    return dict(host_offset=host_offset(m, syms), draggable_slot=draggable_slot(m, syms))

if __name__ == '__main__':
    for k, v in find(sys.argv[1]).items(): print(k, hex(v) if v is not None else 'NOT FOUND')
