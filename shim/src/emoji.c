/* libsnow: emoji on 10.6. See docs/HOW-IT-WORKS.md (Emoji).
 *
 * 10.6 has no emoji font, and its CoreText draws no colour glyph format (sbix is 10.7,
 * CBDT/COLR later). make_app.py puts in the framework's Resources/snow-emoji:
 *   NotoColorEmoji.ttf      Noto Color Emoji's cmap/GSUB/metrics with black-and-white outlines
 *                           (tools/color_emoji.py): an ordinary TrueType font for 10.6
 *   NotoColorEmoji.bitmaps  its PNGs, indexed by glyph id
 * The font is registered for this process, so CoreText's fallback (Blink, the browser's views,
 * Skia) finds it. For this font, and only this font (matched by its file URL, so a web font
 * can't take its place), libsnow
 *   - reports kCTFontColorGlyphsTrait from CTFontGetSymbolicTraits: Skia then rasterizes its
 *     glyphs as 32-bit colour images instead of masks, and never asks for their outlines;
 *   - answers CTFontGetBoundingRectsForGlyphs with the bitmap's box (glyph images, ink bounds);
 *   - draws the glyph's bitmap in CTFontDrawGlyphs (10.7, libsnow's) through the context's CTM
 *     and text matrix, decoded with ImageIO and cached, full size and scaled (6 MB at most).
 * The bitmaps are a file of the app bundle, mapped read-only before any sandbox; web content
 * only chooses which glyph is drawn, and every glyph id and offset is checked.
 * SNOW_EMOJI_FONT=0: no emoji font at all. SNOW_COLOR_EMOJI=0: the same font in black and white.
 * Not in the GPU process (no text is rasterized there). */
#include "snow.h"

int snprintf(char *, size_t, const char *, ...);
char *getenv(const char *);
char *strrchr(const char *, int);
int open(const char *, int, ...); int close(int);
int memcmp(const void *, const void *, size_t);
int64_t lseek(int, int64_t, int);
void *mmap(void *, size_t, int, int, int, int64_t);
CFURLRef CFURLCreateFromFileSystemRepresentation(CFAllocatorRef, const uint8_t *, CFIndex, Boolean);
Boolean CTFontManagerRegisterFontsForURL(CFURLRef, uint32_t scope, CFErrorRef *);
#define kCTFontManagerScopeProcess 1
extern const CFAllocatorRef kCFAllocatorNull;
CFDataRef CFDataCreateWithBytesNoCopy(CFAllocatorRef, const uint8_t *, CFIndex, CFAllocatorRef);
extern const CFStringRef kCTFontURLAttribute;
CFTypeRef CTFontCopyAttribute(CTFontRef, CFStringRef);
CFIndex CTFontGetGlyphCount(CTFontRef);
CFDataRef CTFontCopyTable(CTFontRef, uint32_t, uint32_t);
const uint8_t *CFDataGetBytePtr(CFDataRef); CFIndex CFDataGetLength(CFDataRef);
ssize_t pread(int, void *, size_t, int64_t);
typedef struct CGImage *CGImageRef;
typedef struct CGImageSource *CGImageSourceRef;
typedef struct CGColorSpace *CGColorSpaceRef;
CGImageSourceRef CGImageSourceCreateWithData(CFDataRef, CFDictionaryRef);
CGImageRef CGImageSourceCreateImageAtIndex(CGImageSourceRef, size_t, CFDictionaryRef);
size_t CGImageGetWidth(CGImageRef); size_t CGImageGetHeight(CGImageRef);
void CGImageRelease(CGImageRef); CGImageRef CGImageRetain(CGImageRef);
CGColorSpaceRef CGColorSpaceCreateDeviceRGB(void); void CGColorSpaceRelease(CGColorSpaceRef);
CGContextRef CGBitmapContextCreate(void *, size_t, size_t, size_t, size_t, CGColorSpaceRef, uint32_t);
size_t CGBitmapContextGetWidth(CGContextRef);   /* 0 for other contexts (PDF) */
CGImageRef CGBitmapContextCreateImage(CGContextRef);
void CGContextRelease(CGContextRef);
void CGContextDrawImage(CGContextRef, CGRect, CGImageRef);
void CGContextConcatCTM(CGContextRef, CGAffineTransform);
CGAffineTransform CGContextGetCTM(CGContextRef);
size_t CGImageGetBytesPerRow(CGImageRef);
void CGContextSetInterpolationQuality(CGContextRef, int);
CGAffineTransform CGAffineTransformConcat(CGAffineTransform, CGAffineTransform);
CGRect CGRectApplyAffineTransform(CGRect, CGAffineTransform);
CGRect CGRectUnion(CGRect, CGRect);
extern const CGRect CGRectNull;
#define kCTFontColorGlyphsTrait (1u << 13)
#define kCGInterpolationHigh 3
#define kCGImageAlphaPremultipliedFirst 2
#define kCGBitmapByteOrder32Little (2u << 12)   /* = 32Host on x86 */

