/* libsnow: Objective-C classes, constants and methods that 10.7 added and Chromium Legacy
 * uses without a runtime check (because Lion was its floor). Built without SDK headers. */
#include "snow.h"
typedef signed char BOOL;
typedef long NSInteger;
typedef unsigned long NSUInteger;
typedef struct { NSInteger majorVersion, minorVersion, patchVersion; } NSOperatingSystemVersion;

__attribute__((objc_root_class)) @interface SnowDecl { Class isa; } @end
@interface NSObject { Class isa; } + (id)alloc; - (id)init; @end
@interface NSResponder : NSObject @end
@interface NSString : NSObject @end

/* ---- classes 10.6 doesn't have (made inert; see snow_make_inert) ---- */
#define STUB(name, super) __attribute__((visibility("default"))) @interface name : super @end @implementation name @end
STUB(NSPopover, NSResponder)
/* NSDraggingItem: see dragging.m */
STUB(CIDetector, NSObject)
STUB(AVCaptureDeviceDiscoverySession, NSObject)
STUB(AVCapturePhotoOutput, NSObject)
STUB(AVCapturePhotoSettings, NSObject)
STUB(AVCaptureStillImageOutput, NSObject)
STUB(AVSampleBufferDisplayLayer, NSObject)

/* ---- string constants ---- */
#define K(name) EXPORT NSString *const name = @#name;
K(NSAccessibilityAnnouncementKey) K(NSAccessibilityAnnouncementRequestedNotification)
K(NSPreferredScrollerStyleDidChangeNotification) K(NSWindowDidChangeBackingPropertiesNotification)
K(NSWindowDidEnterFullScreenNotification) K(NSWindowDidExitFullScreenNotification)
K(NSWindowWillEnterFullScreenNotification) K(NSWindowWillExitFullScreenNotification)
K(CIDetectorAccuracy) K(CIDetectorAccuracyHigh) K(CIDetectorAccuracyLow) K(CIDetectorTypeFace)
K(AVCaptureDeviceTypeBuiltInWideAngleCamera) K(AVCaptureDeviceTypeExternalUnknown)
K(AVCaptureDeviceWasConnectedNotification) K(AVCaptureDeviceWasDisconnectedNotification)
K(AVCaptureSessionErrorKey) K(AVCaptureSessionRuntimeErrorNotification) K(AVLayerVideoGravityResize)
K(AVVideoCodecKey) K(AVVideoCodecTypeJPEG) K(AVVideoScalingModeKey) K(AVVideoScalingModeResizeAspectFill)
EXPORT NSString *const AVMediaTypeAudio = @"soun";
EXPORT NSString *const AVMediaTypeVideo = @"vide";
EXPORT NSString *const AVMediaTypeMuxed = @"muxx";
EXPORT NSString *const kODAttributeTypeMetaRecordName = @"dsAttrTypeStandard:AppleMetaRecordName";
EXPORT NSString *const kSecPolicyOid = @"SecPolicyOid";
EXPORT NSString *const kSecPolicyAppleSSL = @"1.2.840.113635.100.1.3";
/* Keychain item accessibility (10.9; weak in Chromium 127's passkey enclave code, which puts
 * them in a query without a null check). The values are the attribute's real names; 10.6's
 * keychain doesn't know them and fails the query, which that code handles. */
EXPORT NSString *const kSecAttrAccessible = @"pdmn";
EXPORT NSString *const kSecAttrAccessibleWhenUnlocked = @"ak";
/* Wide-gamut and HDR colour spaces (10.11-10.14) that Chromium names for CALayer colours and
 * IOSurfaces when it composites on the GPU: 10.6 gets sRGB (or linear RGB) for each. */
