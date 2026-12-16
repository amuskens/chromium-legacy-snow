/* libsnow: drag sources on Mac OS X 10.6.
 *
 * Chromium's views (the location icon, bookmarks, the tab strip's link drags...) start a drag
 * with 10.7's -[NSView beginDraggingSessionWithItems:event:source:] and NSDraggingItem, and
 * implement the 10.7 NSDraggingSource protocol (draggingSession:sourceOperationMask...,
 * draggingSession:endedAtPoint:operation:). 10.6 has -[NSView dragImage:at:offset:event:
 * pasteboard:source:slideBack:] and the informal source methods (draggingSourceOperationMask-
 * ForLocal:, draggedImage:endedAt:operation:...). Drags out of web pages don't come here:
 * Chromium Legacy kept the older WebDragSource, which already uses -dragImage:.
 *
 * This file supplies NSDraggingItem and the NSView method:
 *   - the items' pasteboard writers are written to the drag pasteboard. Data is written at
 *     once: 10.6's drag destinations do not see types only promised through an
 *     NSPasteboardItem data provider (none of Chromium's windows accepted such a drag). Only
 *     the Pasteboard Manager's file promises stay lazy, since asking for them writes the file;
 *   - a SnowDraggingSession is the 10.6 drag source and forwards to Chromium's 10.7 source;
 *   - the drag runs at once: 10.6's -dragImage: is synchronous (a nested tracking loop), as it
 *     was when called from -mouseDragged:. Starting it later from a timer did not work (the
 *     drag ended at once). views::DragDropClientMac spins a nested base::RunLoop *after*
 *     beginDragging... returns and quits it from draggingSession:endedAtPoint:operation:, so
 *     that callback is delivered from the run loop after the drag, not from inside it.
 * SNOW_DND_LOG=1 logs the drags, what the browser's drag destinations answer, which views
 * register for drags, and the app's visible windows once a second during a views drag. */
#include "snow.h"
typedef signed char BOOL;
typedef long NSInteger;
typedef unsigned long NSUInteger;
typedef NSUInteger NSDragOperation;
typedef CGRect NSRect;
typedef CGPoint NSPoint;
typedef CGSize NSSize;
#define nil ((id)0)
#define YES ((BOOL)1)
#define NO ((BOOL)0)
#define EXPORT_CLASS __attribute__((visibility("default")))
int snprintf(char *, size_t, const char *, ...);
char *getenv(const char *);
extern void *_Block_copy(const void *);
CFTypeID CGImageGetTypeID(void);
CFTypeID CFGetTypeID(CFTypeRef);
extern void _Block_release(const void *);
extern id_t NSDragPboard;          /* NSString *, AppKit */
extern id_t NSDefaultRunLoopMode;  /* Foundation */
extern id_t NSEventTrackingRunLoopMode, NSModalPanelRunLoopMode;  /* AppKit */

@interface NSObject { Class isa; }
+ (id)alloc; - (id)init; - (id)retain; - (void)release; - (id)autorelease; - (void)dealloc;
+ (Class)class; - (BOOL)isKindOfClass:(Class)c; - (BOOL)respondsToSelector:(SEL)s;
@end
/* Selectors sent to AppKit/Foundation objects (declared for the compiler only). */
@interface NSObject (SnowDragSends)
+ (id)arrayWithObjects:(const id *)o count:(NSUInteger)n;
+ (id)arrayWithCapacity:(NSUInteger)n;
- (NSUInteger)count; - (id)objectAtIndex:(NSUInteger)i; - (void)addObject:(id)o;
+ (id)pasteboardWithName:(id)name;
- (NSInteger)clearContents; - (BOOL)writeObjects:(id)objs;
- (id)writableTypesForPasteboard:(id)pb;
- (id)pasteboardPropertyListForType:(id)type;
- (BOOL)setDataProvider:(id)p forTypes:(id)types;
- (BOOL)setData:(id)d forType:(id)t; - (BOOL)setString:(id)s forType:(id)t;
- (BOOL)setPropertyList:(id)p forType:(id)t;
- (NSSize)size; - (void)setSize:(NSSize)s; - (void)setScalesWhenResized:(BOOL)b;
- (id)initWithSize:(NSSize)s; - (id)initWithCGImage:(void *)img size:(NSSize)s;
- (id)copy;
- (BOOL)isFlipped; - (id)window;
- (void)dragImage:(id)img at:(NSPoint)p offset:(NSSize)o event:(id)e pasteboard:(id)pb
           source:(id)src slideBack:(BOOL)slide;