/* ---- the bitmap file ---- */
static struct {
  const uint8_t *map; size_t size;
  uint32_t n, ppem;
  CFURLRef url;         /* the registered font's file: identity */
  uint8_t head[54];     /* its 'head' table (whole-file checksum, dates) and glyph count: identity */
  uint32_t glyphs;      /* of a copy made from its data (the print compositor's) */
} E;

typedef short int16_t;
typedef struct { uint32_t off, len; int16_t bx, by; uint16_t w, h; } entry_t;

static int entry(CGGlyph g, entry_t *e) {
  if (!E.map || g >= E.n) return 0;
  memcpy(e, E.map + 24 + 16 * (size_t)g, sizeof *e);
  if (!e->len || !e->w || !e->h || e->w > 512 || e->h > 512) return 0;
  if (e->off < 24 + 16 * (size_t)E.n || e->off > E.size || e->len > E.size - e->off) return 0;
  return 1;
}

static void load_bitmaps(const char *path) {
  int fd = open(path, 0 /* O_RDONLY */);
  if (fd < 0) return;
  int64_t size = lseek(fd, 0, 2 /* SEEK_END */);
  void *m = (size >= 24 && size < (1LL << 31))
    ? mmap(NULL, (size_t)size, 1 /* PROT_READ */, 2 /* MAP_PRIVATE */, fd, 0) : (void *)-1;
  close(fd);
  if (m == (void *)-1) return;
  const uint8_t *p = m;
  uint32_t n, ppem;
  memcpy(&n, p + 8, 4); memcpy(&ppem, p + 12, 4);
  if (memcmp(p, "SNOWEMJ1", 8) || !n || n > 65536 || !ppem || ppem > 4096 || 24 + 16 * (uint64_t)n > (uint64_t)size)
    return;                               /* leave it mapped; nothing uses it */
  E.size = (size_t)size; E.n = n; E.ppem = ppem;
  E.map = p;
}

/* ---- is this CTFont our colour font? (cached by font object; the cache holds a reference) ---- */
static pthread_mutex_t ours_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { CTFontRef f; int ours; } ours_cache[32];
static unsigned ours_next;

/* Our font by its file URL; or, for a font made from data (no URL), by being a copy of ours: the
 * print compositor gets every typeface serialized from the renderer and makes it again from its
 * tables. A web font can only match that way by being our font, and matching only means drawing
 * our own bitmaps; its data is never read here beyond comparing these 54 bytes. */
static int same_font(CTFontRef f) {
  CFTypeRef u = CTFontCopyAttribute(f, kCTFontURLAttribute);
  if (u) { int r = CFEqual(u, E.url); CFRelease(u); return r; }
  if (!E.glyphs || (uint32_t)CTFontGetGlyphCount(f) != E.glyphs) return 0;
  CFDataRef h = CTFontCopyTable(f, 0x68656164 /* 'head' */, 0);
  int r = h && CFDataGetLength(h) == 54 && !memcmp(CFDataGetBytePtr(h), E.head, 54);
  if (h) CFRelease(h);
  return r;
}

static int is_ours(CTFontRef f) {
  if (!E.map || !E.url || !f) return 0;
  pthread_mutex_lock(&ours_lock);
  for (unsigned i = 0; i < 32; i++)
    if (ours_cache[i].f == f) { int r = ours_cache[i].ours; pthread_mutex_unlock(&ours_lock); return r; }
  pthread_mutex_unlock(&ours_lock);
  int r = same_font(f);
  pthread_mutex_lock(&ours_lock);
  unsigned i = ours_next++ % 32;
  if (ours_cache[i].f) CFRelease(ours_cache[i].f);
  ours_cache[i].f = CFRetain(f); ours_cache[i].ours = r;
  pthread_mutex_unlock(&ours_lock);
  return r;
}

/* ---- glyph images: LRU caches with byte budgets, keyed by glyph and pixel size ----
 * w = h = 0: the decoded PNG (136x128, 70 KB), kept for scaling. Otherwise the PNG scaled to the
 * w x h device pixels it was drawn at (into pixels, axis-aligned): Skia keeps few 32-bit glyphs
 * in its own cache and asks again for the same glyph at the same size whenever it has dropped
 * it. Each kind has its own budget, so a page of distinct emoji doesn't push out the small ones. */
