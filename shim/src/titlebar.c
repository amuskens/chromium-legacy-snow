/* libsnow: Chromium's integrated tab strip on Mac OS X 10.6.
 *
 * Chromium draws its tab strip in the title bar using 10.10's full-size content view
 * (NSWindowStyleMaskFullSizeContentView, bit 15) plus private NSThemeFrame overrides
 * (_titlebarHeight, _shouldCenterTrafficLights) in its own frame class, BrowserWindowFrame.
 * 10.6 ignores bit 15, so the window gets a plain 22-pt title bar with the tabs below it.
 *
 * For windows whose frame view is Chromium's (it answers _shouldCenterTrafficLights) this
 * file emulates the 10.10 behaviour on 10.6's NSThemeFrame:
 *   - the content view covers the whole frame (contentRect, content<->frame rect maths);
 *   - the title string is not drawn;
 *   - the traffic lights are centred vertically in the frame's _titlebarHeight and kept
 *     above the content view;
 *   - -[NSWindow performWindowDragWithEvent:] (10.11) moves the window, so the empty part
 *     of the tab strip still drags it.
 * Set SNOW_CLASSIC_TITLEBAR=1 in the environment to keep the classic title bar. */
#include "snow.h"
typedef signed char BOOL;
typedef unsigned long NSUInteger;
typedef long NSInteger;
char *getenv(const char *);
int snprintf(char *, size_t, const char *, ...);
extern void *class_getInstanceMethod(Class_t, SEL_t);
extern void *class_getClassMethod(Class_t, SEL_t);
extern void *method_setImplementation(void *, void *);
extern void *method_getImplementation(void *);
extern const char *method_getTypeEncoding(void *);
extern const char *class_getName(Class_t);
void *dlsym(void *, const char *);
#define SNOW_RTLD_DEFAULT ((void *)-2)
#define SEL(n) sel_registerName(n)
#define CLS(n) ((id_t)objc_getClass(n))
#define FULL_SIZE_CONTENT (1u << 15)
/* Struct returns over 16 bytes (CGRect) go through objc_msgSend_stret on x86_64. */
void objc_msgSend_stret(void) __asm__("_objc_msgSend_stret");
#define MSGS(ret, ...) ((ret (*)(__VA_ARGS__))objc_msgSend_stret)

static int disabled;
static CGFloat tabstrip_height = 40;   /* SNOW_TABSTRIP_HEIGHT overrides */
int atoi(const char *);

static void slog(const char *m) { write(2, m, strlen(m)); }

/* ---- which windows ---- */
static int frame_class_integrated(Class_t fc) {
  return fc && class_respondsToSelector(fc, SEL("_shouldCenterTrafficLights"));
}
static int frame_integrated(id_t frame) {
  if (disabled || !frame) return 0;
  if (!frame_class_integrated(object_getClass(frame))) return 0;
  id_t w = MSG(id_t, id_t, SEL_t)(frame, SEL("window"));
  if (w && (MSG(NSUInteger, id_t, SEL_t)(w, SEL("styleMask")) & (1u << 14))) return 0; /* full screen */
  return 1;
}
static id_t window_frame(id_t w) {
  id_t cv = MSG(id_t, id_t, SEL_t)(w, SEL("contentView"));
  return cv ? MSG(id_t, id_t, SEL_t)(cv, SEL("superview")) : (id_t)0;
}
static int window_integrated(id_t w) {
  return w && frame_integrated(window_frame(w));
}
static int class_mask_integrated(id_t cls, NSUInteger mask) {
  if (disabled || !(mask & FULL_SIZE_CONTENT)) return 0;
  Class_t fc = (Class_t)MSG(id_t, id_t, SEL_t, NSUInteger)(cls, SEL("frameViewClassForStyleMask:"), mask);
  return frame_class_integrated(fc);
}