- (void)performSelector:(SEL)s withObject:(id)o afterDelay:(double)d inModes:(id)modes;
+ (NSPoint)mouseLocation; - (NSPoint)draggingLocation;
- (BOOL)hasPrefix:(id)p; - (const char *)UTF8String;
- (void)pasteboard:(id)pb item:(id)it provideDataForType:(id)t;
+ (id)defaultCenter; - (void)addObserver:(id)o selector:(SEL)s name:(id)n object:(id)obj;
- (id)item; - (NSRect)draggingFrame; - (id)snowContents;
- (NSDragOperation)draggingSession:(id)s sourceOperationMaskForDraggingContext:(NSInteger)c;
- (void)draggingSession:(id)s willBeginAtPoint:(NSPoint)p;
- (void)draggingSession:(id)s movedToPoint:(NSPoint)p;
- (void)draggingSession:(id)s endedAtPoint:(NSPoint)p operation:(NSDragOperation)op;
- (BOOL)ignoreModifierKeysForDraggingSession:(id)s;
- (id)windows; - (NSInteger)level; - (BOOL)ignoresMouseEvents; - (BOOL)isVisible; - (id)parentWindow;
- (NSRect)frame; - (NSInteger)windowNumber; - (id)contentView; - (id)registeredDraggedTypes;
+ (id)scheduledTimerWithTimeInterval:(double)t target:(id)o selector:(SEL)s userInfo:(id)u repeats:(BOOL)r;
+ (id)sharedApplication; + (id)currentRunLoop; - (void)addTimer:(id)t forMode:(id)m; - (void)invalidate;
@end

extern void *class_getInstanceMethod(Class_t, SEL_t);
extern void *method_getImplementation(void *);
extern void *method_setImplementation(void *, void *);
extern const char *class_getName(Class_t);
extern Class_t class_getSuperclass(Class_t);
extern const char *sel_getName(SEL);

static int dnd_log_on = -1;
static void dlog_str(const char *what, id str);
static void dlog(const char *fmt, double a, double b) {
  if (dnd_log_on < 0) dnd_log_on = getenv("SNOW_DND_LOG") != NULL;
  if (!dnd_log_on) return;
  char buf[256];
  int n = snprintf(buf, sizeof buf, fmt, a, b);
  if (n > 0) write(2, buf, (size_t)n);
}
#define C(n) ((Class)objc_getClass(n))

/* ---------------- NSDraggingItem (10.7) ---------------- */
EXPORT_CLASS @interface NSDraggingItem : NSObject {
  id _writer; NSRect _frame; id _contents; void *_provider;
} @end
@implementation NSDraggingItem
- (id)initWithPasteboardWriter:(id)w {
  if ((self = [super init])) _writer = [w retain];
  return self;
}
- (id)item { return _writer; }
- (NSRect)draggingFrame { return _frame; }
- (void)setDraggingFrame:(NSRect)f { _frame = f; }
- (void)setDraggingFrame:(NSRect)f contents:(id)c {
  _frame = f;
  if (c != _contents) { [c retain]; [_contents release]; _contents = c; }
}
- (id)snowContents { return _contents; }
- (void *)imageComponentsProvider { return _provider; }
- (void)setImageComponentsProvider:(void *)b {
  if (_provider) _Block_release(_provider);
  _provider = b ? _Block_copy(b) : NULL;
}
- (id)imageComponents { return nil; }
- (void)dealloc {
  [_writer release]; [_contents release];
  if (_provider) _Block_release(_provider);
  [super dealloc];
}
@end