EXPORT NSString *const kCGColorSpaceExtendedSRGB = @"kCGColorSpaceSRGB";
EXPORT NSString *const kCGColorSpaceDisplayP3 = @"kCGColorSpaceSRGB";
EXPORT NSString *const kCGColorSpaceITUR_2020_PQ = @"kCGColorSpaceSRGB";
EXPORT NSString *const kCGColorSpaceITUR_2020_HLG = @"kCGColorSpaceSRGB";
EXPORT NSString *const kCGColorSpaceExtendedLinearSRGB = @"kCGColorSpaceGenericRGBLinear";
K(kCMFormatDescriptionColorPrimaries_DCI_P3) K(kCMFormatDescriptionColorPrimaries_ITU_R_2020)
K(kCMFormatDescriptionColorPrimaries_P3_D65) K(kCMFormatDescriptionExtension_ContentLightLevelInfo)
K(kCMFormatDescriptionExtension_Depth) K(kCMFormatDescriptionExtension_FormatName)
K(kCMFormatDescriptionExtension_FullRangeVideo) K(kCMFormatDescriptionExtension_MasteringDisplayColorVolume)
K(kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms)
K(kCMFormatDescriptionTransferFunction_ITU_R_2020) K(kCMFormatDescriptionTransferFunction_ITU_R_2100_HLG)
K(kCMFormatDescriptionTransferFunction_Linear) K(kCMFormatDescriptionTransferFunction_SMPTE_ST_2084_PQ)
K(kCMFormatDescriptionTransferFunction_SMPTE_ST_428_1) K(kCMFormatDescriptionTransferFunction_sRGB)
K(kCMFormatDescriptionYCbCrMatrix_ITU_R_2020) K(kCMSampleAttachmentKey_DisplayImmediately)
K(kCMSampleAttachmentKey_IsDependedOnByOthers) K(kCMSampleAttachmentKey_NotSync)

/* ---- helpers ---- */
extern Class_t class_getSuperclass(Class_t);
extern void *class_getInstanceMethod(Class_t, SEL_t);
extern const char *method_getTypeEncoding(void *);
#define CLS(n) objc_getClass(n)
#define SEL(n) sel_registerName(n)

/* Add only where the class doesn't already respond: never override something 10.6 has. */
static void add(const char *cls, BOOL meta, const char *sel, void *imp, const char *types) {
  Class_t c = meta ? objc_getMetaClass(cls) : objc_getClass(cls);
  if (!c) return;
  SEL_t s = SEL(sel);
  if (class_respondsToSelector(c, s)) return;
  class_addMethod(c, s, (IMP_t)imp, types);
}

/* inert stubs: unknown messages return nil/0 instead of raising */
static id_t stub_sig(id_t self, SEL_t cmd, SEL_t s) {
  (void)cmd;
  void *m = class_getInstanceMethod(object_getClass(self), s);
  const char *t = m ? method_getTypeEncoding(m) : "@@:";
  return MSG(id_t, id_t, SEL_t, const char *)((id_t)CLS("NSMethodSignature"), SEL("signatureWithObjCTypes:"), t);
}
extern const char *sel_getName(SEL_t);
extern const char *class_getName(Class_t);
int snprintf(char *, size_t, const char *, ...);
static void stub_fwd(id_t self, SEL_t cmd, id_t inv) {
  (void)cmd;
  static uint8_t zero[64];
  SEL_t s = MSG(SEL_t, id_t, SEL_t)(inv, SEL("selector"));
  char buf[256];
  int n = snprintf(buf, sizeof buf, "libsnow: [%s %s] not implemented on 10.6, returning 0\n",
                   class_getName(object_getClass(self)), sel_getName(s));
  if (n > 0) write(2, buf, (size_t)n);
  MSG(void, id_t, SEL_t, void *)(inv, SEL("setReturnValue:"), zero);
}
static void snow_make_inert(const char *name) {
  Class_t c = objc_getClass(name), m = objc_getMetaClass(name);
  class_addMethod(c, SEL("methodSignatureForSelector:"), (IMP_t)stub_sig, "@@::");
  class_addMethod(c, SEL("forwardInvocation:"), (IMP_t)stub_fwd, "v@:@");
  class_addMethod(m, SEL("methodSignatureForSelector:"), (IMP_t)stub_sig, "@@::");
  class_addMethod(m, SEL("forwardInvocation:"), (IMP_t)stub_fwd, "v@:@");
}