#define NSLOTS 4096
static const uint32_t budget[2] = {2u << 20, 8u << 20};   /* decoded, scaled */
static pthread_mutex_t img_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { CGImageRef img; uint32_t used, bytes; CGGlyph g; uint16_t w, h; } cache[NSLOTS];
static uint32_t tick, cache_bytes[2];

static CGImageRef cache_get(CGGlyph g, unsigned w, unsigned h) {   /* +1 reference */
  CGImageRef r = NULL;
  pthread_mutex_lock(&img_lock);
  for (int i = 0; i < NSLOTS; i++)
    if (cache[i].img && cache[i].g == g && cache[i].w == w && cache[i].h == h) {
      cache[i].used = ++tick; r = CGImageRetain(cache[i].img); break;
    }
  pthread_mutex_unlock(&img_lock);
  return r;
}

static void cache_put(CGGlyph g, unsigned w, unsigned h, CGImageRef img) {
  uint32_t bytes = (uint32_t)(CGImageGetBytesPerRow(img) * CGImageGetHeight(img));
  int k = w != 0;
  if (bytes > budget[k] / 8) return;
  pthread_mutex_lock(&img_lock);
  for (;;) {
    int fre = -1, lru = -1;
    for (int i = 0; i < NSLOTS; i++) {
      if (!cache[i].img) { if (fre < 0) fre = i; continue; }
      if (cache[i].g == g && cache[i].w == w && cache[i].h == h) { fre = -2; break; }  /* another thread won */
      if ((cache[i].w != 0) == k && (lru < 0 || cache[i].used < cache[lru].used)) lru = i;
    }
    if (fre == -2) break;
    if (fre >= 0 && cache_bytes[k] + bytes <= budget[k]) {
      cache[fre].img = CGImageRetain(img); cache[fre].g = g; cache[fre].w = (uint16_t)w; cache[fre].h = (uint16_t)h;
      cache[fre].bytes = bytes; cache[fre].used = ++tick; cache_bytes[k] += bytes;
      break;
    }
    if (lru < 0) break;
    CGImageRelease(cache[lru].img); cache_bytes[k] -= cache[lru].bytes; cache[lru].img = NULL;
  }
  pthread_mutex_unlock(&img_lock);
}