/* ---------------- pasteboard data from an NSPasteboardWriting object ---------------- */
EXPORT_CLASS @interface SnowPasteboardProvider : NSObject { id _writer; } @end
@implementation SnowPasteboardProvider
- (id)initWithWriter:(id)w { if ((self = [super init])) _writer = [w retain]; return self; }
- (void)pasteboard:(id)pb item:(id)item provideDataForType:(id)type {
  (void)pb;
  id v = [_writer pasteboardPropertyListForType:type];
  if (!v) return;
  if ([v isKindOfClass:C("NSData")]) [item setData:v forType:type];
  else if ([v isKindOfClass:C("NSString")]) [item setString:v forType:type];
  else [item setPropertyList:v forType:type];
}
- (void)pasteboardFinishedWithDataProvider:(id)pb { (void)pb; }
- (void)dealloc { [_writer release]; [super dealloc]; }
@end

/* Providers and items of the last drag stay alive until the next one: a destination in
   another process (the Finder) may ask for a promised file after the drag has ended. */
static id g_keep;

/* ---------------- the session: 10.6 drag source ---------------- */
EXPORT_CLASS @interface SnowDraggingSession : NSObject {
  @public id view, source, items, event, pasteboard;
  BOOL animates; NSInteger formation; NSInteger leader;
  NSPoint endPoint; NSDragOperation endOp;
} @end
@implementation SnowDraggingSession
/* NSDraggingSession (10.7) */
- (id)draggingPasteboard { return pasteboard; }
- (BOOL)animatesToStartingPositionsOnCancelOrFail { return animates; }
- (void)setAnimatesToStartingPositionsOnCancelOrFail:(BOOL)b { animates = b; }
- (NSInteger)draggingFormation { return formation; }
- (void)setDraggingFormation:(NSInteger)f { formation = f; }
- (NSInteger)draggingLeaderIndex { return leader; }
- (void)setDraggingLeaderIndex:(NSInteger)i { leader = i; }
- (NSInteger)draggingSequenceNumber { return 0; }
- (NSPoint)draggingLocation { return [C("NSEvent") mouseLocation]; }
- (void)enumerateDraggingItemsWithOptions:(NSUInteger)o forView:(id)v classes:(id)c
                            searchOptions:(id)so usingBlock:(void *)b {
  (void)o; (void)v; (void)c; (void)so; (void)b;
}

/* 10.6 informal NSDraggingSource, forwarded to the 10.7 source */
- (NSDragOperation)draggingSourceOperationMaskForLocal:(BOOL)local {
  if (![source respondsToSelector:@selector(draggingSession:sourceOperationMaskForDraggingContext:)])
    return local ? 0xffffffffffffffffUL : 1 /* Copy */;
  /* NSDraggingContextOutsideApplication = 0, WithinApplication = 1 */
  NSDragOperation op = [source draggingSession:self sourceOperationMaskForDraggingContext:local ? 1 : 0];
  /* Views answers NSDragOperationEvery. Another application must not move or delete what
     Chromium drags: the 10.6 Finder moved the file when a file:// page's location icon was
     dropped in a folder. */
  if (!local && (op & (1 | 2 | 4))) op &= ~(NSDragOperation)(16 | 32);   /* Move, Delete */
  return op;
}
- (void)draggedImage:(id)img beganAt:(NSPoint)p {
  (void)img;
  dlog("libsnow: drag began at %.0f,%.0f\n", p.x, p.y);
  if ([source respondsToSelector:@selector(draggingSession:willBeginAtPoint:)])
    [source draggingSession:self willBeginAtPoint:[C("NSEvent") mouseLocation]];
}
- (void)draggedImage:(id)img movedTo:(NSPoint)p {
  (void)img;
  dlog("libsnow: drag moved to %.0f,%.0f\n", p.x, p.y);
  if ([source respondsToSelector:@selector(draggingSession:movedToPoint:)])
    [source draggingSession:self movedToPoint:[C("NSEvent") mouseLocation]];
}
- (void)draggedImage:(id)img endedAt:(NSPoint)p operation:(NSDragOperation)op {
  (void)img; (void)p;
  /* 10.6 reports where the image is; 10.7 reports where the mouse is. */
  endPoint = [C("NSEvent") mouseLocation];
  endOp = op;
  dlog("libsnow: drag ended at %.0f,%.0f", endPoint.x, endPoint.y);
  dlog(" operation %.0f\n", (double)op, 0);
  /* Tell the source once the caller of beginDraggingSession... is back in its run loop. */
  id modes[3] = {(id)NSDefaultRunLoopMode, (id)NSEventTrackingRunLoopMode, (id)NSModalPanelRunLoopMode};
  [self performSelector:@selector(snowEnd) withObject:nil afterDelay:0
                inModes:[C("NSArray") arrayWithObjects:modes count:3]];
}
- (void)snowEnd {
  if ([source respondsToSelector:@selector(draggingSession:endedAtPoint:operation:)])
    [source draggingSession:self endedAtPoint:endPoint operation:endOp];
  /* The drag is over: drop what we hold of Chromium's objects. */
  [source release]; source = nil;
  [view release]; view = nil;
}
- (BOOL)ignoreModifierKeysWhileDragging {
  if ([source respondsToSelector:@selector(ignoreModifierKeysForDraggingSession:)])
    return [source ignoreModifierKeysForDraggingSession:self];
  return NO;
}
- (id)namesOfPromisedFilesDroppedAtDestination:(id)url { (void)url; return nil; }

