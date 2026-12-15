/* libsnow: Mach-O thread-local variables (__thread / thread_local) for Mac OS X 10.6.
 *
 * On 10.7+ dyld rewrites every TLV descriptor at image load. 10.6's dyld doesn't know about
 * TLVs, so each descriptor's thunk stays bound to _tlv_bootstrap, which libsnow exports.
 * The first access from an image lands in snow_tlv_slow_c(): it sets up that image (one
 * pthread key, a template from its __thread_data/__thread_bss sections) and rewrites the
 * image's descriptors to the fast path snow_tlv_get_addr (see tlv_x86_64.s).
 */
#include "snow.h"

struct tlv_descriptor { void *thunk; unsigned long key; unsigned long offset; };

#define S_THREAD_LOCAL_REGULAR 0x11
#define S_THREAD_LOCAL_ZEROFILL 0x12
#define S_THREAD_LOCAL_VARIABLES 0x13
#define S_THREAD_LOCAL_INIT_FUNCTION_POINTERS 0x15
#define SECTION_TYPE 0xff

struct tlv_image {
  const struct mach_header_64 *mh;
  pthread_key_t key;
  uint8_t *start; size_t size;
  void (**inits)(void); size_t ninits;
  struct tlv_image *next;
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct tlv_image *images;
extern void snow_tlv_get_addr(void);

/* ---- __tlv_atexit: per-thread destructors for C++ thread_local objects ---- */
struct tlv_term { void (*fn)(void *); void *obj; };
struct tlv_terms { size_t n, cap; struct tlv_term *v; };
static pthread_key_t terms_key; static int terms_key_ok;

static void run_terms(void *p) {
  struct tlv_terms *t = p;
  while (t && t->n) {            /* destructors may register more; run until empty */
    struct tlv_term e = t->v[--t->n];
    e.fn(e.obj);
  }
  if (t) { free(t->v); free(t); }
}

EXPORT void _tlv_atexit(void (*fn)(void *), void *obj) {
  if (!terms_key_ok) {
    pthread_mutex_lock(&lock);
    if (!terms_key_ok) { pthread_key_create(&terms_key, run_terms); terms_key_ok = 1; }
    pthread_mutex_unlock(&lock);
  }
  struct tlv_terms *t = pthread_getspecific(terms_key);
  if (!t) { t = calloc(1, sizeof *t); pthread_setspecific(terms_key, t); }
  if (t->n == t->cap) {
    t->cap = t->cap ? t->cap * 2 : 16;
    t->v = realloc(t->v, t->cap * sizeof *t->v);
  }
  t->v[t->n++] = (struct tlv_term){fn, obj};
}

/* ---- image setup ---- */
static struct tlv_image *setup_image(const struct mach_header_64 *mh) {
  for (struct tlv_image *im = images; im; im = im->next)
    if (im->mh == mh) return im;

  struct tlv_image *im = calloc(1, sizeof *im);
  im->mh = mh;
  intptr_t slide = 0;
  const uint8_t *p = (const uint8_t *)(mh + 1);
  for (uint32_t i = 0; i < mh->ncmds; i++, p += ((const struct load_command *)p)->cmdsize) {
    const struct segment_command_64 *sg = (const void *)p;
    if (sg->cmd == LC_SEGMENT_64 && strcmp(sg->segname, "__TEXT") == 0)
      slide = (intptr_t)mh - (intptr_t)sg->vmaddr;
  }
  uint8_t *lo = 0, *hi = 0;
  struct tlv_descriptor *descs[16]; size_t ndescs[16]; int nd = 0;
  p = (const uint8_t *)(mh + 1);
  for (uint32_t i = 0; i < mh->ncmds; i++, p += ((const struct load_command *)p)->cmdsize) {
    const struct segment_command_64 *sg = (const void *)p;
    if (sg->cmd != LC_SEGMENT_64) continue;
    const struct section_64 *s = (const void *)(sg + 1);
    for (uint32_t k = 0; k < sg->nsects; k++, s++) {
      uint8_t *a = (uint8_t *)(s->addr + slide);
      switch (s->flags & SECTION_TYPE) {
        case S_THREAD_LOCAL_REGULAR:
        case S_THREAD_LOCAL_ZEROFILL:
          if (!lo || a < lo) lo = a;
          if (a + s->size > hi) hi = a + s->size;
          break;
        case S_THREAD_LOCAL_VARIABLES:
          if (nd < 16) { descs[nd] = (void *)a; ndescs[nd++] = s->size / sizeof(struct tlv_descriptor); }
          break;
        case S_THREAD_LOCAL_INIT_FUNCTION_POINTERS:
          im->inits = (void *)a; im->ninits = s->size / sizeof(void *);
          break;
      }
    }
  }
  im->start = lo; im->size = hi - lo;
  pthread_key_create(&im->key, free);
  /* Publish the key before switching thunks so racing threads see a consistent descriptor. */
  for (int d = 0; d < nd; d++)
    for (size_t j = 0; j < ndescs[d]; j++) descs[d][j].key = im->key;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  for (int d = 0; d < nd; d++)
    for (size_t j = 0; j < ndescs[d]; j++) descs[d][j].thunk = (void *)snow_tlv_get_addr;
  im->next = images; images = im;
  return im;
}

/* Called (with all registers saved) for the first access of an image, and on the first access
   from each new thread. Returns the variable's address. */
EXPORT void *snow_tlv_slow_c(struct tlv_descriptor *d) {
  Dl_info info;
  if (!dladdr(d, &info) || !info.dli_fbase) {
    write(2, "libsnow: TLV descriptor outside any image\n", 42);
    abort();
  }
  pthread_mutex_lock(&lock);
  struct tlv_image *im = setup_image(info.dli_fbase);
  pthread_mutex_unlock(&lock);

  uint8_t *block = pthread_getspecific(im->key);
  if (!block) {
    block = malloc(im->size ? im->size : 1);
    if (im->size) memcpy(block, im->start, im->size);  /* image copy holds initial values / zeros */
    pthread_setspecific(im->key, block);
    for (size_t i = 0; i < im->ninits; i++) im->inits[i]();
  }
  return block + d->offset;
}
