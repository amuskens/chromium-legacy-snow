/* libsnow: trackpad scrolling and gestures on Mac OS X 10.6.
 *
 * What 10.6 sends for a multi-touch trackpad, and what Chromium Legacy (written for 10.7+)
 * expects:
 *
 * - Two-finger scrolling: "continuous" scroll events (CGEvent field 88 kCGScrollWheelEvent-
 *   IsContinuous) with pixel deltas (fields 96/97), as on 10.7. 10.7 adds -phase (the fingers:
 *   Began, Changed, Ended) and -momentumPhase (the inertia that follows). 10.6 has only the
 *   inertia: private -[NSEvent _scrollPhase] is 0 while the fingers move, then 1/2/3
 *   (begin/continue/end) for the momentum events AppKit latches to the view that got the
 *   flick (see -[NSWindow _targetForScrollEvent:]). Without phases Chromium invents its own
 *   (a scroll ends 500 ms after the last event), the inertia arrives as more finger scrolling,
 *   rubber-banding at the page edge holds until that timer fires, and two-finger history
 *   swiping can't start. So for scroll events that go to web content (RenderWidgetHostViewCocoa)
 *   libsnow gives each event a 10.7 phase:
 *     finger events (_scrollPhase 0): the first Began, the rest Changed. A real trackpad's
 *       first events are a pixel or two in either direction (a sideways swipe often starts
 *       with 0,1), and Chromium latches the whole gesture to a scroller that can move in the
 *       Began event's direction: the page took sideways swipes meant for a scrolling box.
 *       So finger events are held back until the fingers have moved SLOP px on one axis;
 *       the Began event then carries the summed deltas (as 10.7's touch slop does);
 *     the finger sequence ends when the fingers leave the trackpad (a touch event with no
 *       touching fingers), at an end-gesture event, when inertia starts, when the view under
 *       the pointer changes, or 250 ms after the last finger event. Then libsnow sends that
 *       view a scroll event with no delta and phase Ended, as 10.7 does;
 *     momentum events: momentumPhase Began/Changed/Ended from _scrollPhase 1/2/3.
 *   Scroll events for other views (the browser's own UI) keep no phase, as before. Set
 *   SNOW_GESTURE_PHASES=0 to turn the phases off.
 * - -hasPreciseScrollingDeltas / -scrollingDeltaX/Y (10.7): field 88 and the pixel deltas, so
 *   the browser's own views scroll by pixels with a trackpad and by lines with a mouse wheel.
 * - Pinch: 10.6 sends begin-gesture, magnify..., end-gesture. Chromium Legacy's
 *   RenderWidgetHostViewCocoa only starts a pinch from -magnifyWithEvent: with phase Began
 *   (10.11+) or from -beginGestureWithEvent:, which it no longer implements, so every
 *   pinch update was dropped (no GestureBegin). libsnow wraps -magnifyWithEvent: to start the
 *   gesture on the first magnify event of a pinch, and ends it at the end-gesture event
 *   (caught in -[NSApplication sendEvent:]; AppKit sends it to the view that got the begin).
 * - Three-finger swipe: 10.6 sends -swipeWithEvent: (deltaX +1 left, -1 right) to the view
 *   under the pointer; it travels up the responder chain to views' BridgedContentView,
 *   which turns it into a swipe gesture that BrowserView maps to Back/Forward. Nothing to do.
 * - Two-finger history swiping: Chromium's HistorySwiper needs the phases above and
 *   +[NSEvent isSwipeTrackingFromScrollEventsEnabled] (10.7), which is YES here unless
 *   `defaults write org.chromium.Chromium SnowSwipeNavigation -bool NO`. With touch events
 *   (10.6 delivers them) it tracks the fingers itself; without, it calls -[NSEvent
 *   trackSwipeEventWithOptions:dampenAmountThresholdMin:max:usingHandler:] (10.7), which
 *   libsnow supplies (see ev_track_swipe).
 * - Smart zoom (two-finger double tap) and -isDirectionInvertedFromDevice ("natural"
 *   scrolling) don't exist on 10.6: no smart-magnify events arrive, and the direction is never
 *   inverted.
 *
 * SNOW_GESTURE_LOG=1 logs every trackpad event and the phase given to it. */