- (void)snowRun {
  NSDraggingItem *first = nil;
  for (NSUInteger i = 0; i < [items count]; i++) {
    NSDraggingItem *it = [items objectAtIndex:i];
    if ([it snowContents]) { first = it; break; }
  }
  if (!first && [items count]) first = [items objectAtIndex:0];
  NSRect f = first ? [first draggingFrame] : (NSRect){{0, 0}, {1, 1}};
  id c = [first snowContents], img = nil;
  if (c && [c isKindOfClass:C("NSImage")]) {
    img = [[c copy] autorelease];
  } else if (c && CFGetTypeID((CFTypeRef)c) == CGImageGetTypeID()) {
    img = [[[C("NSImage") alloc] initWithCGImage:(void *)c size:f.size] autorelease];
  }
  if (!img) {
    NSSize one = {1, 1};
    img = [[[C("NSImage") alloc] initWithSize:one] autorelease];
    if (f.size.width < 1 || f.size.height < 1) f.size = one;
  }
  if (f.size.width >= 1 && f.size.height >= 1) {
    NSSize s = [img size];
    if (s.width != f.size.width || s.height != f.size.height) {
      [img setScalesWhenResized:YES];
      [img setSize:f.size];
    }
  }
  /* dragImage:at: wants the image's lower-left corner in the view's coordinates. */
  NSPoint at = f.origin;
  if ([view isFlipped]) at.y += f.size.height;
  dlog("libsnow: drag begins, image at %.0f,%.0f\n", at.x, at.y);
  NSSize zero = {0, 0};
  [view dragImage:img at:at offset:zero event:event pasteboard:pasteboard source:self slideBack:animates];
}
- (void)dealloc {
  [view release]; [source release]; [items release]; [event release]; [pasteboard release];
  [super dealloc];
}
@end


static void dlog_str(const char *what, id str) {
  if (dnd_log_on <= 0) return;
  char buf[300];
  int n = snprintf(buf, sizeof buf, "%s %s\n", what, str ? [str UTF8String] : "(nil)");
  if (n > 0) write(2, buf, (size_t)n);
}

/* SNOW_DND_LOG: the app's windows once a second during a drag (what could be a destination) */
static id g_dump_timer;
EXPORT_CLASS @interface SnowDragDumper : NSObject @end
@implementation SnowDragDumper
- (void)dump:(id)t {
  (void)t;
  id ws = [[C("NSApplication") sharedApplication] windows];
  for (NSUInteger i = 0; i < [ws count]; i++) {
    id w = [ws objectAtIndex:i];
    if (![w isVisible]) continue;
    NSRect f = [w frame];
    id cv = [w contentView];
    char buf[300];
    int n = snprintf(buf, sizeof buf, "libsnow: dnd win %s #%ld level %ld ignoresMouse %d parent %d %.0f,%.0f %.0fx%.0f content %s types %lu\n",
                     class_getName((Class_t)object_getClass((id_t)w)), (long)[w windowNumber], (long)[w level],
                     (int)[w ignoresMouseEvents], [w parentWindow] != nil, f.origin.x, f.origin.y, f.size.width, f.size.height,
                     cv ? class_getName((Class_t)object_getClass((id_t)cv)) : "-",
                     cv ? (unsigned long)[[cv registeredDraggedTypes] count] : 0UL);
    if (n > 0) write(2, buf, (size_t)n);
  }
}
@end

