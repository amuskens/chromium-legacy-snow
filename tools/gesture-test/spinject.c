/* Test only (DYLD_INSERT_LIBRARIES) for gt.py's synthetic events, which are posted to the
 * browser's process with CGEventPostToPSN and carry in kCGEventSourceUserData (field 42)
 * 
 *  0x5C << 56 | window number << 32 | x << 20 | y << 8 | n (global top-left coordinates):
 *  - the window server delivers them without the window and at the pointer; they are re-made
 *    with the window (field 51) and location before -[NSApplication sendEvent:] sees them, so AppKit routes them as usual;
 *  - 10.6 keeps a scroll event's momentum phase (-[NSEvent _scrollPhase]) in a field no
 *    CGEventField reaches: such events report _scrollPhase n (1 begin, 2 continue, 3 end). */
#include "snow.h"
typedef struct __CGEvent *CGEventRef;
typedef long ptrdiff_t;
int64_t CGEventGetIntegerValueField(CGEventRef, uint32_t);
void CGEventSetIntegerValueField(CGEventRef, uint32_t, int64_t);
CGEventRef CGEventCreateCopy(CGEventRef);
void CGEventSetLocation(CGEventRef, CGPoint);
uint32_t CGMainDisplayID(void); size_t CGDisplayPixelsHigh(uint32_t);
void *class_getInstanceVariable(Class_t, const char *); ptrdiff_t ivar_getOffset(void *);
extern void *class_getInstanceMethod(Class_t, SEL_t);
extern void *method_setImplementation(void *, void *);
#define S(n) sel_registerName(n)
static int64_t marker(id_t ev) {
  CGEventRef cg = MSG(CGEventRef, id_t, SEL_t)(ev, S("CGEvent"));
  int64_t v = cg ? CGEventGetIntegerValueField(cg, 42) : 0;
  return ((uint64_t)v >> 56) == 0x5C ? v : 0;
}
static long (*orig_sp)(id_t, SEL_t);
static long sp(id_t self, SEL_t c) {
  int64_t v = marker(self);
  return v ? (long)(v & 0xf) : orig_sp(self, c);
}
static void (*orig_send)(id_t, SEL_t, id_t);
int snprintf(char *, size_t, const char *, ...);
static int nlog;
static void send(id_t app, SEL_t c, id_t ev) {
  int64_t v = ev ? marker(ev) : 0;
  if (ev && nlog < 6 && MSG(unsigned long, id_t, SEL_t)(ev, S("type")) == 22) {
    CGEventRef g = MSG(CGEventRef, id_t, SEL_t)(ev, S("CGEvent"));
    char b[200]; int n = snprintf(b, sizeof b, "gtinject: scroll 42=%llx 51=%lld\n",
        g ? (long long)CGEventGetIntegerValueField(g, 42) : -1LL, g ? (long long)CGEventGetIntegerValueField(g, 51) : -1LL);
    write(2, b, n); nlog++;
  }
  if (v && (v & 0xfff00000LL)) {
    CGEventRef cg = CGEventCreateCopy(MSG(CGEventRef, id_t, SEL_t)(ev, S("CGEvent")));
    CGEventSetIntegerValueField(cg, 51, (v >> 32) & 0xffffff);
    CGPoint p = {(double)((v >> 20) & 0xfff), (double)((v >> 8) & 0xfff)};
    CGEventSetLocation(cg, p);
    CGEventSetIntegerValueField(cg, 42, v & ~0xfff00000LL);   /* re-made once only */
    id_t e2 = MSG(id_t, id_t, SEL_t, CGEventRef)((id_t)objc_getClass("NSEvent"), S("eventWithCGEvent:"), cg);
    CFRelease(cg);
    id_t w = e2 ? MSG(id_t, id_t, SEL_t)(e2, S("window")) : 0;
    void *iv = class_getInstanceVariable(objc_getClass("NSEvent"), "_location");
    if (w && iv) {   /* the window server's window-relative location: no CGEventField sets it */
      CGPoint scr = {p.x, (double)CGDisplayPixelsHigh(CGMainDisplayID()) - p.y};
      CGPoint loc = MSG(CGPoint, id_t, SEL_t, CGPoint)(w, S("convertScreenToBase:"), scr);
      *(CGPoint *)((char *)e2 + ivar_getOffset(iv)) = loc;
    }
    /* AppKit latched inertia to the view under the original (wrong) location at dequeue */
    if (w && (v & 0xf) == 1 && MSG(unsigned long, id_t, SEL_t)(e2, S("type")) == 22)
      MSG(void, id_t, SEL_t, id_t)(w, S("_latchViewForScrollEvent:"), e2);
    if (e2) ev = e2;
  }
  orig_send(app, c, ev);
}
static void hook_send(id_t self, SEL_t c, id_t note) {
  (void)self; (void)c; (void)note;
  void *m = class_getInstanceMethod(objc_getClass("NSApplication"), S("sendEvent:"));
  if (m && !orig_send) orig_send = (void (*)(id_t, SEL_t, id_t))method_setImplementation(m, (void *)send);
}
__attribute__((constructor)) static void init(void) {
  void *m = class_getInstanceMethod(objc_getClass("NSEvent"), S("_scrollPhase"));
  if (m) orig_sp = (long (*)(id_t, SEL_t))method_setImplementation(m, (void *)sp);
  /* after libsnow has wrapped sendEvent:, so that libsnow sees the re-made event */
  Class_t c = objc_allocateClassPair(objc_getClass("NSObject"), "SnowGTHook", 0);
  class_addMethod(c, S("go:"), (IMP_t)hook_send, "v@:@");
  objc_registerClassPair(c);
  id_t o = MSG(id_t, id_t, SEL_t)(MSG(id_t, id_t, SEL_t)((id_t)c, S("alloc")), S("init"));
  id_t nc = MSG(id_t, id_t, SEL_t)((id_t)objc_getClass("NSNotificationCenter"), S("defaultCenter"));
  extern id_t NSApplicationWillFinishLaunchingNotification;
  MSG(void, id_t, SEL_t, id_t, SEL_t, id_t, id_t)(nc, S("addObserver:selector:name:object:"), o, S("go:"),
      NSApplicationWillFinishLaunchingNotification, 0);
}
