/* libsnow: C functions from CoreText, Security, LaunchServices and CoreMedia that 10.6 lacks. */
#include "snow.h"

/* ---------------- IOSurface, CoreVideo ---------------- */
/* 10.9. Chromium's GPU process sets IOSurfaces volatile and non-volatile as it recycles them.
 * 10.6 never purges one, so the old state is always "non-volatile" (0): nothing was lost. */
EXPORT int IOSurfaceSetPurgeable(void *surface, uint32_t newState, uint32_t *oldState) {
  (void)surface; (void)newState;
  if (oldState) *oldState = 0;
  return 0;
}
/* 12.0 names for CVBufferGetAttachment. */
extern CFTypeRef CVBufferGetAttachment(void *buffer, CFStringRef key, uint32_t *mode);
EXPORT CFTypeRef CVBufferCopyAttachment(void *buffer, CFStringRef key, uint32_t *mode) {
  CFTypeRef v = CVBufferGetAttachment(buffer, key, mode);
  return v ? CFRetain(v) : NULL;
}
EXPORT Boolean CVBufferHasAttachment(void *buffer, CFStringRef key) {
  return CVBufferGetAttachment(buffer, key, NULL) != NULL;
}

/* ---------------- CoreText ---------------- */
/* Private (10.13+), imported by Chromium 127's blink to clamp variable-font axis values: the
 * axes without their localized names. The public call returns the same dictionaries. */
CFArrayRef CTFontCopyVariationAxes(CTFontRef);
EXPORT CFArrayRef CTFontCopyVariationAxesInternal(CTFontRef font) { return CTFontCopyVariationAxes(font); }

/* 10.7. Skia draws every glyph through this. Same result via CGContextShowGlyphsAtPositions. */
EXPORT void CTFontDrawGlyphs(CTFontRef font, const CGGlyph glyphs[], const CGPoint positions[],
                             size_t count, CGContextRef ctx) {
  if (!font || !ctx || !count) return;
  CGFontRef cg = CTFontCopyGraphicsFont(font, NULL);
  if (!cg) return;
  CGContextSaveGState(ctx);
  CGContextSetFont(ctx, cg);
  CGContextSetFontSize(ctx, CTFontGetSize(font));
  CGContextSetTextMatrix(ctx, CTFontGetMatrix(font));
  CGContextShowGlyphsAtPositions(ctx, glyphs, positions, count);
  CGContextRestoreGState(ctx);
  CGFontRelease(cg);
}

/* 10.7. Used for web fonts. */
EXPORT CTFontDescriptorRef CTFontManagerCreateFontDescriptorFromData(CFDataRef data) {
  if (!data) return NULL;
  CGDataProviderRef dp = CGDataProviderCreateWithCFData(data);
  if (!dp) return NULL;
  CGFontRef cg = CGFontCreateWithDataProvider(dp);
  CGDataProviderRelease(dp);
  if (!cg) return NULL;
  CTFontRef f = CTFontCreateWithGraphicsFont(cg, 0, NULL, NULL);
  CGFontRelease(cg);
  if (!f) return NULL;
  CTFontDescriptorRef d = CTFontCopyFontDescriptor(f);
  CFRelease(f);
  return d;
}

/* 10.7: all descriptors in a collection whose family name matches. */
EXPORT CFArrayRef CTFontCollectionCreateMatchingFontDescriptorsForFamily(CTFontCollectionRef coll,
                                                                       CFStringRef family, CFDictionaryRef opts) {
  (void)opts;
  CFArrayRef all = CTFontCollectionCreateMatchingFontDescriptors(coll);
  if (!all) return NULL;
  CFMutableArrayRef out = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
  for (CFIndex i = 0, n = CFArrayGetCount(all); i < n; i++) {
    CTFontDescriptorRef d = CFArrayGetValueAtIndex(all, i);
    CFTypeRef fam = CTFontDescriptorCopyAttribute(d, kCTFontFamilyNameAttribute);
    if (fam) {
      if (CFEqual(fam, family)) CFArrayAppendValue(out, d);
      CFRelease(fam);
    }
  }
  CFRelease(all);
  if (CFArrayGetCount(out) == 0) { CFRelease(out); return NULL; }
  return out;
}

EXPORT Boolean CTFontDescriptorIsSystemUIFont(CTFontDescriptorRef d) { (void)d; return 0; }