/* ---- 10.7 method implementations ---- */
static CGFloat one(id_t s, SEL_t c) { (void)s; (void)c; return 1.0; }
static CGFloat zero_f(id_t s, SEL_t c) { (void)s; (void)c; return 0.0; }
static NSInteger zero_i(id_t s, SEL_t c) { (void)s; (void)c; return 0; }
static BOOL no(id_t s, SEL_t c) { (void)s; (void)c; return 0; }
static void nop(id_t s, SEL_t c) { (void)s; (void)c; }
static void nop1(id_t s, SEL_t c, void *a) { (void)s; (void)c; (void)a; }
static void nop2(id_t s, SEL_t c, void *a, void *b) { (void)s; (void)c; (void)a; (void)b; }
static void nop_f(id_t s, SEL_t c, CGFloat a) { (void)s; (void)c; (void)a; }
static id_t nil1(id_t s, SEL_t c, void *a) { (void)s; (void)c; (void)a; return 0; }
static id_t nil3(id_t s, SEL_t c, void *a, void *b, void *d) { (void)s; (void)c; (void)a; (void)b; (void)d; return 0; }
static CGRect rect_id(id_t s, SEL_t c, CGRect r) { (void)s; (void)c; return r; }
static CGPoint point_id(id_t s, SEL_t c, CGPoint p) { (void)s; (void)c; return p; }
static CGSize size_id(id_t s, SEL_t c, CGSize z) { (void)s; (void)c; return z; }
extern double floor(double), ceil(double);
static CGRect rect_align(id_t s, SEL_t c, CGRect r, uint64_t opts) {
  (void)s; (void)c; (void)opts;
  double x0 = floor(r.origin.x), y0 = floor(r.origin.y);
  double x1 = ceil(r.origin.x + r.size.width), y1 = ceil(r.origin.y + r.size.height);
  CGRect o = {{x0, y0}, {x1 - x0, y1 - y0}};
  return o;
}
/* NSWindow -convertRectToScreen: via the 10.6 -convertBaseToScreen: */
static CGRect win_rect_to_screen(id_t w, SEL_t c, CGRect r) {
  (void)c;
  r.origin = MSG(CGPoint, id_t, SEL_t, CGPoint)(w, SEL("convertBaseToScreen:"), r.origin);
  return r;
}
static CGRect win_rect_from_screen(id_t w, SEL_t c, CGRect r) {
  (void)c;
  r.origin = MSG(CGPoint, id_t, SEL_t, CGPoint)(w, SEL("convertScreenToBase:"), r.origin);
  return r;
}
static CGPoint win_point_to_screen(id_t w, SEL_t c, CGPoint p) {
  (void)c; return MSG(CGPoint, id_t, SEL_t, CGPoint)(w, SEL("convertBaseToScreen:"), p);
}
static CGPoint win_point_from_screen(id_t w, SEL_t c, CGPoint p) {
  (void)c; return MSG(CGPoint, id_t, SEL_t, CGPoint)(w, SEL("convertScreenToBase:"), p);
}
static id_t ibeam(id_t s, SEL_t c) { (void)s; (void)c; return MSG(id_t, id_t, SEL_t)((id_t)CLS("NSCursor"), SEL("IBeamCursor")); }
static BOOL str_contains(id_t s, SEL_t c, id_t other) {
  (void)c;
  CFRange r = MSG(CFRange, id_t, SEL_t, id_t)(s, SEL("rangeOfString:"), other);
  return r.location != kCFNotFound;
}
static id_t str_cap(id_t s, SEL_t c) { (void)c; return MSG(id_t, id_t, SEL_t)(s, SEL("capitalizedString")); }
static id_t str_low(id_t s, SEL_t c) { (void)c; return MSG(id_t, id_t, SEL_t)(s, SEL("lowercaseString")); }
static id_t str_up(id_t s, SEL_t c) { (void)c; return MSG(id_t, id_t, SEL_t)(s, SEL("uppercaseString")); }
static id_t srgb(id_t s, SEL_t c, CGFloat r, CGFloat g, CGFloat b, CGFloat a) {
  (void)s; (void)c;
  return MSG(id_t, id_t, SEL_t, CGFloat, CGFloat, CGFloat, CGFloat)((id_t)CLS("NSColor"),
             SEL("colorWithDeviceRed:green:blue:alpha:"), r, g, b, a);
}
static BOOL fm_mkdir(id_t fm, SEL_t c, id_t url, BOOL inter, id_t attrs, id_t *err) {
  (void)c;
  id_t path = MSG(id_t, id_t, SEL_t)(url, SEL("path"));
  return MSG(BOOL, id_t, SEL_t, id_t, BOOL, id_t, id_t *)(fm,
             SEL("createDirectoryAtPath:withIntermediateDirectories:attributes:error:"), path, inter, attrs, err);
}
/* NSAnimationContext +runAnimationGroup:completionHandler: — run both blocks right away */
static void anim_group(id_t s, SEL_t c, struct Block_layout *changes, struct Block_layout *done) {
  (void)s; (void)c;
  id_t ctx = MSG(id_t, id_t, SEL_t)((id_t)CLS("NSAnimationContext"), SEL("currentContext"));
  if (changes) ((void (*)(void *, id_t))changes->invoke)(changes, ctx);
  if (done) ((void (*)(void *))done->invoke)(done);
}
static NSOperatingSystemVersion os_version(void) {
  char buf[32] = {0}; size_t n = sizeof buf - 1;
  NSOperatingSystemVersion v = {10, 6, 0};
  if (sysctlbyname("kern.osrelease", buf, &n, NULL, 0) == 0) {   /* "10.8.0" -> 10.6.8 */
    int major = 0, minor = 0; const char *p = buf;
    while (*p >= '0' && *p <= '9') major = major * 10 + (*p++ - '0');
    if (*p == '.') { p++; while (*p >= '0' && *p <= '9') minor = minor * 10 + (*p++ - '0'); }
    v.minorVersion = major - 4; v.patchVersion = minor;
  }
  return v;
}
static NSOperatingSystemVersion pi_version(id_t s, SEL_t c) { (void)s; (void)c; return os_version(); }
static BOOL pi_atleast(id_t s, SEL_t c, NSOperatingSystemVersion want) {
  (void)s; (void)c;
  NSOperatingSystemVersion v = os_version();
  if (v.majorVersion != want.majorVersion) return v.majorVersion > want.majorVersion;
  if (v.minorVersion != want.minorVersion) return v.minorVersion > want.minorVersion;
  return v.patchVersion >= want.patchVersion;
}
/* Objective-C subscripting (10.8 Foundation) */
static id_t arr_at(id_t a, SEL_t c, NSUInteger i) { (void)c; return MSG(id_t, id_t, SEL_t, NSUInteger)(a, SEL("objectAtIndex:"), i); }
static void marr_set(id_t a, SEL_t c, id_t o, NSUInteger i) {
  (void)c;
  NSUInteger n = MSG(NSUInteger, id_t, SEL_t)(a, SEL("count"));
  if (i == n) MSG(void, id_t, SEL_t, id_t)(a, SEL("addObject:"), o);
  else MSG(void, id_t, SEL_t, NSUInteger, id_t)(a, SEL("replaceObjectAtIndex:withObject:"), i, o);
}
static id_t dict_get(id_t d, SEL_t c, id_t k) { (void)c; return MSG(id_t, id_t, SEL_t, id_t)(d, SEL("objectForKey:"), k); }
static void mdict_set(id_t d, SEL_t c, id_t o, id_t k) {
  (void)c;
  if (o) MSG(void, id_t, SEL_t, id_t, id_t)(d, SEL("setObject:forKey:"), o, k);
  else MSG(void, id_t, SEL_t, id_t)(d, SEL("removeObjectForKey:"), k);
}

