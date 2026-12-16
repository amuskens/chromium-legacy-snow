# gt.py - remote trackpad tests for chromium-legacy-snow on Mac OS X 10.6 (Python 2.6).
# Posts synthetic scroll / gesture events straight to one Chromium process (CGEventPostToPSN:
# nothing reaches other applications, the pointer is not moved) and reads the test page's
# state over DevTools.
#   gt.py <port> <pid> <test> ...
# Gesture events are built the way 10.6's window server describes them (CGS event type in
# field 55, gesture kind in field 110: 61 begin, 62 end, 8 magnify, 5 rotate, 16 swipe;
# amount in field 113, swipe direction bits in field 115).
import sys, os, json, time, ctypes, urllib2
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
os.environ.setdefault('CDP_PORT', sys.argv[1])
import cdp_lib
from AppKit import NSRunningApplication
import Quartz

AS = ctypes.cdll.LoadLibrary('/System/Library/Frameworks/ApplicationServices.framework/ApplicationServices')
class PSN(ctypes.Structure): _fields_ = [('hi', ctypes.c_uint32), ('lo', ctypes.c_uint32)]
class PT(ctypes.Structure): _fields_ = [('x', ctypes.c_double), ('y', ctypes.c_double)]
AS.CGEventCreateScrollWheelEvent.restype = ctypes.c_void_p
AS.CGEventCreateScrollWheelEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_int32, ctypes.c_int32]
AS.CGEventSetIntegerValueField.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_int64]
AS.CGEventSetDoubleValueField.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_double]
AS.CGEventSetLocation.argtypes = [ctypes.c_void_p, PT]
AS.CGEventPostToPSN.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
AS.CFRelease.argtypes = [ctypes.c_void_p]
AS.GetProcessForPID.argtypes = [ctypes.c_int, ctypes.c_void_p]

port, pid = int(sys.argv[1]), int(sys.argv[2])
psn = PSN(); AS.GetProcessForPID(pid, ctypes.byref(psn))

def window():
    best = None
    for w in Quartz.CGWindowListCopyWindowInfo(Quartz.kCGWindowListOptionOnScreenOnly, 0):
        if int(w['kCGWindowOwnerPID']) != pid or int(w['kCGWindowLayer']) != 0: continue
        b = w['kCGWindowBounds']
        if best is None or b['Width'] * b['Height'] > best[1]['Width'] * best[1]['Height']: best = (int(w['kCGWindowNumber']), b)
    return best

def page():
    ts = [t for t in json.load(urllib2.urlopen('http://127.0.0.1:%d/json' % port)) if t['type'] == 'page' and 'gestures.html' in t['url']]
    s = cdp_lib.ws_connect(ts[0]['webSocketDebuggerUrl'].split(str(port), 1)[1])
    return s
def js(expr):
    s = page()
    try:
        r = cdp_lib.call(s, 'Runtime.evaluate', {'expression': expr, 'returnByValue': True})
        return r.get('result', {}).get('result', {}).get('value')
    finally: s.close()

WIN = None; LOC = (0, 0)
def setup(where='page'):
    global WIN, LOC
    WIN = window()
    if not WIN: sys.exit('no window for pid %d' % pid)
    g = js('JSON.stringify({sx: screenX, sy: screenY, oh: outerHeight, ih: innerHeight, ow: outerWidth, iw: innerWidth, '
           'box: (function(){var r=document.getElementById("hbox").getBoundingClientRect(); return [r.left, r.top, r.width, r.height]})()})')
    g = json.loads(g)
    top = g['sy'] + g['oh'] - g['ih']            # content area's top in screen coordinates (top-left origin)
    if where == 'box': LOC = (g['sx'] + g['box'][0] + g['box'][2] / 2, top + g['box'][1] + g['box'][3] / 2)
    else: LOC = (g['sx'] + g['iw'] * 0.75, top + g['ih'] * 0.6)
    print 'window %d at %s, events at %d,%d' % (WIN[0], dict(WIN[1]), LOC[0], LOC[1])

def activate():
    a = NSRunningApplication.runningApplicationWithProcessIdentifier_(pid)
    a.activateWithOptions_(2)
    time.sleep(0.5)

def post(ev, sp=0):
    AS.CGEventSetIntegerValueField(ev, 51, WIN[0])
    AS.CGEventSetIntegerValueField(ev, 42, (0x5C << 56) | (WIN[0] << 32) | (int(LOC[0]) << 20) | (int(LOC[1]) << 8) | sp)   # see spinject.c
    AS.CGEventSetLocation(ev, PT(LOC[0], LOC[1]))
    AS.CGEventPostToPSN(ctypes.byref(psn), ev)
    AS.CFRelease(ev)