/* Emoji. 10.6 has no emoji font (Apple Color Emoji came with 10.7): CoreText's fallback gives
 * LastResort and pages showed empty boxes. make_app.py puts Noto Emoji (monochrome, OFL) in
 * the framework's Resources/snow-emoji; registering it for this process puts it in CoreText's
 * fallback (CTFontCreateForString), which Blink, the browser's views and Skia all use.
 * Registered before any sandbox is applied, in every process that draws or serializes text
 * (not the GPU process). SNOW_EMOJI_FONT=0 turns it off. */
int snprintf(char *, size_t, const char *, ...);
char *getenv(const char *);
char *strrchr(const char *, int);
CFURLRef CFURLCreateFromFileSystemRepresentation(CFAllocatorRef, const uint8_t *, CFIndex, Boolean);
Boolean CTFontManagerRegisterFontsForURL(CFURLRef, uint32_t scope, CFErrorRef *);
#define kCTFontManagerScopeProcess 1

__attribute__((constructor)) static void snow_emoji_font(int argc, const char **argv) {
  const char *off = getenv("SNOW_EMOJI_FONT");
  if (off && off[0] == '0') return;
  for (int i = 1; i < argc && argv; i++)
    if (!strcmp(argv[i], "--type=gpu-process") || !strcmp(argv[i], "--type=crashpad-handler")) return;
  Dl_info info;
  if (!dladdr((const void *)snow_emoji_font, &info) || !info.dli_fname) return;
  /* .../Versions/<v>/Libraries/libsnow.dylib -> .../Versions/<v>/Resources/snow-emoji/NotoEmoji.ttf */
  char path[1024];
  const char *slash = strrchr(info.dli_fname, '/');
  if (!slash) return;
  int dir = (int)(slash - info.dli_fname);
  if (dir < 10 || strncmp(slash - 10, "/Libraries", 10)) return;
  int n = snprintf(path, sizeof path, "%.*s/Resources/snow-emoji/NotoEmoji.ttf", dir - 10, info.dli_fname);
  if (n <= 0 || n >= (int)sizeof path) return;
  CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const uint8_t *)path, n, 0);
  if (!url) return;
  CTFontManagerRegisterFontsForURL(url, kCTFontManagerScopeProcess, NULL);  /* fails quietly if missing */
  CFRelease(url);
}

/* ---------------- Security ---------------- */
typedef struct { uint16_t version, flags; } CSSM_ACL_KEYCHAIN_PROMPT_SELECTOR;
OSStatus SecACLCopySimpleContents(const void *acl, CFArrayRef *apps, CFStringRef *desc,
                                  CSSM_ACL_KEYCHAIN_PROMPT_SELECTOR *prompt);
OSStatus SecACLSetSimpleContents(const void *acl, CFArrayRef apps, CFStringRef desc,
                                 const CSSM_ACL_KEYCHAIN_PROMPT_SELECTOR *prompt);

EXPORT OSStatus SecACLCopyContents(const void *acl, CFArrayRef *apps, CFStringRef *desc, uint16_t *prompt) {
  CSSM_ACL_KEYCHAIN_PROMPT_SELECTOR sel = {0, 0};
  OSStatus r = SecACLCopySimpleContents(acl, apps, desc, &sel);
  if (prompt) *prompt = sel.flags;
  return r;
}
EXPORT OSStatus SecACLSetContents(const void *acl, CFArrayRef apps, CFStringRef desc, uint16_t prompt) {
  CSSM_ACL_KEYCHAIN_PROMPT_SELECTOR sel = {1 /* CSSM_ACL_KEYCHAIN_PROMPT_CURRENT_VERSION */, prompt};
  return SecACLSetSimpleContents(acl, apps, desc, &sel);
}
EXPORT CFDataRef SecCertificateCopyNormalizedIssuerContent(const void *cert, CFErrorRef *err) {
  (void)cert; if (err) *err = NULL; return NULL;
}
EXPORT const void *SecIdentityCopyPreferred(CFStringRef name, CFArrayRef usage, CFArrayRef issuers) {
  (void)name; (void)usage; (void)issuers; return NULL;
}
/* 10.7. Chromium's TrustStoreMac reads a policy's kSecPolicyOid to see whether a user or admin
 * trust setting ("Always Trust" / "Never Trust" when using SSL) applies to TLS, and expects the
 * key to be there ("guaranteed to be present"): returning NULL made it compare against NULL.
 * 10.6 has SecPolicyGetOID (a CSSM_OID with the DER content octets); the dotted form is what
 * libsnow's kSecPolicyAppleSSL holds (compat.m). */