static id_t nil0(id_t s, SEL_t c) { (void)s; (void)c; return 0; }
static void nop3(id_t s, SEL_t c, void *a, void *b, void *d) { (void)s; (void)c; (void)a; (void)b; (void)d; }

/* NSColor: 10.7 lets RGB components be read from any RGB-model color, incl. custom color
   spaces such as sRGB. 10.6's NSColorSpaceColor raises; answer from -getComponents:. */
static void cs_comps(id_t c, CGFloat *out) {
  NSInteger n = MSG(NSInteger, id_t, SEL_t)(c, SEL("numberOfComponents"));
  CGFloat v[8] = {0, 0, 0, 1, 0, 0, 0, 0};
  if (n > 0 && n <= 8) MSG(void, id_t, SEL_t, CGFloat *)(c, SEL("getComponents:"), v);
  if (n == 2) { out[0] = out[1] = out[2] = v[0]; out[3] = v[1]; }        /* gray + alpha */
  else { out[0] = v[0]; out[1] = v[1]; out[2] = v[2]; out[3] = n >= 4 ? v[n - 1] : 1.0; }
}
static CGFloat cs_red(id_t c, SEL_t s) { (void)s; CGFloat o[4]; cs_comps(c, o); return o[0]; }
static CGFloat cs_green(id_t c, SEL_t s) { (void)s; CGFloat o[4]; cs_comps(c, o); return o[1]; }
static CGFloat cs_blue(id_t c, SEL_t s) { (void)s; CGFloat o[4]; cs_comps(c, o); return o[2]; }
static void cs_rgba(id_t c, SEL_t s, CGFloat *r, CGFloat *g, CGFloat *b, CGFloat *a) {
  (void)s; CGFloat o[4]; cs_comps(c, o);
  if (r) *r = o[0]; if (g) *g = o[1]; if (b) *b = o[2]; if (a) *a = o[3];
}
static void color_fixes(void) {
  Class_t c = objc_getClass("NSColorSpaceColor");
  if (!c) return;
  class_addMethod(c, SEL("redComponent"), (IMP_t)cs_red, "d@:");
  class_addMethod(c, SEL("greenComponent"), (IMP_t)cs_green, "d@:");
  class_addMethod(c, SEL("blueComponent"), (IMP_t)cs_blue, "d@:");
  class_addMethod(c, SEL("getRed:green:blue:alpha:"), (IMP_t)cs_rgba, "v@:^d^d^d^d");
}