/* -[NSView beginDraggingSessionWithItems:event:source:] */
static id begin_session(id view, SEL cmd, id items, id event, id source) {
  (void)cmd;
  Class pbi = C("NSPasteboardItem");
  id pb = [C("NSPasteboard") pasteboardWithName:(id)NSDragPboard];
  NSUInteger n = [items count];
  id keep = [[C("NSMutableArray") arrayWithCapacity:2 * n + 1] retain];
  id pbitems = [C("NSMutableArray") arrayWithCapacity:n];
  for (NSUInteger i = 0; i < n; i++) {
    id w = [[items objectAtIndex:i] item];
    if (!w) continue;
    if ([w isKindOfClass:pbi]) { [pbitems addObject:w]; continue; }
    id types = [w writableTypesForPasteboard:pb];
    if (dnd_log_on > 0) for (NSUInteger t = 0; t < [types count]; t++) dlog_str("libsnow: drag type", [types objectAtIndex:t]);
    id it = [[[pbi alloc] init] autorelease];
    id prov = [[[SnowPasteboardProvider alloc] initWithWriter:w] autorelease];
    /* Data is written now: 10.6's drag destinations don't see types that are only promised
       through a data provider. The Pasteboard Manager's file promises are the exception (asking
       for them writes the file), so they stay with the provider. (Neither 124 nor 127 makes
       one in a views drag: SetFileContents is a stub there; downloads carry their path.) */
    id lazy = [C("NSMutableArray") arrayWithCapacity:2];
    for (NSUInteger t = 0; t < [types count]; t++) {
      id type = [types objectAtIndex:t];
      if ([type hasPrefix:@"com.apple.pasteboard.promised-file"]) [lazy addObject:type];
      else [prov pasteboard:pb item:it provideDataForType:type];
    }
    if ([lazy count]) [it setDataProvider:prov forTypes:lazy];
    [pbitems addObject:it];
    [keep addObject:prov];
  }
  [pb clearContents];
  BOOL ok = [pb writeObjects:pbitems];
  [keep addObject:pbitems];
  [g_keep release];
  g_keep = keep;
  dlog("libsnow: beginDraggingSession: %.0f items, written %.0f\n", (double)n, (double)ok);

  SnowDraggingSession *s = [[SnowDraggingSession alloc] init];
  s->view = [view retain];
  s->source = [source retain];
  s->items = [items retain];
  s->event = [event retain];
  s->pasteboard = [pb retain];
  s->animates = YES;
  if (dnd_log_on > 0) {
    id d = [[[SnowDragDumper alloc] init] autorelease];
    g_dump_timer = [C("NSTimer") scheduledTimerWithTimeInterval:1.0 target:d selector:@selector(dump:) userInfo:nil repeats:YES];
    [[C("NSRunLoop") currentRunLoop] addTimer:g_dump_timer forMode:(id)NSEventTrackingRunLoopMode];
  }
  [s snowRun];
  if (g_dump_timer) { [g_dump_timer invalidate]; g_dump_timer = nil; }
  return [s autorelease];
}

/* SNOW_DND_LOG=1: log what drag destinations in the browser are asked and answer. */
#define NLOG 16
static struct { const char *cls, *sel; IMP_t orig; } logged[NLOG];
static NSUInteger dest_log(id self, SEL cmd, id info, int k) {
  int obj = strcmp(logged[k].sel, "draggingSourceOperationMaskForLocal:") != 0;
  NSPoint p = obj && info ? [info draggingLocation] : (NSPoint){0, 0};
  NSUInteger r = ((NSUInteger (*)(id, SEL, id))logged[k].orig)(self, cmd, info);
  char buf[256];
  int n = snprintf(buf, sizeof buf, "libsnow: dnd %s %s at %.0f,%.0f -> %lu\n",
                   class_getName((Class_t)object_getClass((id_t)self)), sel_getName(cmd), p.x, p.y, r);
  if (n > 0) write(2, buf, (size_t)n);
  return r;
}
#define LOGFN(k) static NSUInteger dest_log##k(id s, SEL c, id i) { return dest_log(s, c, i, k); }
LOGFN(0) LOGFN(1) LOGFN(2) LOGFN(3) LOGFN(4) LOGFN(5) LOGFN(6) LOGFN(7)
LOGFN(8) LOGFN(9) LOGFN(10) LOGFN(11) LOGFN(12) LOGFN(13) LOGFN(14) LOGFN(15)
static void *logfns[NLOG] = {dest_log0, dest_log1, dest_log2, dest_log3, dest_log4, dest_log5, dest_log6,
  dest_log7, dest_log8, dest_log9, dest_log10, dest_log11, dest_log12, dest_log13, dest_log14, dest_log15};