/* ---- content rect = frame rect ---- */
static CGRect (*o_frame_contentRect)(id_t, SEL_t);
static CGRect h_frame_contentRect(id_t self, SEL_t c) {
  if (frame_integrated(self)) return MSGS(CGRect, id_t, SEL_t)(self, SEL("bounds"));
  return o_frame_contentRect(self, c);
}
static CGRect (*o_frame_excl)(id_t, SEL_t);
static CGRect h_frame_excl(id_t self, SEL_t c) {
  if (frame_integrated(self)) return MSGS(CGRect, id_t, SEL_t)(self, SEL("bounds"));
  return o_frame_excl(self, c);
}
static CGRect (*o_frame_incl)(id_t, SEL_t);
static CGRect h_frame_incl(id_t self, SEL_t c) {
  if (frame_integrated(self)) return MSGS(CGRect, id_t, SEL_t)(self, SEL("bounds"));
  return o_frame_incl(self, c);
}
static CGRect (*o_cls_c4f)(id_t, SEL_t, CGRect, NSUInteger);
static CGRect h_cls_c4f(id_t self, SEL_t c, CGRect r, NSUInteger m) {
  return class_mask_integrated(self, m) ? r : o_cls_c4f(self, c, r, m);
}
static CGRect (*o_cls_f4c)(id_t, SEL_t, CGRect, NSUInteger);
static CGRect h_cls_f4c(id_t self, SEL_t c, CGRect r, NSUInteger m) {
  return class_mask_integrated(self, m) ? r : o_cls_f4c(self, c, r, m);
}
static CGRect (*o_win_c4f)(id_t, SEL_t, CGRect);
static CGRect h_win_c4f(id_t self, SEL_t c, CGRect r) {
  return window_integrated(self) ? r : o_win_c4f(self, c, r);
}
static CGRect (*o_win_f4c)(id_t, SEL_t, CGRect);
static CGRect h_win_f4c(id_t self, SEL_t c, CGRect r) {
  return window_integrated(self) ? r : o_win_f4c(self, c, r);
}

/* ---- no title string ---- */
static void (*o_drawTitle)(id_t, SEL_t, CGRect, id_t);
static void h_drawTitle(id_t self, SEL_t c, CGRect r, id_t color) {
  if (frame_integrated(self)) return;
  o_drawTitle(self, c, r, color);
}

/* ---- traffic lights centred in Chromium's title bar height ---- */
static CGFloat titlebar_shift(id_t frame) {
  /* Chromium's BrowserWindowFrame asks the browser for the tab strip height only on 10.10+;
     here it reports AppKit's 22, so centre on the tab strip's usual height instead. */
  CGFloat h = MSG(CGFloat, id_t, SEL_t)(frame, SEL("_titlebarHeight"));
  if (h <= 22) h = tabstrip_height;
  return (h - 22) / 2;
}
static CGPoint (*o_close)(id_t, SEL_t);
static CGPoint shift_origin(id_t self, CGPoint p) {
  if (frame_integrated(self)) p.y -= titlebar_shift(self);
  return p;
}
static CGPoint h_close(id_t self, SEL_t c) { return shift_origin(self, o_close(self, c)); }