/* NSWindow: on 10.6, ordering out a child window that is still attached can take the parent
   window with it (seen when Chromium closes the omnibox popup: the browser window vanished).
   Detach child windows from their parent before they are ordered out. */
extern void *method_getImplementation(void *);
extern void *method_setImplementation(void *, void *);
static void (*orig_orderOut)(id_t, SEL_t, id_t);
static void (*orig_orderWindow)(id_t, SEL_t, NSInteger, NSInteger);
static void detach_from_parent(id_t w) {
  id_t parent = MSG(id_t, id_t, SEL_t)(w, SEL("parentWindow"));
  if (parent) MSG(void, id_t, SEL_t, id_t)(parent, SEL("removeChildWindow:"), w);
}
static void snow_orderOut(id_t w, SEL_t c, id_t sender) { detach_from_parent(w); orig_orderOut(w, c, sender); }
static void snow_orderWindow(id_t w, SEL_t c, NSInteger place, NSInteger rel) {
  if (place == 0 /* NSWindowOut */) detach_from_parent(w);
  orig_orderWindow(w, c, place, rel);
}
/* Emoji in the browser's own UI (tab titles, omnibox, bookmarks): gfx::GetFallbackFont asks
   for the family "Apple Color Emoji" (10.7+) for any text with emoji, through
   -[NSFontManager fontWithFamily:traits:weight:size:]. Where 10.6 has no such family, answer
   with the emoji font libsnow registers (emoji.c): Noto Color Emoji, or Noto Emoji in a build
   without it. Blink's emoji-presentation lookup uses the same family name and gets the same font. */