#include "snow.h"
typedef signed char BOOL;
typedef long NSInteger;
typedef unsigned long NSUInteger;
typedef CGPoint NSPoint;
typedef struct __CGEvent *CGEventRef;
#define nil ((id)0)
#define YES ((BOOL)1)
#define NO ((BOOL)0)
int snprintf(char *, size_t, const char *, ...);
char *getenv(const char *);
long labs(long);
int64_t CGEventGetIntegerValueField(CGEventRef, uint32_t);
void CGEventSetIntegerValueField(CGEventRef, uint32_t, int64_t);
void CGEventSetDoubleValueField(CGEventRef, uint32_t, double);
CGEventRef CGEventCreateCopy(CGEventRef);
extern void *class_getInstanceMethod(Class_t, SEL_t);
extern void *method_setImplementation(void *, void *);
extern const char *class_getName(Class_t);
extern id NSRunLoopCommonModes;  /* Foundation */
extern id NSEventTrackingRunLoopMode;  /* AppKit */

@interface NSObject { Class isa; }
+ (id)alloc; - (id)init; - (id)retain; - (void)release; - (id)autorelease;
- (BOOL)isKindOfClass:(Class)c; - (BOOL)respondsToSelector:(SEL)s;
@end
@interface NSObject (SnowGestureSends)
- (NSUInteger)type; - (CGEventRef)CGEvent; - (NSInteger)_scrollPhase; - (double)timestamp;
- (id)window; - (NSPoint)locationInWindow; - (id)contentView; - (id)superview;
- (id)hitTest:(NSPoint)p; - (void)scrollWheel:(id)e; - (double)magnification;
- (double)deltaX; - (double)deltaY; - (double)rotation; - (id)nextResponder;
- (id)touchesMatchingPhase:(NSUInteger)phase inView:(id)view; - (NSUInteger)count;
+ (id)eventWithCGEvent:(CGEventRef)e;
- (void)handleBeginGestureWithEvent:(id)e isSyntheticallyInjected:(BOOL)s;
- (void)handleEndGestureWithEvent:(id)e;
+ (id)standardUserDefaults; - (id)objectForKey:(id)k; - (BOOL)boolForKey:(id)k;
+ (id)numberWithUnsignedInt:(unsigned)v; - (unsigned)unsignedIntValue;
+ (id)arrayWithObject:(id)o;
- (void)performSelector:(SEL)s withObject:(id)o afterDelay:(double)d inModes:(id)modes;
+ (id)sharedApplication; + (id)dateWithTimeIntervalSinceNow:(double)t; - (void)sendEvent:(id)e;
- (id)nextEventMatchingMask:(NSUInteger)m untilDate:(id)d inMode:(id)mode dequeue:(BOOL)dq;
- (double)scrollingDeltaX;
@end

enum { kScrollWheel = 22, kRotate = 18, kBeginGesture = 19, kEndGesture = 20, kGesture = 29,
       kMagnify = 30, kSwipe = 31 };
enum { PhaseNone = 0, PhaseBegan = 1, PhaseChanged = 4, PhaseEnded = 8 };
enum { fContinuous = 88, fPointDelta1 = 96, fPointDelta2 = 97 };   /* CGEventField */
#define C(n) ((Class)objc_getClass(n))