/* Re-tile: content view fills the frame, buttons sit above it at their new origins. */
static void retile(id_t w) {
  id_t frame = window_frame(w);
  if (!frame_integrated(frame)) return;
  id_t cv = MSG(id_t, id_t, SEL_t)(w, SEL("contentView"));
  CGRect b = MSGS(CGRect, id_t, SEL_t)(frame, SEL("bounds"));
  MSG(void, id_t, SEL_t, CGRect)(cv, SEL("setFrame:"), b);
  MSG(void, id_t, SEL_t, NSUInteger)(cv, SEL("setAutoresizingMask:"), 18); /* width|height sizable */
  static const char *origin_sel[3] = {"_closeButtonOrigin", "_collapseButtonOrigin", "_zoomButtonOrigin"};
  for (NSInteger i = 0; i < 3; i++) {
    id_t btn = MSG(id_t, id_t, SEL_t, NSInteger)(w, SEL("standardWindowButton:"), i);
    if (!btn) continue;
    CGPoint o = MSG(CGPoint, id_t, SEL_t)(frame, SEL(origin_sel[i]));
    MSG(void, id_t, SEL_t, CGPoint)(btn, SEL("setFrameOrigin:"), o);
    MSG(void, id_t, SEL_t, NSUInteger)(btn, SEL("setAutoresizingMask:"), 8 /* min-Y margin: stay at the top */);
    /* Chromium's content view is layer-backed; on 10.6 a plain sibling view would be drawn
       under it, so give the buttons layers of their own. */
    if (!MSG(BOOL, id_t, SEL_t)(btn, SEL("wantsLayer")))
      MSG(void, id_t, SEL_t, BOOL)(btn, SEL("setWantsLayer:"), 1);
    id_t subs = MSG(id_t, id_t, SEL_t)(frame, SEL("subviews"));
    NSUInteger bi = MSG(NSUInteger, id_t, SEL_t, id_t)(subs, SEL("indexOfObject:"), btn);
    NSUInteger ci = MSG(NSUInteger, id_t, SEL_t, id_t)(subs, SEL("indexOfObject:"), cv);
    if (bi < ci) {
      /* 10.6 mis-indexes addSubview:positioned: for a view that is already a subview,
         so take the button out first. */
      MSG(id_t, id_t, SEL_t)(btn, SEL("retain"));
      MSG(void, id_t, SEL_t)(btn, SEL("removeFromSuperview"));
      MSG(void, id_t, SEL_t, id_t, NSInteger, id_t)(frame, SEL("addSubview:positioned:relativeTo:"), btn, 1 /* above */, cv);
      MSG(void, id_t, SEL_t)(btn, SEL("release"));
    }
  }
  /* One layer tree for the whole frame, so the buttons composite above Chromium's
     layer-hosting content view in subview order (10.6 puts separately layered sibling
     views on their own surfaces, under/over plain views regardless of order). */
  if (!MSG(BOOL, id_t, SEL_t)(frame, SEL("wantsLayer")))
    MSG(void, id_t, SEL_t, BOOL)(frame, SEL("setWantsLayer:"), 1);
  MSG(void, id_t, SEL_t, BOOL)(frame, SEL("setNeedsDisplay:"), 1);
}

static void report(id_t w) {
  static int n;
  if (n++ > 8) return;
  id_t frame = window_frame(w);
  CGRect b = frame ? MSGS(CGRect, id_t, SEL_t)(frame, SEL("bounds")) : (CGRect){{0, 0}, {0, 0}};
  CGFloat th = frame ? MSG(CGFloat, id_t, SEL_t)(frame, SEL("_titlebarHeight")) : 0;
  char buf[256];
  snprintf(buf, sizeof buf, "libsnow: window mask=0x%lx frame=%s integrated=%d titlebar=%.0f size=%.0fx%.0f\n",
           MSG(NSUInteger, id_t, SEL_t)(w, SEL("styleMask")),
           frame ? class_getName(object_getClass(frame)) : "none",
           window_integrated(w), th, b.size.width, b.size.height);
  slog(buf);
}

static void (*o_setContentView)(id_t, SEL_t, id_t);
static void h_setContentView(id_t self, SEL_t c, id_t v) {
  o_setContentView(self, c, v);
  if (window_integrated(self)) retile(self);
}
static void (*o_makeKey)(id_t, SEL_t, id_t);
static void h_makeKey(id_t self, SEL_t c, id_t sender) {
  if (window_integrated(self)) { retile(self); report(self); }
  o_makeKey(self, c, sender);
}
/* Chromium re-tiles when the tab strip height changes; 10.6 asks the frame to tile on resize. */
static void (*o_frameSetSize)(id_t, SEL_t, CGSize);
static void h_frameSetSize(id_t self, SEL_t c, CGSize s) {
  o_frameSetSize(self, c, s);
  if (frame_integrated(self)) {
    id_t w = MSG(id_t, id_t, SEL_t)(self, SEL("window"));
    if (w) retile(w);
  }
}