static id_t (*orig_fontWithFamily)(id_t, SEL_t, id_t, NSUInteger, NSInteger, CGFloat);
static id_t snow_fontWithFamily(id_t fm, SEL_t c, id_t family, NSUInteger traits, NSInteger weight, CGFloat size) {
  id_t f = orig_fontWithFamily(fm, c, family, traits, weight, size);
  if (!f && family && MSG(BOOL, id_t, SEL_t, id_t)(family, SEL("isEqualToString:"), (id_t)@"Apple Color Emoji")) {
    f = orig_fontWithFamily(fm, c, (id_t)@"Noto Color Emoji", traits, weight, size);
    if (!f) f = orig_fontWithFamily(fm, c, (id_t)@"Noto Emoji", traits, weight, size);
  }
  return f;
}
/* On 10.6 Blink matches CSS families, and its emoji-presentation lookup of "Apple Color Emoji"
   (U+2728, U+2764 U+FE0F, keycaps...), with NSFontManager (MatchNSFontFamily): it asks
   fontWithFamily: only for a family availableMembersOfFontFamily: knows. Answer that one too. */
static id_t (*orig_membersOfFamily)(id_t, SEL_t, id_t);
static id_t snow_membersOfFamily(id_t fm, SEL_t c, id_t family) {
  id_t a = orig_membersOfFamily(fm, c, family);
  if ((!a || !MSG(NSUInteger, id_t, SEL_t)(a, SEL("count"))) && family &&
      MSG(BOOL, id_t, SEL_t, id_t)(family, SEL("isEqualToString:"), (id_t)@"Apple Color Emoji")) {
    a = orig_membersOfFamily(fm, c, (id_t)@"Noto Color Emoji");
    if (!a || !MSG(NSUInteger, id_t, SEL_t)(a, SEL("count"))) a = orig_membersOfFamily(fm, c, (id_t)@"Noto Emoji");
  }
  return a;
}
static void font_fixes(void) {
  void *m = class_getInstanceMethod(objc_getClass("NSFontManager"), SEL("fontWithFamily:traits:weight:size:"));
  if (m) orig_fontWithFamily = method_setImplementation(m, (void *)snow_fontWithFamily);
  m = class_getInstanceMethod(objc_getClass("NSFontManager"), SEL("availableMembersOfFontFamily:"));
  if (m) orig_membersOfFamily = method_setImplementation(m, (void *)snow_membersOfFamily);
}

static void window_fixes(void) {
  Class_t c = objc_getClass("NSWindow");
  void *m = class_getInstanceMethod(c, SEL("orderOut:"));
  if (m) orig_orderOut = method_setImplementation(m, (void *)snow_orderOut);
  m = class_getInstanceMethod(c, SEL("orderWindow:relativeTo:"));
  if (m) orig_orderWindow = method_setImplementation(m, (void *)snow_orderWindow);
}