static int glog = -1;
static void gl(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void gl(const char *fmt, ...) {
  if (!glog) return;
  char buf[300];
  va_list ap; va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  if (n > 0) write(2, buf, (size_t)(n < (int)sizeof buf ? n : (int)sizeof buf - 1));
}
static const char *cname(id o) { return o ? class_getName((Class_t)object_getClass((id_t)o)) : "nil"; }

/* ---- the phase each scroll event was given when it went through -[NSApplication sendEvent:] */
#define NREG 32
static struct { id ev; double ts; uint8_t phase, momentum; } reg[NREG];
static unsigned regi;
static void reg_put(id ev, int phase, int momentum) {
  for (unsigned i = 0; i < NREG; i++)
    if (reg[i].ev == ev) { reg[i].ev = nil; }
  reg[regi].ev = ev; reg[regi].ts = [ev timestamp];
  reg[regi].phase = (uint8_t)phase; reg[regi].momentum = (uint8_t)momentum;
  regi = (regi + 1) % NREG;
}
static int reg_get(id ev, int *phase, int *momentum) {
  for (unsigned i = 0; i < NREG; i++)
    if (reg[i].ev == ev && reg[i].ts == [ev timestamp]) {
      *phase = reg[i].phase; *momentum = reg[i].momentum; return 1;
    }
  return 0;
}

/* ---- NSEvent 10.7 methods ---- */
static BOOL is_continuous(id e) {
  if ([e type] != kScrollWheel) return NO;
  CGEventRef cg = [e CGEvent];
  return cg && CGEventGetIntegerValueField(cg, fContinuous) != 0;
}
static BOOL ev_precise(id e, SEL c) { (void)c; return is_continuous(e); }
static double ev_sdx(id e, SEL c) {
  (void)c;
  if (is_continuous(e)) return (double)CGEventGetIntegerValueField([e CGEvent], fPointDelta2);
  return [e deltaX];
}
static double ev_sdy(id e, SEL c) {
  (void)c;
  if (is_continuous(e)) return (double)CGEventGetIntegerValueField([e CGEvent], fPointDelta1);
  return [e deltaY];
}
static NSUInteger ev_phase(id e, SEL c) {
  (void)c; int p, m;
  return reg_get(e, &p, &m) ? (NSUInteger)p : PhaseNone;
}
static NSUInteger ev_momentum(id e, SEL c) {
  (void)c; int p, m;
  return reg_get(e, &p, &m) ? (NSUInteger)m : PhaseNone;
}
static BOOL ev_inverted(id e, SEL c) { (void)e; (void)c; return NO; }   /* no "natural" scrolling on 10.6 */
static BOOL swipe_tracking(id cls, SEL c) {
  (void)cls; (void)c;
  id d = [C("NSUserDefaults") standardUserDefaults];
  return [d objectForKey:@"SnowSwipeNavigation"] ? [d boolForKey:@"SnowSwipeNavigation"] : YES;
}

/* ---- scroll sequences ---- */
static Class rwhv;            /* RenderWidgetHostViewCocoa, once the framework's classes exist */
static int phases_on = 1;
static struct {
  int active; id view; CGEventRef last; unsigned gen;
} fs;                          /* the fingers' scroll sequence */
static int g_tracking, g_end_pending;  /* inside -trackSwipeEventWithOptions:... */
static id momentum_view;       /* the view inertia events go to (AppKit latches it) */
static id g_pinch_view;        /* the web view a pinch was started on */
static CGEventRef momentum_last;
#define SLOP 4
static struct { int on; id view; long dx, dy; } held;   /* finger events held before Began */
static void drop_held(void) { if (held.on) { [held.view release]; held.view = nil; held.on = 0; } }

static id target_view(id ev) {
  id w = [ev window];
  if (!w) return nil;
  id frame = [[w contentView] superview];
  if (!frame) frame = [w contentView];
  return [frame hitTest:[ev locationInWindow]];
}
static BOOL is_web(id v) { return v && rwhv && [v isKindOfClass:rwhv]; }

/* A scroll event with no delta, from the last real one (same window and position). */
static void send_synthetic(id view, CGEventRef base, int phase, int momentum, const char *why) {
  if (!view || !base || ![view window]) return;
  CGEventRef cg = CGEventCreateCopy(base);
  if (!cg) return;
  static const uint32_t deltas[] = {11, 12, 13, 93, 94, 95, 96, 97, 98};
  for (unsigned i = 0; i < sizeof deltas / sizeof *deltas; i++) CGEventSetIntegerValueField(cg, deltas[i], 0);
  id e = [C("NSEvent") eventWithCGEvent:cg];
  CFRelease(cg);
  if (!e) return;
  reg_put(e, phase, momentum);
  gl("libsnow: gesture: %s -> synthetic scroll phase %d momentum %d to %s\n", why, phase, momentum, cname(view));
  [view scrollWheel:e];
}
static void end_fingers(const char *why) {
  drop_held();
  if (!fs.active) return;
  if (g_tracking) { g_end_pending = 1; return; }   /* not while HistorySwiper tracks a swipe */
  fs.active = 0; fs.gen++;
  id v = fs.view; CGEventRef last = fs.last;
  fs.view = nil; fs.last = NULL;
  send_synthetic(v, last, PhaseEnded, PhaseNone, why);
  [v release];
  if (last) CFRelease(last);
}
static void end_momentum(const char *why) {
  if (!momentum_view) return;
  id v = momentum_view; CGEventRef last = momentum_last;
  momentum_view = nil; momentum_last = NULL;
  send_synthetic(v, last, PhaseNone, PhaseEnded, why);
  [v release];
  if (last) CFRelease(last);
}

@interface SnowGestureTimer : NSObject @end
@implementation SnowGestureTimer
- (void)fire:(id)gen {
  if (fs.active && [gen unsignedIntValue] == fs.gen) end_fingers("no scroll for 250 ms");
}
@end
static id g_timer;
static void arm_timer(void) {
  if (!g_timer) g_timer = [[SnowGestureTimer alloc] init];
  [g_timer performSelector:@selector(fire:) withObject:[C("NSNumber") numberWithUnsignedInt:fs.gen]
                afterDelay:0.25 inModes:[C("NSArray") arrayWithObject:NSRunLoopCommonModes]];
}

/* -[NSEvent trackSwipeEventWithOptions:dampenAmountThresholdMin:max:usingHandler:] (10.7):
 * HistorySwiper calls it when a horizontal two-finger scroll overscrolls and it has seen no
 * touch events (its "Magic Mouse" path). 10.7 then follows the rest of the scroll itself and
 * reports the swipe's progress to the handler. Here: the same, in a small event loop that takes
 * the scroll events until the fingers lift (inertia starts, the touches end, or 300 ms without
 * one), with the amount = horizontal distance / 300 px, so about 90 px (the handler's 0.3)
 * goes back or forward; inertia that follows is swallowed, as on 10.7. */
void _Block_release(const void *);
struct snow_block { void *isa; int flags, reserved;
                    void (*invoke)(struct snow_block *, double, NSUInteger, BOOL, BOOL *); };
static void ev_track_swipe(id ev, SEL c, NSUInteger opts, double min, double max, struct snow_block *h) {
  (void)c; (void)opts;
  if (!h || g_tracking) return;
  /* Copy the handler, as AppKit does: the nested loop below runs Chromium's tasks too, and a
     page can close its tab meanwhile (window.close()). The copy keeps what the handler
     captured (the HistorySwiper) alive until the last call. */
  h = _Block_copy(h);
  if (!h) return;
  double dx = [ev scrollingDeltaX], dir = dx < 0 ? -1 : 1, amount = 0;
  BOOL stop = NO;
  gl("libsnow: gesture: track swipe dir %.0f (min %.3f max %.3f)\n", dir, min, max);
  g_tracking = 1;
  h->invoke(h, 0, PhaseBegan, NO, &stop);
  id app = [C("NSApplication") sharedApplication];
  int momentum = 0;
  while (!stop) {
    id e = [app nextEventMatchingMask:(1u << kScrollWheel) | (1u << kGesture) | (1u << kEndGesture)
                            untilDate:[C("NSDate") dateWithTimeIntervalSinceNow:momentum ? 0.5 : 0.3]
                               inMode:NSEventTrackingRunLoopMode dequeue:YES];
    if (!e) break;
    NSUInteger t = [e type];
    if (t != kScrollWheel) {
      [app sendEvent:e];                        /* touches: also tell us when the fingers lift */
      if (g_end_pending && !momentum) break;
      continue;
    }
    NSInteger sp = [e respondsToSelector:@selector(_scrollPhase)] ? [e _scrollPhase] : 0;
    if (sp) { momentum = 1; if (sp == 3) break; continue; }   /* swallow the inertia */
    if (momentum) { [app sendEvent:e]; break; }               /* fingers scroll again */
    if (!is_continuous(e)) { [app sendEvent:e]; break; }
    dx += [e scrollingDeltaX];
    double a = dx * dir / 300;
    amount = dir * (a < min ? min : a > max ? max : a);
    h->invoke(h, amount, PhaseChanged, NO, &stop);
  }
  double done = amount * dir;
  int nav = done >= 0.3;
  gl("libsnow: gesture: track swipe ends, amount %.2f: %s\n", amount, nav ? "navigate" : "cancel");
  stop = NO;
  h->invoke(h, amount, nav ? PhaseEnded : 16 /* Cancelled */, YES, &stop);
  g_tracking = 0;
  _Block_release(h);
  if (g_end_pending) { g_end_pending = 0; end_fingers("fingers lifted during swipe"); }
  else if (fs.active) { fs.gen++; arm_timer(); }
}

static id observe_scroll(id ev) {
  CGEventRef cg = [ev CGEvent];
  BOOL cont = cg && CGEventGetIntegerValueField(cg, fContinuous) != 0;
  NSInteger sp = [ev respondsToSelector:@selector(_scrollPhase)] ? [ev _scrollPhase] : 0;
  if (!cont || !phases_on || g_pinch_view) {
    end_fingers("other scroll event");
    gl("libsnow: gesture: scroll %s dx %.1f dy %.1f (no phase)\n", cont ? "continuous" : "wheel",
       [ev deltaX], [ev deltaY]);
    return ev;
  }
  long dx = (long)CGEventGetIntegerValueField(cg, fPointDelta2), dy = (long)CGEventGetIntegerValueField(cg, fPointDelta1);
  if (sp == 0) {                                     /* fingers on the trackpad */
    end_momentum("fingers scroll again");
    id v = target_view(ev);
    if (fs.active && v != fs.view) end_fingers("view changed");
    if (!is_web(v)) {
      NSPoint at = [ev locationInWindow];
      gl("libsnow: gesture: scroll px %ld,%ld to %s (window %s at %.0f,%.0f; no phase)\n", dx, dy, cname(v),
         cname([ev window]), at.x, at.y);
      drop_held();
      return ev;
    }
    if (!fs.active) {                                /* hold back until the direction shows */
      if (held.on && held.view != v) drop_held();
      if (!held.on) { held.on = 1; held.view = [v retain]; held.dx = held.dy = 0; }
      held.dx += dx; held.dy += dy;
      if (labs(held.dx) < SLOP && labs(held.dy) < SLOP && !g_tracking) {
        gl("libsnow: gesture: scroll px %ld,%ld held (%ld,%ld so far)\n", dx, dy, held.dx, held.dy);
        return nil;
      }
      if (held.dx != dx || held.dy != dy) {          /* Began with the sum of what was held */
        CGEventRef sum = CGEventCreateCopy(cg);
        if (sum) {
          CGEventSetIntegerValueField(sum, fPointDelta2, held.dx);
          CGEventSetIntegerValueField(sum, fPointDelta1, held.dy);
          CGEventSetDoubleValueField(sum, 94, (double)held.dx / 10);   /* FixedPtDeltaAxis2 (deltaX) */
          CGEventSetDoubleValueField(sum, 93, (double)held.dy / 10);   /* FixedPtDeltaAxis1 (deltaY) */
          id e = [C("NSEvent") eventWithCGEvent:sum];
          if (e) { ev = e; cg = [ev CGEvent]; dx = held.dx; dy = held.dy; }
          CFRelease(sum);
        }
      }
      drop_held();
    }
    int phase = fs.active ? PhaseChanged : PhaseBegan;
    if (!fs.active) { fs.active = 1; fs.view = [v retain]; }
    if (fs.last) CFRelease(fs.last);
    fs.last = (CGEventRef)CFRetain(cg);
    fs.gen++;
    reg_put(ev, phase, PhaseNone);
    gl("libsnow: gesture: scroll px %ld,%ld phase %d\n", dx, dy, phase);
    arm_timer();
    return ev;
  }
  /* inertia: _scrollPhase 1 begin, 2 continue, 3 end */
  end_fingers("inertia starts");
  int m = sp == 1 ? PhaseBegan : sp == 2 ? PhaseChanged : PhaseEnded;
  if (sp == 1) {
    end_momentum("new inertia");
    id v = target_view(ev);
    if (is_web(v)) { momentum_view = [v retain]; momentum_last = (CGEventRef)CFRetain(cg); }
  } else if (momentum_view) {
    if (momentum_last) CFRelease(momentum_last);
    momentum_last = (CGEventRef)CFRetain(cg);
  }
  if (!momentum_view) {
    gl("libsnow: gesture: inertia %ld px %ld,%ld (no phase)\n", (long)sp, dx, dy);
    return ev;
  }
  reg_put(ev, PhaseNone, m);
  gl("libsnow: gesture: inertia px %ld,%ld momentum %d\n", dx, dy, m);
  if (sp == 3) {
    [momentum_view release]; momentum_view = nil;
    if (momentum_last) CFRelease(momentum_last);
    momentum_last = NULL;
  }
  return ev;
}

/* ---- pinch ---- */
static id g_begin_event;      /* the last begin-gesture event */
static void end_pinch(id ev) {
  if (!g_pinch_view) return;
  id v = g_pinch_view; g_pinch_view = nil;
  gl("libsnow: gesture: pinch ends on %s\n", cname(v));
  if (ev && [ev type] == kEndGesture) [v handleEndGestureWithEvent:ev];
  [v release];
}
static void (*orig_magnify)(id, SEL, id);
static void snow_magnify(id self, SEL cmd, id ev) {
  if (g_pinch_view != self && [self respondsToSelector:@selector(handleBeginGestureWithEvent:isSyntheticallyInjected:)]) {
    if (g_pinch_view) { [g_pinch_view release]; g_pinch_view = nil; }
    gl("libsnow: gesture: pinch begins on %s\n", cname(self));
    end_fingers("pinch");
    [self handleBeginGestureWithEvent:(g_begin_event ? g_begin_event : ev) isSyntheticallyInjected:NO];
    g_pinch_view = [self retain];
  }
  gl("libsnow: gesture: magnify %.4f\n", [ev magnification]);
  orig_magnify(self, cmd, ev);
}

static void install_chromium_hooks(void) {
  static int done;
  if (done) return;
  Class_t c = objc_getClass("RenderWidgetHostViewCocoa");
  if (!c) return;
  done = 1;
  rwhv = (Class)c;
  void *m = class_getInstanceMethod(c, sel_registerName("magnifyWithEvent:"));
  if (m) orig_magnify = (void (*)(id, SEL, id))method_setImplementation(m, (void *)snow_magnify);
}

/* ---- -[NSApplication sendEvent:]: see every event before AppKit routes it ---- */
static id observe(id ev) {
  NSUInteger t = [ev type];
  switch (t) {
  case kScrollWheel:
    return observe_scroll(ev);
  case kBeginGesture:
    [g_begin_event release]; g_begin_event = [ev retain];
    gl("libsnow: gesture: begin\n");
    break;
  case kEndGesture:
    gl("libsnow: gesture: end\n");
    end_fingers("end-gesture event");
    end_pinch(ev);
    [g_begin_event release]; g_begin_event = nil;
    break;
  case kGesture: {
    id touching = [ev touchesMatchingPhase:7 /* NSTouchPhaseTouching */ inView:nil];
    id ended = [ev touchesMatchingPhase:8 | 16 /* Ended, Cancelled */ inView:nil];
    NSUInteger n = [touching count], e = [ended count];
    if (e) gl("libsnow: gesture: touches %lu down, %lu up\n", n, e);
    if (n == 0 && e) end_fingers("fingers lifted");
    break;
  }
  case kSwipe:
    gl("libsnow: gesture: swipe %.0f,%.0f to %s\n", [ev deltaX], [ev deltaY], cname(target_view(ev)));
    if (glog) for (id r = target_view(ev); r; r = [r nextResponder]) gl("libsnow: gesture:   responder %s\n", cname(r));
    break;
  case kRotate:
    gl("libsnow: gesture: rotate %.2f\n", [ev rotation]);
    break;
  case kMagnify:
    if (!g_pinch_view) gl("libsnow: gesture: magnify %.4f to %s\n", [ev magnification], cname(target_view(ev)));
    break;
  }
  return ev;
}
static void (*orig_send)(id, SEL, id);
static void snow_send(id app, SEL cmd, id ev) {
  install_chromium_hooks();
  if (ev && !(ev = observe(ev))) return;   /* held back (see SLOP) */
  orig_send(app, cmd, ev);
}

static void add(const char *cls, int meta, const char *sel, void *imp, const char *types) {
  Class_t c = meta ? objc_getMetaClass(cls) : objc_getClass(cls);
  if (!c) return;
  SEL_t s = sel_registerName(sel);
  if (class_respondsToSelector(c, s)) return;   /* never replace what the system has */
  class_addMethod(c, s, (IMP_t)imp, types);
}

__attribute__((constructor)) static void snow_gestures_init(void) {
  glog = getenv("SNOW_GESTURE_LOG") != NULL;
  const char *p = getenv("SNOW_GESTURE_PHASES");
  if (p && p[0] == '0') phases_on = 0;
  add("NSEvent", 0, "hasPreciseScrollingDeltas", ev_precise, "c@:");
  add("NSEvent", 0, "scrollingDeltaX", ev_sdx, "d@:");
  add("NSEvent", 0, "scrollingDeltaY", ev_sdy, "d@:");
  add("NSEvent", 0, "phase", ev_phase, "Q@:");
  add("NSEvent", 0, "momentumPhase", ev_momentum, "Q@:");
  add("NSEvent", 0, "isDirectionInvertedFromDevice", ev_inverted, "c@:");
  add("NSEvent", 1, "isSwipeTrackingFromScrollEventsEnabled", swipe_tracking, "c@:");
  add("NSEvent", 0, "trackSwipeEventWithOptions:dampenAmountThresholdMin:max:usingHandler:", ev_track_swipe,
      "v@:Qdd@?");
  /* Only the GUI process (the browser) sees trackpad events; the hook is harmless elsewhere. */
  Class_t app = objc_getClass("NSApplication");
  void *m = app ? class_getInstanceMethod(app, sel_registerName("sendEvent:")) : NULL;
  if (m && class_respondsToSelector(objc_getClass("NSEvent"), sel_registerName("_scrollPhase")))
    orig_send = (void (*)(id, SEL, id))method_setImplementation(m, (void *)snow_send);
}