def scroll(dy, dx=0, pixel=True, sp=0):
    ev = AS.CGEventCreateScrollWheelEvent(None, 0 if pixel else 1, 2, dy, dx)
    post(ev, sp)

def gesture(kind, amount=None, swipe=None):
    ev = AS.CGEventCreateScrollWheelEvent(None, 0, 1, 0, 0)
    AS.CGEventSetIntegerValueField(ev, 55, 29)
    AS.CGEventSetIntegerValueField(ev, 110, kind)
    if amount is not None: AS.CGEventSetDoubleValueField(ev, 113, amount)
    if swipe is not None: AS.CGEventSetIntegerValueField(ev, 115, swipe)
    post(ev)

def state(): return json.loads(js('JSON.stringify(__state())'))
def show(label):
    s = state()
    print '%-28s page %s visits %s wheel n=%d sum=%d scrollY=%d box=%d scale=%.2f hl=%d' % (
        label, s['page'], s['visits'], s['n'], s['sum'], s['sy'], s['box'], s['scale'], s['hl'])
    return s

def fingers(n, dy, dx=0, dt=0.016):
    for i in range(n): scroll(dy, dx); time.sleep(dt)

tests = sys.argv[3:]
for t in tests:
    print '=== test', t
    js('resetAll(); scrollTo(0, 0); 1')
    setup('box' if t == 'hscroll' else 'page')
    activate()
    show('before')
    if t == 'scroll':          # fingers only, then lift (no inertia)
        fingers(20, -10); time.sleep(0.8); show('after 20 x 10 px down')
        fingers(10, 10); time.sleep(0.8); show('after 10 x 10 px up')
    elif t == 'momentum':      # fingers, then 10.6 inertia (begin, continue..., end)
        fingers(10, -10)
        scroll(-12, sp=1); time.sleep(0.016)
        for i in range(15): scroll(-int(12 * 0.85 ** i) - 1, sp=2); time.sleep(0.016)
        scroll(0, sp=3); time.sleep(0.8); show('after fingers + inertia')
    elif t == 'wheel':         # a mouse wheel: 3 notches
        for i in range(3): scroll(-1, pixel=False); time.sleep(0.05)
        time.sleep(0.8); show('after 3 wheel notches')
    elif t == 'hscroll':       # sideways in the box
        fingers(15, 0, -10); time.sleep(0.8); show('after 15 x 10 px sideways')
    elif t == 'overscroll':    # up at the top of the page, then a downward scroll
        fingers(15, 12); time.sleep(0.8); show('after pushing past the top')
        fingers(5, -10); time.sleep(0.8); show('then 5 x 10 px down')
    elif t == 'pinch':
        gesture(61); time.sleep(0.03)
        for i in range(12): gesture(8, 0.04); time.sleep(0.03)
        gesture(62); time.sleep(1.0); show('after pinch out')
        gesture(61); time.sleep(0.03)
        for i in range(40): gesture(8, -0.04); time.sleep(0.03)
        gesture(62); time.sleep(1.0); show('after pinch in')
    elif t == 'rotate':
        gesture(61); time.sleep(0.03)
        for i in range(10): gesture(5, 3.0); time.sleep(0.03)
        gesture(62); time.sleep(0.5); show('after rotate')
    elif t == 'next':          # open the next page (history entry to go back from)
        # Page.navigate: a navigation from the browser. A script navigation without a user gesture
        # would make the previous entry "skippable" and disable Back (history manipulation intervention).
        u = js('document.getElementById("next").href')
        s = page(); cdp_lib.call(s, 'Page.navigate', {'url': u}); s.close()
        time.sleep(4); show('after next page')
    elif t in ('swipeback', 'swipefwd'):
        gesture(61); time.sleep(0.03)
        gesture(16, swipe=4 if t == 'swipeback' else 8)
        time.sleep(0.03); gesture(62); time.sleep(4); show('after three-finger swipe')
    elif t in ('hswipeback', 'hswipefwd'):   # two fingers sideways where nothing scrolls sideways
        d = 12 if t == 'hswipeback' else -12
        fingers(40, 0, d, 0.02); time.sleep(4); show('after two-finger swipe')
    elif t == 'hswipesmall':   # a short sideways nudge: must not navigate
        fingers(8, 0, 6, 0.02); time.sleep(4); show('after short two-finger nudge')
    else:
        print 'unknown test', t