/* ---- -[NSWindow performWindowDragWithEvent:] (10.11) ---- */
static void perform_drag(id_t self, SEL_t c, id_t event) {
  (void)c; (void)event;
  id_t NSEvent = CLS("NSEvent");
  CGPoint start = MSG(CGPoint, id_t, SEL_t)(NSEvent, SEL("mouseLocation"));
  CGRect f0 = MSGS(CGRect, id_t, SEL_t)(self, SEL("frame"));
  id_t mode = *(id_t *)dlsym(SNOW_RTLD_DEFAULT, "NSEventTrackingRunLoopMode");
  id_t future = MSG(id_t, id_t, SEL_t)(CLS("NSDate"), SEL("distantFuture"));
  for (;;) {
    id_t e = MSG(id_t, id_t, SEL_t, NSUInteger, id_t, id_t, BOOL)(self,
        SEL("nextEventMatchingMask:untilDate:inMode:dequeue:"), (1u << 2) | (1u << 6) /* up | dragged */,
        future, mode, 1);
    if (!e) break;
    NSUInteger type = MSG(NSUInteger, id_t, SEL_t)(e, SEL("type"));
    if (type == 2 /* NSLeftMouseUp */) break;
    CGPoint p = MSG(CGPoint, id_t, SEL_t)(NSEvent, SEL("mouseLocation"));
    CGPoint o = {f0.origin.x + (p.x - start.x), f0.origin.y + (p.y - start.y)};
    MSG(void, id_t, SEL_t, CGPoint)(self, SEL("setFrameOrigin:"), o);
  }
}

/* ---- dragging by the empty part of the tab strip ----
 * On 10.11+ AppKit asks Chromium where the window may be dragged. On 10.6 nothing asks, so
 * for a left mouse-down in the tab-strip band we ask Chromium ourselves through the window's
 * host interface (the same route BrowserWindowFrame uses for _titlebarHeight):
 *   bridge = [window bridge]; host = bridge->host_ (offset 0x40);
 *   host->GetIsDraggableBackgroundAt(const gfx::Point&, bool*)   (vtable offset 0xa8)
 * Offsets are for Chromium Legacy 124.0.6367.207; SNOW_NO_TITLEBAR_DRAG=1 turns this off. */
static int drag_disabled;
typedef struct { int x, y; } snow_point;
static int chromium_draggable(id_t w, snow_point pt) {
  if (!class_respondsToSelector(object_getClass(w), SEL("bridge"))) return 0;
  char *bridge = MSG(char *, id_t, SEL_t)(w, SEL("bridge"));
  if (!bridge) return 0;
  void *host = *(void **)(bridge + 0x40);
  if (!host) return 0;
  BOOL (*fn)(void *, const snow_point *, BOOL *) = (*(void ***)host)[0xa8 / 8];
  BOOL draggable = 0;
  if (!fn(host, &pt, &draggable)) return 0;
  return draggable;
}
static void (*o_sendEvent)(id_t, SEL_t, id_t);
static void h_sendEvent(id_t self, SEL_t c, id_t e) {
  if (!drag_disabled && MSG(NSUInteger, id_t, SEL_t)(e, SEL("type")) == 1 /* NSLeftMouseDown */ &&
      window_integrated(self)) {
    CGPoint loc = MSG(CGPoint, id_t, SEL_t)(e, SEL("locationInWindow"));
    CGRect b = MSGS(CGRect, id_t, SEL_t)(window_frame(self), SEL("bounds"));
    snow_point pt = {(int)loc.x, (int)(b.size.height - loc.y)};
    if (pt.y >= 0 && pt.y < tabstrip_height + 8 && chromium_draggable(self, pt)) {
      if (MSG(NSInteger, id_t, SEL_t)(e, SEL("clickCount")) >= 2) {
        id_t defs = MSG(id_t, id_t, SEL_t)(CLS("NSUserDefaults"), SEL("standardUserDefaults"));
        id_t key = MSG(id_t, id_t, SEL_t, const char *)(CLS("NSString"), SEL("stringWithUTF8String:"),
                                                        "AppleMiniaturizeOnDoubleClick");
        if (MSG(BOOL, id_t, SEL_t, id_t)(defs, SEL("boolForKey:"), key))
          MSG(void, id_t, SEL_t, id_t)(self, SEL("miniaturize:"), (id_t)0);
        return;
      }
      perform_drag(self, SEL("performWindowDragWithEvent:"), e);
      return;
    }
  }
  o_sendEvent(self, c, e);
}