static void (*orig_ended)(id, SEL, id, NSPoint, NSUInteger);
static void log_ended(id self, SEL cmd, id img, NSPoint p, NSUInteger op) {
  char buf[160];
  int n = snprintf(buf, sizeof buf, "libsnow: dnd %s draggedImage:endedAt: %.0f,%.0f operation %lu\n",
                   class_getName((Class_t)object_getClass((id_t)self)), p.x, p.y, op);
  if (n > 0) write(2, buf, (size_t)n);
  orig_ended(self, cmd, img, p, op);
}
/* SNOW_DND_LOG: which views register as drag destinations */
static void (*orig_register)(id, SEL, id);
static void log_register(id self, SEL cmd, id types) {
  char buf[300];
  id w = [self window];
  int n = snprintf(buf, sizeof buf, "libsnow: dnd %s (window %s) registerForDraggedTypes: %lu types, first %s\n",
                   class_getName((Class_t)object_getClass((id_t)self)),
                   w ? class_getName((Class_t)object_getClass((id_t)w)) : "none", (unsigned long)[types count],
                   [types count] ? [[types objectAtIndex:0] UTF8String] : "-");
  if (n > 0) write(2, buf, (size_t)n);
  orig_register(self, cmd, types);
}
static void log_destinations(void) {
  const char *cls[] = {"WebContentsViewCocoa", "BridgedContentView"};
  const char *sel[] = {"draggingEntered:", "draggingUpdated:", "draggingExited:", "prepareForDragOperation:",
                       "performDragOperation:", "concludeDragOperation:", "draggingSourceOperationMaskForLocal:"};
  static int done;
  if (done++) return;
  int k = 0;
  Class_t wc = objc_getClass("WebContentsViewCocoa");
  void *em = wc ? class_getInstanceMethod(wc, sel_registerName("draggedImage:endedAt:operation:")) : NULL;
  if (em) orig_ended = method_setImplementation(em, (void *)log_ended);
  void *rm = class_getInstanceMethod(objc_getClass("NSView"), sel_registerName("registerForDraggedTypes:"));
  if (rm) orig_register = method_setImplementation(rm, (void *)log_register);
  for (int i = 0; i < 2; i++) for (int j = 0; j < 7 && k < NLOG; j++) {
    Class_t c = objc_getClass(cls[i]);
    void *m = c ? class_getInstanceMethod(c, sel_registerName(sel[j])) : NULL;
    if (!m || m == class_getInstanceMethod(class_getSuperclass(c), sel_registerName(sel[j]))) continue;
    logged[k].cls = cls[i]; logged[k].sel = sel[j];
    logged[k].orig = (IMP_t)method_setImplementation(m, logfns[k]);
    k++;
  }
}

@interface SnowDragLogStarter : NSObject @end
@implementation SnowDragLogStarter
- (void)start:(id)n { (void)n; log_destinations(); dlog("libsnow: dnd logging on\n", 0, 0); }
@end

__attribute__((constructor)) static void snow_dragging_init(void) {
  Class_t v = objc_getClass("NSView");
  SEL_t s = sel_registerName("beginDraggingSessionWithItems:event:source:");
  if (v && !class_respondsToSelector(v, s))
    class_addMethod(v, s, (IMP_t)begin_session, "@@:@@@");
  dlog("", 0, 0);
  if (dnd_log_on) {   /* Chromium's classes exist once the app has started */
    id o = [[SnowDragLogStarter alloc] init];
    [[C("NSNotificationCenter") defaultCenter] addObserver:o selector:@selector(start:)
        name:@"NSApplicationDidFinishLaunchingNotification" object:nil];
  }
}