/* Private AppKit hooks Chromium swizzles at startup (NOTREACHED if missing). */
static void private_hooks(void) {
  if (!objc_getClass("_NSServicesMenuUpdater")) {
    Class_t c = objc_allocateClassPair(objc_getClass("NSObject"), "_NSServicesMenuUpdater", 0);
    if (c) objc_registerClassPair(c);
  }
  add("_NSServicesMenuUpdater", 0, "populateMenu:withServiceEntries:forDisplay:", nop3, "v@:@@c");
  if (!objc_getClass("_NSServiceEntry")) {
    Class_t c = objc_allocateClassPair(objc_getClass("NSObject"), "_NSServiceEntry", 0);
    if (c) objc_registerClassPair(c);
  }
  add("_NSServiceEntry", 0, "bundleIdentifier", nil0, "@@:");
}

__attribute__((constructor)) static void snow_objc_init(void) {
  private_hooks();
  color_fixes();
  window_fixes();
  font_fixes();
  const char *inert[] = {"NSPopover", "NSDraggingItem", "SnowDraggingSession", "CIDetector", "AVCaptureDevice",
    "AVCaptureDeviceDiscoverySession", "AVCaptureDeviceInput", "AVCapturePhotoOutput",
    "AVCapturePhotoSettings", "AVCaptureSession", "AVCaptureStillImageOutput",
    "AVCaptureVideoDataOutput", "AVSampleBufferDisplayLayer", "AVCaptureConnection"};
  for (unsigned i = 0; i < sizeof inert / sizeof *inert; i++) snow_make_inert(inert[i]);

  /* HiDPI: 10.6 is always 1x */
  add("NSWindow", 0, "backingScaleFactor", one, "d@:");
  add("NSScreen", 0, "backingScaleFactor", one, "d@:");
  add("CALayer", 0, "contentsScale", one, "d@:");
  add("CALayer", 0, "setContentsScale:", nop_f, "v@:d");
  const char *backing[] = {"NSView", "NSWindow", "NSScreen"};
  for (int i = 0; i < 3; i++) {
    add(backing[i], 0, "convertRectToBacking:", rect_id, "{CGRect={CGPoint=dd}{CGSize=dd}}@:{CGRect={CGPoint=dd}{CGSize=dd}}");
    add(backing[i], 0, "convertRectFromBacking:", rect_id, "{CGRect={CGPoint=dd}{CGSize=dd}}@:{CGRect={CGPoint=dd}{CGSize=dd}}");
    add(backing[i], 0, "convertPointToBacking:", point_id, "{CGPoint=dd}@:{CGPoint=dd}");
    add(backing[i], 0, "convertPointFromBacking:", point_id, "{CGPoint=dd}@:{CGPoint=dd}");
    add(backing[i], 0, "convertSizeToBacking:", size_id, "{CGSize=dd}@:{CGSize=dd}");
    add(backing[i], 0, "convertSizeFromBacking:", size_id, "{CGSize=dd}@:{CGSize=dd}");
    add(backing[i], 0, "backingAlignedRect:options:", rect_align, "{CGRect={CGPoint=dd}{CGSize=dd}}@:{CGRect={CGPoint=dd}{CGSize=dd}}Q");
  }
  /* NSWindow 10.7 */
  add("NSWindow", 0, "convertRectToScreen:", win_rect_to_screen, "{CGRect={CGPoint=dd}{CGSize=dd}}@:{CGRect={CGPoint=dd}{CGSize=dd}}");
  add("NSWindow", 0, "convertRectFromScreen:", win_rect_from_screen, "{CGRect={CGPoint=dd}{CGSize=dd}}@:{CGRect={CGPoint=dd}{CGSize=dd}}");
  add("NSWindow", 0, "convertPointToScreen:", win_point_to_screen, "{CGPoint=dd}@:{CGPoint=dd}");
  add("NSWindow", 0, "convertPointFromScreen:", win_point_from_screen, "{CGPoint=dd}@:{CGPoint=dd}");
  add("NSWindow", 0, "animationBehavior", zero_i, "q@:");
  add("NSWindow", 0, "setAnimationBehavior:", nop1, "v@:q");
  /* toggleFullScreen: (10.7) is implemented in titlebar.c */
  add("NSWindow", 0, "setRestorable:", nop1, "v@:c");
  add("NSWindow", 0, "setRestorationClass:", nop1, "v@:#");
  add("NSWindow", 0, "invalidateRestorableState", nop, "v@:");
  /* NSResponder state restoration */
  add("NSResponder", 0, "encodeRestorableStateWithCoder:", nop1, "v@:@");
  add("NSResponder", 0, "restoreStateWithCoder:", nop1, "v@:@");
  add("NSResponder", 0, "invalidateRestorableState", nop, "v@:");
  /* Scrolling and trackpad gestures (NSEvent phases, precise deltas...): gestures.m */
  /* Views */
  add("NSView", 0, "setTranslatesAutoresizingMaskIntoConstraints:", nop1, "v@:c");
  add("NSView", 0, "removeConstraints:", nop1, "v@:@");
  add("NSView", 0, "setContentHuggingPriority:forOrientation:", nop2, "v@:fq");
  /* beginDraggingSessionWithItems:event:source: (10.7) is implemented in dragging.m */
  add("NSView", 0, "layerContentsRedrawPolicy", zero_i, "q@:");
  add("NSScrollView", 0, "setHorizontalScrollElasticity:", nop1, "v@:q");
  add("NSScrollView", 0, "setVerticalScrollElasticity:", nop1, "v@:q");
  add("NSScrollView", 0, "setScrollerStyle:", nop1, "v@:q");
  add("NSScroller", 1, "preferredScrollerStyle", zero_i, "q@:");
  add("NSCursor", 1, "IBeamCursorForVerticalLayout", ibeam, "@@:");
  add("NSSpellChecker", 0, "dismissCorrectionIndicatorForView:", nop1, "v@:@");
  add("NSSpellChecker", 0, "preventsAutocorrectionBeforeString:language:", no, "c@:@@");
  const char *spell[] = {"isAutomaticTextReplacementEnabled", "isAutomaticSpellingCorrectionEnabled",
    "isAutomaticQuoteSubstitutionEnabled", "isAutomaticDashSubstitutionEnabled",
    "isAutomaticCapitalizationEnabled", "isAutomaticPeriodSubstitutionEnabled",
    "isAutomaticTextCompletionEnabled"};
  for (unsigned i = 0; i < sizeof spell / sizeof *spell; i++) add("NSSpellChecker", 1, spell[i], no, "c@:");
  add("NSAnimationContext", 1, "runAnimationGroup:completionHandler:", anim_group, "v@:@?@?");
  add("NSColor", 1, "colorWithSRGBRed:green:blue:alpha:", srgb, "@@:dddd");
  /* Foundation */
  add("NSFileManager", 0, "createDirectoryAtURL:withIntermediateDirectories:attributes:error:", fm_mkdir, "c@:@c@^@");
  add("NSString", 0, "containsString:", str_contains, "c@:@");
  add("NSString", 0, "localizedCapitalizedString", str_cap, "@@:");
  add("NSString", 0, "localizedLowercaseString", str_low, "@@:");
  add("NSString", 0, "localizedUppercaseString", str_up, "@@:");
  add("NSProcessInfo", 0, "operatingSystemVersion", pi_version, "{?=qqq}@:");
  add("NSProcessInfo", 0, "isOperatingSystemAtLeastVersion:", pi_atleast, "c@:{?=qqq}");
  add("NSArray", 0, "objectAtIndexedSubscript:", arr_at, "@@:Q");
  add("NSMutableArray", 0, "setObject:atIndexedSubscript:", marr_set, "v@:@Q");
  add("NSDictionary", 0, "objectForKeyedSubscript:", dict_get, "@@:@");
  add("NSMutableDictionary", 0, "setObject:forKeyedSubscript:", mdict_set, "v@:@@");
  (void)zero_f; (void)nil1; (void)nil3;
}