static CGContextRef rgb_context(unsigned w, unsigned h) {
  /* premultiplied, in the device RGB space Skia's glyph contexts use */
  CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
  CGContextRef c = CGBitmapContextCreate(NULL, w, h, 8, 4 * (size_t)w, rgb,
                                         kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
  CGColorSpaceRelease(rgb);
  return c;
}

static CGImageRef decode(const entry_t *e) {
  CFDataRef d = CFDataCreateWithBytesNoCopy(NULL, E.map + e->off, e->len, kCFAllocatorNull);
  if (!d) return NULL;
  CGImageSourceRef src = CGImageSourceCreateWithData(d, NULL);
  CGImageRef png = src ? CGImageSourceCreateImageAtIndex(src, 0, NULL) : NULL;
  CGImageRef out = NULL;
  if (png && CGImageGetWidth(png) == e->w && CGImageGetHeight(png) == e->h) {
    CGContextRef c = rgb_context(e->w, e->h);    /* decode now, once */
    if (c) {
      CGRect r = {{0, 0}, {e->w, e->h}};
      CGContextDrawImage(c, r, png);
      out = CGBitmapContextCreateImage(c);
      CGContextRelease(c);
    }
  }
  if (png) CGImageRelease(png);
  if (src) CFRelease(src);
  CFRelease(d);
  return out;
}

/* the glyph's image for w x h device pixels (0 x 0: full size), +1 reference */
static CGImageRef glyph_image(CGGlyph g, const entry_t *e, unsigned w, unsigned h) {
  CGImageRef img = cache_get(g, w, h);
  if (img) return img;
  CGImageRef full = w ? cache_get(g, 0, 0) : NULL;
  if (!full) {
    if (!(full = decode(e))) return NULL;
    cache_put(g, 0, 0, full);
  }
  if (!w) return full;
  CGContextRef c = rgb_context(w, h);
  if (c) {
    CGRect r = {{0, 0}, {w, h}};
    CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
    CGContextDrawImage(c, r, full);
    img = CGBitmapContextCreateImage(c);
    CGContextRelease(c);
  }
  if (img) { cache_put(g, w, h, img); CGImageRelease(full); return img; }
  return full;
}

/* the bitmap's box in glyph space at the font's size (y up from the baseline) */
static CGRect bitmap_rect(CTFontRef font, const entry_t *e) {
  CGFloat s = CTFontGetSize(font) / E.ppem;
  CGRect r = {{e->bx * s, (e->by - e->h) * s}, {e->w * s, e->h * s}};
  return r;
}

/* ---- CoreText ---- */
static void draw_outlines(CTFontRef font, const CGGlyph *glyphs, const CGPoint *positions, size_t count,
                          CGContextRef ctx, CGAffineTransform text) {
  CGFontRef cg = CTFontCopyGraphicsFont(font, NULL);
  if (!cg) return;
  CGContextSaveGState(ctx);
  CGContextSetFont(ctx, cg);
  CGContextSetFontSize(ctx, CTFontGetSize(font));
  /* positions are in text space (as CTFontDrawGlyphs before 10.10, which Skia expects): keep
     the context's text matrix, after the font's own */
  CGContextSetTextMatrix(ctx, CGAffineTransformConcat(CTFontGetMatrix(font), text));
  CGContextShowGlyphsAtPositions(ctx, glyphs, positions, count);
  CGContextRestoreGState(ctx);
  CGFontRelease(cg);
}

/* 10.7. Skia draws every glyph through this. */
EXPORT void CTFontDrawGlyphs(CTFontRef font, const CGGlyph glyphs[], const CGPoint positions[],
                             size_t count, CGContextRef ctx) {
  if (!font || !glyphs || !positions || !ctx || !count) return;
  CGAffineTransform text = CGContextGetTextMatrix(ctx);
  if (!is_ours(font)) { draw_outlines(font, glyphs, positions, count, ctx, text); return; }
  size_t i = 0;
  while (i < count) {
    entry_t e;
    if (!entry(glyphs[i], &e)) {                 /* no bitmap (space, joiners): outlines */
      size_t j = i + 1;
      while (j < count && !entry(glyphs[j], &e)) j++;
      draw_outlines(font, glyphs + i, positions + i, j - i, ctx, text);
      i = j;
      continue;
    }
    /* glyph space -> text space (font matrix, position) -> user space (text matrix) -> device */
    CGAffineTransform at = {1, 0, 0, 1, positions[i].x, positions[i].y};
    CGAffineTransform m = CGAffineTransformConcat(CGAffineTransformConcat(CTFontGetMatrix(font), at), text);
    CGAffineTransform dev = CGAffineTransformConcat(m, CGContextGetCTM(ctx));
    CGRect r = bitmap_rect(font, &e), d = CGRectApplyAffineTransform(r, dev);
    unsigned w = 0, h = 0;      /* into pixels, axis-aligned and smaller: a scaled copy */
    if (CGBitmapContextGetWidth(ctx) && dev.b == 0 && dev.c == 0 && dev.a > 0 && dev.d > 0 &&
        d.size.width < e.w && d.size.height < e.h) {
      w = (unsigned)(d.size.width + 0.5); h = (unsigned)(d.size.height + 0.5);
      if (!w || !h) w = h = 0;
    }
    CGImageRef img = glyph_image(glyphs[i], &e, w, h);
    if (img) {
      CGContextSaveGState(ctx);
      CGContextConcatCTM(ctx, m);
      CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
      CGContextDrawImage(ctx, r, img);
      CGContextRestoreGState(ctx);
      CGImageRelease(img);
    } else {
      draw_outlines(font, glyphs + i, positions + i, 1, ctx, text);
    }
    i++;
  }
}

/* 10.5, wrapped (make_app.py binds Chromium's calls here). */
typedef uint32_t (*traits_fn)(CTFontRef);
typedef CGRect (*bounds_fn)(CTFontRef, uint32_t, const CGGlyph *, CGRect *, CFIndex);
static void *coretext(const char *name) {
  static void *h;
  if (!h) h = dlopen("/System/Library/Frameworks/ApplicationServices.framework/Versions/A/Frameworks/"
                     "CoreText.framework/Versions/A/CoreText", RTLD_LAZY | RTLD_NOLOAD);
  return h ? dlsym(h, name) : NULL;
}

EXPORT uint32_t CTFontGetSymbolicTraits(CTFontRef font) {
  static traits_fn real;
  if (!real) real = (traits_fn)coretext("CTFontGetSymbolicTraits");
  uint32_t t = real ? real(font) : 0;
  if (is_ours(font)) t |= kCTFontColorGlyphsTrait;
  return t;
}

EXPORT CGRect CTFontGetBoundingRectsForGlyphs(CTFontRef font, uint32_t orientation, const CGGlyph glyphs[],
                                              CGRect rects[], CFIndex count) {
  static bounds_fn real;
  if (!real) real = (bounds_fn)coretext("CTFontGetBoundingRectsForGlyphs");
  if (!real) return CGRectNull;
  CGRect all = real(font, orientation, glyphs, rects, count);
  if (orientation > 1 /* vertical */ || !glyphs || count <= 0 || !is_ours(font)) return all;
  CGAffineTransform m = CTFontGetMatrix(font);
  all = CGRectNull;
  for (CFIndex i = 0; i < count; i++) {
    entry_t e; CGRect r;
    if (entry(glyphs[i], &e)) r = CGRectApplyAffineTransform(bitmap_rect(font, &e), m);
    else if (rects) r = rects[i];
    else real(font, orientation, glyphs + i, &r, 1);
    if (rects) rects[i] = r;
    all = CGRectUnion(all, r);
  }
  return all;
}

/* ---- registration, before any sandbox ---- */
static int resources_path(char *out, size_t cap, const char *file) {
  Dl_info info;
  if (!dladdr((const void *)resources_path, &info) || !info.dli_fname) return 0;
  /* .../Versions/<v>/Libraries/libsnow.dylib -> .../Versions/<v>/Resources/snow-emoji/<file> */
  const char *slash = strrchr(info.dli_fname, '/');
  if (!slash) return 0;
  int dir = (int)(slash - info.dli_fname);
  if (dir < 10 || strncmp(slash - 10, "/Libraries", 10)) return 0;
  int n = snprintf(out, cap, "%.*s/Resources/snow-emoji/%s", dir - 10, info.dli_fname, file);
  return n > 0 && n < (int)cap ? n : 0;
}

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

/* the font file's 'head' table and glyph count (our own file, read before registering it) */
static int read_identity(const char *path) {
  int fd = open(path, 0 /* O_RDONLY */);
  if (fd < 0) return 0;
  uint8_t dir[12 + 16 * 32];
  ssize_t got = pread(fd, dir, sizeof dir, 0);
  int ok = 0, n = got >= 12 ? (dir[4] << 8 | dir[5]) : 0;
  if (n > 32) n = 32;
  for (int i = 0; i < n && 12 + 16 * (i + 1) <= got; i++) {
    const uint8_t *t = dir + 12 + 16 * i;
    if (!memcmp(t, "head", 4) && be32(t + 12) == 54)
      ok |= pread(fd, E.head, 54, be32(t + 8)) == 54 ? 1 : 0;
    if (!memcmp(t, "maxp", 4) && be32(t + 12) >= 6) {
      uint8_t m[6];
      if (pread(fd, m, 6, be32(t + 8)) == 6) { E.glyphs = (uint32_t)(m[4] << 8 | m[5]); ok |= 2; }
    }
  }
  close(fd);
  if (ok != 3) E.glyphs = 0;    /* data copies are then not recognized: black and white in PDFs */
  return ok == 3;
}

static CFURLRef register_font(const char *file) {
  char path[1024];
  int n = resources_path(path, sizeof path, file);
  if (!n) return NULL;
  CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const uint8_t *)path, n, 0);
  if (url && !CTFontManagerRegisterFontsForURL(url, kCTFontManagerScopeProcess, NULL)) {
    CFRelease(url); url = NULL;                 /* missing (older layout) or unreadable */
  }
  return url;
}

__attribute__((constructor)) static void snow_emoji_font(int argc, const char **argv) {
  const char *off = getenv("SNOW_EMOJI_FONT");
  if (off && off[0] == '0') return;
  for (int i = 1; i < argc && argv; i++)
    if (!strcmp(argv[i], "--type=gpu-process") || !strcmp(argv[i], "--type=crashpad-handler")) return;
  CFURLRef url = register_font("NotoColorEmoji.ttf");
  if (!url) {                                    /* black-and-white font only */
    url = register_font("NotoEmoji.ttf");
    if (url) CFRelease(url);
    return;
  }
  const char *mono = getenv("SNOW_COLOR_EMOJI");
  char path[1024];
  if (!(mono && mono[0] == '0') && resources_path(path, sizeof path, "NotoColorEmoji.bitmaps")) {
    load_bitmaps(path);
    if (resources_path(path, sizeof path, "NotoColorEmoji.ttf")) read_identity(path);
    if (E.map) { E.url = url; return; }
  }
  CFRelease(url);
}
