/* libsnow: a per-thread cache in front of 10.6's default malloc zone.
 *
 * Chromium Legacy doesn't use PartitionAlloc as malloc on the Mac (its allocator shim is built
 * to dispatch to the system zones), so every malloc and free goes to 10.6's szone. That is
 * magazine malloc: one magazine per CPU (picked through the commpage's cpu_number), each behind
 * an OSSpinLock, and a block freed on another CPU than it came from locks that magazine. In a
 * renderer playing video, malloc/free were about a quarter of the busy time, much of it in
 * __spin_lock (10.6's OSSpinLock gives up the CPU for a millisecond under contention).
 *
 * This keeps a small cache of freed blocks per thread, per size class, for blocks up to 32 KB,
 * and serves malloc from it without a lock. Memory still belongs to the szone: the cache holds
 * blocks the szone has handed out, refills tiny classes with the szone's own batch_malloc and
 * returns blocks with its batch_free. Nothing else changes: the zone, its size(), introspection,
 * malloc_size/malloc_zone_from_ptr, CoreFoundation's allocators (which captured this zone at
 * start-up) and every block allocated before this was installed work as before. Only the
 * function pointers of the default zone are replaced, in a constructor, so before Chromium's
 * allocator shim copies them (Chromium's shim then calls these as "the system's").
 *
 * Hardening (no weaker than the szone's checksummed free lists):
 * - a cached block holds w0 = next ^ secret ^ (address >> 4) and w1 = w0 ^ key (random 64-bit
 *   secret and key per process). Popping a block whose words don't match aborts (a write after
 *   free), as does a next pointer that isn't 16-byte aligned. The list heads are kept xored
 *   with the secret too.
 * - freeing a block whose words match (w0 ^ w1 == key) is a double free, from any thread: abort.
 *   A block handed out has both words cleared, so a live block can't match by accident.
 * - the per-thread caches live in their own mmap'd pages, not next to heap blocks.
 * Blocks leave the cache for the szone after the words are cleared, where its own checks apply.
 *
 * Bounds: at most 32 blocks per class (fewer for larger classes) and 128 KB per thread; a full
 * class gives half back to the szone. A thread's cache goes back to the szone when it exits.
 * No files, Mach services or locks at run time (a mutex only when a thread's first cache is
 * made or released), so the sandbox and fork are unaffected.
 *
 * SNOW_MALLOC=system leaves the zone alone. */
#include "snow.h"

typedef struct malloc_zone malloc_zone_t;
struct malloc_zone {
  void *reserved1, *reserved2;
  size_t (*size)(malloc_zone_t *, const void *);
  void *(*malloc)(malloc_zone_t *, size_t);
  void *(*calloc)(malloc_zone_t *, size_t, size_t);
  void *(*valloc)(malloc_zone_t *, size_t);
  void (*free)(malloc_zone_t *, void *);
  void *(*realloc)(malloc_zone_t *, void *, size_t);
  void (*destroy)(malloc_zone_t *);
  const char *zone_name;
  unsigned (*batch_malloc)(malloc_zone_t *, size_t, void **, unsigned);
  void (*batch_free)(malloc_zone_t *, void **, unsigned);
  void *introspect;
  unsigned version;
  void *(*memalign)(malloc_zone_t *, size_t, size_t);
  void (*free_definite_size)(malloc_zone_t *, void *, size_t);
};
malloc_zone_t *malloc_default_zone(void);
char *getenv(const char *);
void arc4random_buf(void *, size_t);
void *mmap(void *, size_t, int, int, int, int64_t);
int mprotect(void *, size_t, int);
int pthread_atfork(void (*)(void), void (*)(void), void (*)(void));

#define TINY_MAX 1008            /* 10.6 szone: tiny blocks up to 1008 bytes, 16-byte quantum */
#define CACHE_MAX 32768          /* small blocks: 512-byte quantum */
#define NCLASS 127               /* 1..63 tiny (16·c), 64..126 small (512·(c-62)) */
#define THREAD_BYTES (128 * 1024)

struct tcache {
  uintptr_t head[NCLASS];        /* xored with g_secret */
  uint16_t count[NCLASS];
  size_t bytes;
  struct tcache *next_free;      /* free list of tcache slots */
};

static malloc_zone_t *g_zone;
static malloc_zone_t g_orig;     /* the szone's own functions */
static uintptr_t g_secret, g_key;
static pthread_key_t g_tsd;
static int g_direct_tsd;         /* %gs:0x60 + 8·key is the TSD slot (checked at start) */
static uint16_t g_limit[NCLASS];
static pthread_mutex_t g_slots_lock = PTHREAD_MUTEX_INITIALIZER;
static struct tcache *g_slots;

#define DEAD ((struct tcache *)1)  /* thread is exiting: bypass the cache */

static inline size_t class_size(unsigned c) { return c < 64 ? (size_t)c << 4 : (size_t)(c - 62) << 9; }
static inline unsigned class_for_request(size_t s) {   /* smallest class whose blocks fit s */
  if (s <= TINY_MAX) return s ? (unsigned)((s + 15) >> 4) : 1;
  return 62 + (unsigned)((s + 511) >> 9);
}
static inline unsigned class_for_block(size_t s) {     /* largest class not bigger than the block */
  return s < 1024 ? (unsigned)(s >> 4) : 62 + (unsigned)(s >> 9);
}

