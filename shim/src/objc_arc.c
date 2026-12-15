/* libsnow: ARC runtime entry points that arrived in the 10.7 Objective-C runtime.
 * Strong references just send retain/release/autorelease.
 * Weak references use a side table: each weakly referenced object gets an associated
 * "sentinel" object. When the object is deallocated its associations are released, and the
 * sentinel's -dealloc zeroes every __weak variable that still points at it.
 * Limitation: the zeroing happens at the end of the object's dealloc, not the start.
 */
#include "snow.h"

static SEL_t s_retain, s_release, s_autorelease, s_alloc, s_init, s_drain;
static Class_t c_pool, c_sentinel;
static pthread_mutex_t weak_lock = PTHREAD_MUTEX_INITIALIZER;
static char sentinel_key;

static void sels(void) {
  if (s_retain) return;
  s_release = sel_registerName("release");
  s_autorelease = sel_registerName("autorelease");
  s_alloc = sel_registerName("alloc");
  s_init = sel_registerName("init");
  s_drain = sel_registerName("drain");
  c_pool = objc_getClass("NSAutoreleasePool");
  __atomic_store_n(&s_retain, sel_registerName("retain"), __ATOMIC_RELEASE);
}

#define SEND(o, s) (MSG(id_t, id_t, SEL_t)(o, s))

EXPORT id_t objc_retain(id_t o) { if (o) { sels(); SEND(o, s_retain); } return o; }
EXPORT void objc_release(id_t o) { if (o) { sels(); SEND(o, s_release); } }
EXPORT id_t objc_autorelease(id_t o) { if (o) { sels(); SEND(o, s_autorelease); } return o; }
EXPORT id_t objc_autoreleaseReturnValue(id_t o) { return objc_autorelease(o); }
EXPORT id_t objc_retainAutorelease(id_t o) { return objc_autorelease(objc_retain(o)); }
EXPORT id_t objc_retainAutoreleaseReturnValue(id_t o) { return objc_autorelease(objc_retain(o)); }
EXPORT id_t objc_retainAutoreleasedReturnValue(id_t o) { return objc_retain(o); }
EXPORT id_t objc_retainBlock(id_t b) { return b ? (id_t)_Block_copy(b) : b; }
EXPORT void objc_storeStrong(id_t *loc, id_t o) {
  id_t old = *loc;
  objc_retain(o);
  *loc = o;
  objc_release(old);
}
EXPORT void *objc_autoreleasePoolPush(void) {
  sels();
  return SEND(SEND((id_t)c_pool, s_alloc), s_init);
}
EXPORT void objc_autoreleasePoolPop(void *pool) { if (pool) SEND((id_t)pool, s_drain); }

/* ---- weak references ---- */
struct sentinel_ivars { id_t isa; id_t target; id_t **locs; size_t n, cap; };

static void sentinel_dealloc(id_t self, SEL_t cmd) {
  (void)cmd;
  struct sentinel_ivars *s = (void *)self;
  pthread_mutex_lock(&weak_lock);
  for (size_t i = 0; i < s->n; i++)
    if (*s->locs[i] == s->target) *s->locs[i] = 0;
  pthread_mutex_unlock(&weak_lock);
  free(s->locs);
  /* NSObject's -dealloc frees the instance */
  struct { id_t receiver; Class_t super_class; } sup = { self, objc_getClass("NSObject") };
  extern void objc_msgSendSuper(void);
  ((void (*)(void *, SEL_t))objc_msgSendSuper)(&sup, sel_registerName("dealloc"));
}

static Class_t sentinel_class(void) {
  if (!c_sentinel) {
    Class_t c = objc_allocateClassPair(objc_getClass("NSObject"), "SnowWeakSentinel", 0);
    extern signed char class_addIvar(Class_t, const char *, size_t, uint8_t, const char *);
    class_addIvar(c, "target", 8, 3, "@");
    class_addIvar(c, "locs", 8, 3, "^v");
    class_addIvar(c, "n", 8, 3, "Q");
    class_addIvar(c, "cap", 8, 3, "Q");
    class_addMethod(c, sel_registerName("dealloc"), (IMP_t)sentinel_dealloc, "v@:");
    objc_registerClassPair(c);
    c_sentinel = c;
  }
  return c_sentinel;
}

/* caller holds weak_lock */
static void weak_unregister(id_t *loc, id_t obj) {
  if (!obj) return;
  struct sentinel_ivars *s = (void *)objc_getAssociatedObject(obj, &sentinel_key);
  if (!s) return;
  for (size_t i = 0; i < s->n; i++)
    if (s->locs[i] == loc) { s->locs[i] = s->locs[--s->n]; return; }
}

static void weak_register(id_t *loc, id_t obj) {
  struct sentinel_ivars *s = (void *)objc_getAssociatedObject(obj, &sentinel_key);
  if (!s) {
    sels();
    id_t sent = SEND((id_t)sentinel_class(), s_alloc);
    s = (void *)sent;
    s->target = obj;
    objc_setAssociatedObject(obj, &sentinel_key, sent, 1 /* RETAIN_NONATOMIC */);
    SEND(sent, s_release);   /* now owned by the association */
  }
  if (s->n == s->cap) {
    s->cap = s->cap ? s->cap * 2 : 4;
    s->locs = realloc(s->locs, s->cap * sizeof *s->locs);
  }
  s->locs[s->n++] = loc;
}

EXPORT id_t objc_storeWeak(id_t *loc, id_t obj) {
  pthread_mutex_lock(&weak_lock);
  id_t old = *loc;
  if (old != obj) {
    weak_unregister(loc, old);
    *loc = obj;
    if (obj) weak_register(loc, obj);
  }
  pthread_mutex_unlock(&weak_lock);
  return obj;
}
EXPORT id_t objc_initWeak(id_t *loc, id_t obj) { *loc = 0; return objc_storeWeak(loc, obj); }
EXPORT void objc_destroyWeak(id_t *loc) { objc_storeWeak(loc, 0); }
EXPORT id_t objc_loadWeakRetained(id_t *loc) {
  pthread_mutex_lock(&weak_lock);
  id_t o = objc_retain(*loc);
  pthread_mutex_unlock(&weak_lock);
  return o;
}
EXPORT id_t objc_loadWeak(id_t *loc) { return objc_autorelease(objc_loadWeakRetained(loc)); }
EXPORT void objc_copyWeak(id_t *to, id_t *from) {
  id_t o = objc_loadWeakRetained(from);
  objc_initWeak(to, o);
  objc_release(o);
}
EXPORT void objc_moveWeak(id_t *to, id_t *from) {
  objc_copyWeak(to, from);
  objc_destroyWeak(from);
}