/* -[NSWindow _resizeDirectionForMouseLocation:] (10.7 private): Chromium's frame view asks it
   on every mouse-down that reaches the frame. 10.6 windows resize only from the corner
   widget, so no point is a resize edge (-1). */
static NSInteger no_resize_direction(id_t self, SEL_t c, CGPoint p) { (void)self; (void)c; (void)p; return -1; }

static void hook(Class_t cls, int meta, const char *sel, void *imp, void **orig) {
  if (!cls) return;
  void *m = meta ? class_getClassMethod(cls, SEL(sel)) : class_getInstanceMethod(cls, SEL(sel));
  /* Add an override on cls itself when the method is inherited, so the superclass
     (e.g. NSView for -[NSThemeFrame setFrameSize:]) stays untouched. */
  Class_t target = meta ? object_getClass((id_t)cls) : cls;
  if (m && class_addMethod(target, SEL(sel), (IMP_t)imp, method_getTypeEncoding(m))) *orig = method_getImplementation(m);
  else if (m) *orig = method_setImplementation(m, imp);
  else { char b[128]; snprintf(b, sizeof b, "libsnow: titlebar: no %s\n", sel); slog(b); }
}

__attribute__((constructor)) static void snow_titlebar_init(void) {
  /* Needed with either title bar: clicks on the classic one also reach Chromium's frame view. */
  Class_t nswin = objc_getClass("NSWindow");
  if (nswin && !class_respondsToSelector(nswin, SEL("_resizeDirectionForMouseLocation:")))
    class_addMethod(nswin, SEL("_resizeDirectionForMouseLocation:"), (IMP_t)no_resize_direction, "q@:{CGPoint=dd}");
  const char *e = getenv("SNOW_CLASSIC_TITLEBAR");
  if (e && *e && *e != '0') { disabled = 1; return; }
  const char *th = getenv("SNOW_TABSTRIP_HEIGHT");
  if (th && atoi(th) > 22) tabstrip_height = atoi(th);
  Class_t win = objc_getClass("NSWindow"), tf = objc_getClass("NSThemeFrame");
  if (!win || !tf) return;
  hook(tf, 0, "contentRect", h_frame_contentRect, (void **)&o_frame_contentRect);
  hook(tf, 0, "_contentRectExcludingToolbar", h_frame_excl, (void **)&o_frame_excl);
  hook(tf, 0, "_contentRectIncludingToolbarAtHome", h_frame_incl, (void **)&o_frame_incl);
  hook(tf, 0, "_drawTitleStringIn:withColor:", h_drawTitle, (void **)&o_drawTitle);
  hook(tf, 0, "_closeButtonOrigin", h_close, (void **)&o_close);
  /* 10.6 derives the minimise origin from the close origin and zoom from minimise,
     so shifting the close button moves all three. */
  hook(tf, 0, "setFrameSize:", h_frameSetSize, (void **)&o_frameSetSize);
  hook(win, 1, "contentRectForFrameRect:styleMask:", h_cls_c4f, (void **)&o_cls_c4f);
  hook(win, 1, "frameRectForContentRect:styleMask:", h_cls_f4c, (void **)&o_cls_f4c);
  hook(win, 0, "contentRectForFrameRect:", h_win_c4f, (void **)&o_win_c4f);
  hook(win, 0, "frameRectForContentRect:", h_win_f4c, (void **)&o_win_f4c);
  hook(win, 0, "setContentView:", h_setContentView, (void **)&o_setContentView);
  hook(win, 0, "makeKeyAndOrderFront:", h_makeKey, (void **)&o_makeKey);
  const char *nd = getenv("SNOW_NO_TITLEBAR_DRAG");
  drag_disabled = nd && *nd && *nd != '0';
  hook(win, 0, "sendEvent:", h_sendEvent, (void **)&o_sendEvent);
  if (!class_respondsToSelector(win, SEL("performWindowDragWithEvent:")))
    class_addMethod(win, SEL("performWindowDragWithEvent:"), (IMP_t)perform_drag, "v@:@");
}