static inline struct tcache *tsd_get(void) {
  void *v;
  if (__builtin_expect(g_direct_tsd, 1)) __asm__("movq %%gs:0x60(,%1,8), %0" : "=r"(v) : "r"(g_tsd));
  else v = pthread_getspecific(g_tsd);
  return v;
}

__attribute__((noreturn, noinline)) static void heap_abort(const char *what, const void *p) {
  char m[96]; int n = 0;
  const char *pre = "libsnow: malloc: ";
  while (*pre) m[n++] = *pre++;
  while (*what && n < 70) m[n++] = *what++;
  m[n++] = ' '; m[n++] = '0'; m[n++] = 'x';
  for (int i = 60; i >= 0; i -= 4) m[n++] = "0123456789abcdef"[((uintptr_t)p >> i) & 15];
  m[n++] = '\n';
  write(2, m, (size_t)n);
  abort();
}

static struct tcache *tcache_new(void) {
  pthread_mutex_lock(&g_slots_lock);
  struct tcache *t = g_slots;
  if (!t) {
    /* 64 KB at a time, carved into slots; never returned (a few per process) */
    char *p = mmap(NULL, 65536, 3 /* PROT_READ|PROT_WRITE */, 0x1002 /* MAP_ANON|MAP_PRIVATE */, -1, 0);
    if (p == (char *)-1) { pthread_mutex_unlock(&g_slots_lock); return NULL; }
    size_t sz = (sizeof(struct tcache) + 63) & ~(size_t)63;
    for (size_t o = 0; o + sz <= 65536; o += sz) {
      struct tcache *s = (struct tcache *)(p + o);
      s->next_free = g_slots; g_slots = s;
    }
    t = g_slots;
  }
  g_slots = t->next_free;
  pthread_mutex_unlock(&g_slots_lock);
  memset(t, 0, sizeof *t);
  for (unsigned c = 0; c < NCLASS; c++) t->head[c] = g_secret;   /* empty: encoded NULL */
  return t;
}

static __attribute__((noinline)) struct tcache *tcache_first(void) {
  if (tsd_get() == DEAD) return NULL;
  struct tcache *t = tcache_new();
  if (t) pthread_setspecific(g_tsd, t);
  return t;
}
static inline struct tcache *tcache_get(void) {
  struct tcache *t = tsd_get();
  if (__builtin_expect((uintptr_t)t > 1, 1)) return t;
  return tcache_first();
}

/* pop the first block of class c (the caller checked count > 0) */
static inline void *pop(struct tcache *t, unsigned c) {
  uintptr_t *b = (uintptr_t *)(t->head[c] ^ g_secret);
  uintptr_t w0 = b[0], w1 = b[1];
  if (__builtin_expect((w0 ^ w1) != g_key, 0)) heap_abort("freed block was modified at", b);
  uintptr_t next = w0 ^ g_secret ^ ((uintptr_t)b >> 4);
  if (__builtin_expect(next & 15, 0)) heap_abort("corrupt free list at", b);
  t->head[c] = next ^ g_secret;
  t->count[c]--;
  t->bytes -= class_size(c);
  b[0] = 0; b[1] = 0;
  return b;
}
static inline void push(struct tcache *t, unsigned c, void *p) {
  uintptr_t *b = p;
  uintptr_t w0 = t->head[c] ^ ((uintptr_t)b >> 4);    /* = next ^ g_secret ^ (b >> 4) */
  b[0] = w0; b[1] = w0 ^ g_key;
  t->head[c] = (uintptr_t)b ^ g_secret;
  t->count[c]++;
  t->bytes += class_size(c);
}

/* give up to n blocks of class c back to the szone */
static __attribute__((noinline)) void flush(struct tcache *t, unsigned c, unsigned n) {
  void *v[32];
  while (n && t->count[c]) {
    unsigned k = 0;
    while (k < 32 && n && t->count[c]) { v[k++] = pop(t, c); n--; }
    g_orig.batch_free(g_zone, v, k);
  }
}

static void tcache_exit(void *v) {
  struct tcache *t = v;
  if ((uintptr_t)t > 1) {
    for (unsigned c = 1; c < NCLASS; c++) flush(t, c, t->count[c]);
    pthread_mutex_lock(&g_slots_lock);
    t->next_free = g_slots; g_slots = t;
    pthread_mutex_unlock(&g_slots_lock);
  }
  pthread_setspecific(g_tsd, DEAD);   /* frees in later TSD destructors bypass the cache */
}

static __attribute__((noinline)) void *refill(struct tcache *t, unsigned c) {
  if (c >= 64) return NULL;           /* small: the szone has no batch call for these */
  void *v[16];                        /* tiny: refill with one szone lock */
  unsigned want = g_limit[c] / 2 < 16 ? g_limit[c] / 2 : 16;
  if (t->bytes + want * class_size(c) > THREAD_BYTES) return NULL;
  unsigned got = g_orig.batch_malloc(g_zone, class_size(c), v, want);
  if (got == 0) return NULL;
  for (unsigned i = 1; i < got; i++) push(t, c, v[i]);
  return v[0];
}

