/* libsnow: glReadPixels for ANGLE's OpenGL backend on Mac OS X 10.6.
 *
 * 10.6's OpenGL drops a read from a texture bound to an IOSurface (CGLTexImageIOSurface2D) in a
 * context that has not used the surface's current contents yet: glReadPixels (and
 * glGetTexImage) from it return with no error and write nothing. A later read works once a read
 * has been issued and the context flushed; a new write to the surface from another context
 * resets that. Drawing from the texture (blit, copy, sampling) always works. Measured on the
 * MacBook Pro (Radeon HD 6750M) with two plain CGL contexts and a 300x80 BGRA surface.
 *
 * Chromium hits this whenever it reads back an accelerated canvas that another context drew,
 * for example when a page with a <canvas> is printed in GPU mode: the canvas is snapshotted
 * through a new texture for its IOSurface and read with glReadPixels into the transfer buffer.
 * The read did nothing, success was reported, and the printout showed whatever that memory held
 * before (stale glyphs and vertex data, or zeros in a new buffer).
 *
 * ANGLE loads OpenGL's entry points with dlsym. make_app.py binds libGLESv2's dlsym (one lazy
 * bind) to the dlsym below, which passes every lookup to the real dlsym and only hands back a
 * wrapper for OpenGL.framework's glReadPixels. The wrapper, for a read into client memory (no
 * pixel pack buffer bound):
 *  - zeroes the destination first when its extent is certain (RGBA/BGRA bytes, no row length or
 *    skips), so a read that is still dropped gives transparent pixels, never old memory;
 *  - reads one pixel into a scratch buffer and flushes: the read that follows gets the surface's
 *    pixels;
 *  - then does the read it was asked for.
 * glReadPixels into client memory waits for the GPU anyway; the extra one-pixel read and flush
 * cost about 0.3 ms. SNOW_GL_READBACK_FIX=0 turns the wrapper off. */
#include "snow.h"

char *getenv(const char *);
char *strstr(const char *, const char *);
const void *NSLookupSymbolInImage(const void *image, const char *name, unsigned options);
void *NSAddressOfSymbol(const void *symbol);
unsigned _dyld_image_count(void);
const void *_dyld_get_image_header(unsigned);
const char *_dyld_get_image_name(unsigned);

typedef void *(*dlsym_fn)(void *, const char *);
static dlsym_fn real_dlsym;

static dlsym_fn find_dlsym(void) {
  for (unsigned i = 0, n = _dyld_image_count(); i < n; i++) {
    const char *name = _dyld_get_image_name(i);
    if (name && !strcmp(name, "/usr/lib/libSystem.B.dylib")) {
      const void *sym = NSLookupSymbolInImage(_dyld_get_image_header(i), "_dlsym", 0);
      if (sym) return (dlsym_fn)NSAddressOfSymbol(sym);
    }
  }
  abort();   /* no libSystem: nothing would work anyway */
}

typedef unsigned int GLenum;
typedef int GLint;
typedef void (*readpixels_fn)(GLint, GLint, GLint, GLint, GLenum, GLenum, void *);
typedef void (*getintegerv_fn)(GLenum, GLint *);
typedef void (*pixelstorei_fn)(GLenum, GLint);
typedef void (*flush_fn)(void);
static readpixels_fn gl_readpixels;
static getintegerv_fn gl_getintegerv;
static pixelstorei_fn gl_pixelstorei;
static flush_fn gl_flush;

#define GL_PACK_ROW_LENGTH 0x0D02
#define GL_PACK_SKIP_ROWS 0x0D03
#define GL_PACK_SKIP_PIXELS 0x0D04
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_PIXEL_PACK_BUFFER_BINDING 0x88ED
#define GL_RGBA 0x1908
#define GL_BGRA 0x80E1
#define GL_UNSIGNED_BYTE 0x1401
#define GL_UNSIGNED_INT_8_8_8_8 0x8035
#define GL_UNSIGNED_INT_8_8_8_8_REV 0x8367

static void snow_glReadPixels(GLint x, GLint y, GLint w, GLint h, GLenum format, GLenum type, void *pixels) {
  GLint pack_buffer = 0;
  gl_getintegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack_buffer);
  if (!pack_buffer && pixels && w > 0 && h > 0) {
    GLint row_length = 0, skip_rows = 0, skip_pixels = 0, alignment = 4;
    gl_getintegerv(GL_PACK_ROW_LENGTH, &row_length);
    gl_getintegerv(GL_PACK_SKIP_ROWS, &skip_rows);
    gl_getintegerv(GL_PACK_SKIP_PIXELS, &skip_pixels);
    gl_getintegerv(GL_PACK_ALIGNMENT, &alignment);
    if ((format == GL_RGBA || format == GL_BGRA) &&
        (type == GL_UNSIGNED_BYTE || type == GL_UNSIGNED_INT_8_8_8_8 || type == GL_UNSIGNED_INT_8_8_8_8_REV) &&
        (row_length == 0 || row_length == w) && !skip_rows && !skip_pixels && alignment <= 4)
      memset(pixels, 0, (size_t)w * (size_t)h * 4);
    /* The one-pixel read: 4 bytes at the scratch buffer's start (skips set to 0 meanwhile;
       row length and alignment don't matter for a single pixel). */
    static uint32_t scratch[4];
    if (skip_rows) gl_pixelstorei(GL_PACK_SKIP_ROWS, 0);
    if (skip_pixels) gl_pixelstorei(GL_PACK_SKIP_PIXELS, 0);
    gl_readpixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, scratch);
    gl_flush();
    if (skip_rows) gl_pixelstorei(GL_PACK_SKIP_ROWS, skip_rows);
    if (skip_pixels) gl_pixelstorei(GL_PACK_SKIP_PIXELS, skip_pixels);
  }
  gl_readpixels(x, y, w, h, format, type, pixels);
}

EXPORT void *dlsym(void *handle, const char *name) {
  if (!real_dlsym) real_dlsym = find_dlsym();
  void *p = real_dlsym(handle, name);
  if (p && name && name[0] == 'g' && !strcmp(name, "glReadPixels")) {
    Dl_info info;
    const char *off = getenv("SNOW_GL_READBACK_FIX");
    if ((off && off[0] == '0') || !dladdr(p, &info) || !info.dli_fname ||
        !strstr(info.dli_fname, "/OpenGL.framework/"))
      return p;
    getintegerv_fn gi = (getintegerv_fn)real_dlsym(handle, "glGetIntegerv");
    pixelstorei_fn ps = (pixelstorei_fn)real_dlsym(handle, "glPixelStorei");
    flush_fn fl = (flush_fn)real_dlsym(handle, "glFlush");
    if (!gi || !ps || !fl) return p;
    gl_getintegerv = gi; gl_pixelstorei = ps; gl_flush = fl;
    gl_readpixels = (readpixels_fn)p;
    return (void *)snow_glReadPixels;
  }
  return p;
}