typedef struct { size_t Length; uint8_t *Data; } snow_CSSM_OID;
OSStatus SecPolicyGetOID(const void *policy, snow_CSSM_OID *oid);
extern const void *kCFTypeDictionaryKeyCallBacks, *kCFTypeDictionaryValueCallBacks;
CFDictionaryRef CFDictionaryCreate(CFAllocatorRef, const void **, const void **, CFIndex, const void *, const void *);
CFStringRef CFStringCreateWithCString(CFAllocatorRef, const char *, uint32_t);
int snprintf(char *, size_t, const char *, ...);
extern CFStringRef const kSecPolicyOid;   /* compat.m */
/* DER OID content octets -> "1.2.840..." (0 if malformed or too long) */
static int oid_to_dotted(const uint8_t *d, size_t n, char *out, size_t cap) {
  if (!n || n > 64) return 0;
  size_t o = 0; uint64_t v = 0; int first = 1;
  for (size_t i = 0; i < n; i++) {
    if (v > (1ULL << 56)) return 0;
    v = (v << 7) | (d[i] & 0x7f);
    if (d[i] & 0x80) { if (i + 1 == n) return 0; continue; }
    int k;
    if (first) {
      uint64_t a = v < 40 ? 0 : v < 80 ? 1 : 2;
      k = snprintf(out + o, cap - o, "%llu.%llu", (unsigned long long)a, (unsigned long long)(v - 40 * a));
      first = 0;
    } else {
      k = snprintf(out + o, cap - o, ".%llu", (unsigned long long)v);
    }
    if (k < 0 || (size_t)k >= cap - o) return 0;
    o += (size_t)k; v = 0;
  }
  return 1;
}
EXPORT CFDictionaryRef SecPolicyCopyProperties(const void *policy) {
  snow_CSSM_OID oid = {0, NULL};
  char dotted[256];
  if (!policy || SecPolicyGetOID(policy, &oid) != 0 || !oid.Data ||
      !oid_to_dotted(oid.Data, oid.Length, dotted, sizeof dotted))
    return NULL;
  CFStringRef v = CFStringCreateWithCString(NULL, dotted, 0x0600 /* kCFStringEncodingASCII */);
  if (!v) return NULL;
  const void *k[1] = {kSecPolicyOid}, *vals[1] = {v};
  CFDictionaryRef d = CFDictionaryCreate(NULL, k, vals, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CFRelease(v);
  return d;
}
EXPORT const void *SecTaskCreateFromSelf(CFAllocatorRef a) { (void)a; return NULL; }
EXPORT CFTypeRef SecTaskCopyValueForEntitlement(const void *t, CFStringRef e, CFErrorRef *err) {
  (void)t; (void)e; if (err) *err = NULL; return NULL;
}
EXPORT CFStringRef SecTaskCopySigningIdentifier(const void *t, CFErrorRef *err) {
  (void)t; if (err) *err = NULL; return NULL;
}

/* ---------------- LaunchServices ---------------- */
/* Private 10.10+ call. Open with the classic API, then report back through the block. */
typedef struct { CFIndex version; uint32_t flags; const void *application; void *asyncRefCon;
                 CFDictionaryRef environment; CFArrayRef argv; void *initialEvent; } LSApplicationParameters;
typedef struct { uint8_t hidden[80]; } FSRef;
Boolean CFURLGetFSRef(CFURLRef, FSRef *);
OSStatus LSOpenURLsWithRole(CFArrayRef, uint32_t, const void *, const LSApplicationParameters *, void *, CFIndex);
OSStatus LSOpenCFURLRef(CFURLRef, CFURLRef *);

EXPORT void _LSOpenURLsWithCompletionHandler(CFArrayRef urls, CFURLRef app, CFDictionaryRef opts,
                                             struct Block_layout *done) {
  (void)opts;
  if (app) {
    FSRef ref;
    if (CFURLGetFSRef(app, &ref)) {
      LSApplicationParameters p = {0, 0x1 /* kLSLaunchDefaults */, &ref, NULL, NULL, NULL, NULL};
      LSOpenURLsWithRole(urls, 0xFFFFFFFF /* kLSRolesAll */, NULL, &p, NULL, 0);
    }
  } else if (urls) {
    for (CFIndex i = 0, n = CFArrayGetCount(urls); i < n; i++)
      LSOpenCFURLRef(CFArrayGetValueAtIndex(urls, i), NULL);
  }
  if (done) ((void (*)(void *, void *, void *, void *))done->invoke)(done, NULL, NULL, NULL);
}

/* ---------------- CoreMedia (absent before 10.7) ----------------
   Only camera capture and VideoToolbox paths use these; both are unavailable on 10.6.
   Everything reports failure or empty values. */
typedef struct { int64_t value; int32_t timescale; uint32_t flags; int64_t epoch; } CMTime;
EXPORT const CMTime kCMTimeInvalid = {0, 0, 0, 0};
#define CMERR (-12780)
EXPORT OSStatus CMAudioFormatDescriptionGetStreamBasicDescription(void) { return 0; }
EXPORT OSStatus CMBlockBufferAppendMemoryBlock(void) { return CMERR; }
EXPORT OSStatus CMBlockBufferAssureBlockMemory(void) { return CMERR; }
EXPORT OSStatus CMBlockBufferCreateContiguous(void) { return CMERR; }
EXPORT OSStatus CMBlockBufferCreateEmpty(void) { return CMERR; }
EXPORT OSStatus CMBlockBufferCreateWithMemoryBlock(void) { return CMERR; }
EXPORT size_t CMBlockBufferGetDataLength(void) { return 0; }
EXPORT OSStatus CMBlockBufferGetDataPointer(void) { return CMERR; }
EXPORT Boolean CMBlockBufferIsRangeContiguous(void) { return 0; }
EXPORT OSStatus CMBlockBufferReplaceDataBytes(void) { return CMERR; }
EXPORT int64_t CMClockConvertHostTimeToSystemUnits(CMTime t) { (void)t; return 0; }
EXPORT CFDictionaryRef CMCopyDictionaryOfAttachments(void) { return NULL; }
EXPORT CFTypeRef CMFormatDescriptionGetExtension(void) { return NULL; }
int snow_desc_info(void *d, int32_t *w, int32_t *h, uint32_t *fourcc);
void *snow_sb_image(void *sb); void *snow_sb_desc(void *sb);
EXPORT uint32_t CMFormatDescriptionGetMediaSubType(void *d) { uint32_t f = 0; snow_desc_info(d, NULL, NULL, &f); return f; }
EXPORT OSStatus CMSampleBufferCreate(void) { return CMERR; }
EXPORT OSStatus CMSampleBufferCreateForImageBuffer(void) { return CMERR; }
EXPORT OSStatus CMSampleBufferCreateReady(void) { return CMERR; }
EXPORT void *CMSampleBufferGetDataBuffer(void) { return NULL; }
EXPORT void *CMSampleBufferGetFormatDescription(void *sb) { return snow_sb_desc(sb); }
EXPORT void *CMSampleBufferGetImageBuffer(void *sb) { return snow_sb_image(sb); }
EXPORT CFIndex CMSampleBufferGetNumSamples(void *sb) { return snow_sb_image(sb) ? 1 : 0; }
int snow_sb_pts(void *sb, void *out);
EXPORT CMTime CMSampleBufferGetPresentationTimeStamp(void *sb) { CMTime t = kCMTimeInvalid; snow_sb_pts(sb, &t); return t; }
EXPORT CFArrayRef CMSampleBufferGetSampleAttachmentsArray(void) { return NULL; }
EXPORT double CMTimeGetSeconds(CMTime t) { return t.timescale ? (double)t.value / t.timescale : 0.0; }
EXPORT CMTime CMTimeMake(int64_t value, int32_t timescale) {
  CMTime t = {value, timescale, 1 /* valid */, 0};
  return t;
}
EXPORT OSStatus CMVideoFormatDescriptionCreate(void) { return CMERR; }
EXPORT OSStatus CMVideoFormatDescriptionCreateForImageBuffer(void) { return CMERR; }
EXPORT OSStatus CMVideoFormatDescriptionCreateFromH264ParameterSets(void) { return CMERR; }
EXPORT OSStatus CMVideoFormatDescriptionCreateFromHEVCParameterSets(void) { return CMERR; }
EXPORT CGRect CMVideoFormatDescriptionGetCleanAperture(void *d, Boolean b) {
  (void)d; (void)b; CGRect r = {{0, 0}, {0, 0}}; return r;
}
typedef struct { int32_t width, height; } CMVideoDimensions;
EXPORT CMVideoDimensions CMVideoFormatDescriptionGetDimensions(void *d) { CMVideoDimensions z = {0, 0}; snow_desc_info(d, &z.width, &z.height, NULL); return z; }
EXPORT OSStatus CMVideoFormatDescriptionGetH264ParameterSetAtIndex(void) { return CMERR; }
EXPORT OSStatus CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(void) { return CMERR; }