static inline __attribute__((always_inline)) void *cache_malloc(size_t size) {
  if (size > CACHE_MAX) return NULL;
  unsigned c = class_for_request(size);
  struct tcache *t = tcache_get();
  if (!t) return NULL;
  if (__builtin_expect(t->count[c] != 0, 1)) return pop(t, c);
  return refill(t, c);
}

/* returns 1 if the block went into the cache */
static inline __attribute__((always_inline)) int cache_free(void *p, size_t size) {
  if (size < 16 || size > CACHE_MAX || ((uintptr_t)p & 15)) return 0;
  uintptr_t *b = p;
  if (__builtin_expect((b[0] ^ b[1]) == g_key, 0)) heap_abort("double free of", p);
  struct tcache *t = tcache_get();
  if (!t) return 0;
  unsigned c = class_for_block(size);
  if (__builtin_expect(t->count[c] >= g_limit[c], 0)) flush(t, c, (t->count[c] + 1) / 2);
  if (t->bytes + class_size(c) > THREAD_BYTES) return 0;
  push(t, c, p);
  return 1;
}

static void *z_malloc(malloc_zone_t *z, size_t size) {
  void *p = cache_malloc(size);
  return p ? p : g_orig.malloc(z, size);
}
static void *z_calloc(malloc_zone_t *z, size_t n, size_t size) {
  size_t total;
  if (!__builtin_mul_overflow(n, size, &total) && total <= CACHE_MAX) {
    void *p = cache_malloc(total);
    if (p) { memset(p, 0, total); return p; }
  }
  return g_orig.calloc(z, n, size);
}
static void z_free(malloc_zone_t *z, void *p) {
  if (!p) return;
  size_t size = g_orig.size(z, p);    /* 0: not a live block of this zone, the szone reports it */
  if (size && cache_free(p, size)) return;
  g_orig.free(z, p);
}
static void z_free_definite_size(malloc_zone_t *z, void *p, size_t size) {
  if (cache_free(p, size)) return;
  g_orig.free_definite_size(z, p, size);
}
static void z_batch_free(malloc_zone_t *z, void **v, unsigned n) {
  for (unsigned i = 0; i < n; i++) if (v[i]) z_free(z, v[i]);
}

static void slots_lock(void) { pthread_mutex_lock(&g_slots_lock); }
static void slots_unlock(void) { pthread_mutex_unlock(&g_slots_lock); }

EXPORT const char *snow_malloc_state(void) { return g_zone ? "cache" : "system"; }

__attribute__((constructor)) static void snow_malloc_init(void) {
  const char *e = getenv("SNOW_MALLOC");
  if (e && !strcmp(e, "system")) return;
  malloc_zone_t *z = malloc_default_zone();
  /* only the 10.6 szone this was written against: version 6, its name, both batch calls */
  if (!z || z->version != 6 || !z->zone_name || strcmp(z->zone_name, "DefaultMallocZone") ||
      !z->batch_malloc || !z->batch_free || !z->free_definite_size || !z->size) {
    static const char m[] = "libsnow: malloc: default zone is not the 10.6 szone, cache not installed\n";
    write(2, m, sizeof m - 1);
    return;
  }
  if (pthread_key_create(&g_tsd, tcache_exit)) return;
  pthread_atfork(slots_lock, slots_unlock, slots_unlock);
  /* is the TSD slot where 10.6 keeps it? (fix_gs_tsd.py relies on the same layout) */
  static int probe;
  pthread_setspecific(g_tsd, &probe);
  void *v; __asm__("movq %%gs:0x60(,%1,8), %0" : "=r"(v) : "r"(g_tsd));
  g_direct_tsd = v == &probe;
  pthread_setspecific(g_tsd, NULL);
  do arc4random_buf(&g_secret, sizeof g_secret); while (!g_secret);
  do arc4random_buf(&g_key, sizeof g_key); while (!g_key);
  for (unsigned c = 1; c < NCLASS; c++) {
    size_t n = 32768 / class_size(c);
    g_limit[c] = n > 32 ? 32 : n < 2 ? 2 : (uint16_t)n;
  }
  g_orig = *z;
  g_zone = z;
  /* the szone's struct is writable on 10.6 (version < 8); make sure anyway */
  uintptr_t pg = (uintptr_t)z & ~(uintptr_t)4095;
  mprotect((void *)pg, ((uintptr_t)(z + 1) - pg + 4095) & ~(uintptr_t)4095, 3);
  /* free side first, so blocks from the cache can always be freed */
  z->batch_free = z_batch_free;
  z->free_definite_size = z_free_definite_size;
  z->free = z_free;
  z->calloc = z_calloc;
  z->malloc = z_malloc;
  if (getenv("SNOW_MALLOC_LOG")) {
    static const char m[] = "libsnow: malloc: per-thread cache on the default zone\n";
    write(2, m, sizeof m - 1);
  }
}
