/* libsnow: ARC runtime entry points that arrived in the 10.7 Objective-C runtime.
 * Strong references just send retain/release/autorelease.
 * Weak references use a side table: each weakly referenced object gets an associated
 * "sentinel" object that lists the __weak variables pointing at it.
 *
 * The real runtime makes a weak load return nil from the moment an object starts
 * deallocating. Here the object's class (its most derived class, when the first weak
 * reference to an instance is formed) gets its -dealloc wrapped: the wrapper zeroes the weak
 * variables and marks the sentinel dead before the class's own dealloc code runs, so nothing
 * in the dealloc chain or on another thread can load, retain and resurrect the object
 * through a weak variable, and a weak store of a dying object stores nil.
 * The wrappers are a fixed set of functions (one per class); past that, and for classes
 * whose instances are freed without -dealloc (CF-bridged), the sentinel's own -dealloc
 * zeroes the variables when the object's associations are released, at the end of dealloc.
 * Left over: the instant between the last release and the start of -dealloc.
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
struct sentinel_ivars { id_t isa; id_t target; id_t **locs; size_t n, cap, dead; };

/* caller holds weak_lock */
static void zero_locs(struct sentinel_ivars *s) {
  for (size_t i = 0; i < s->n; i++)
    if (*s->locs[i] == s->target) *s->locs[i] = 0;
  s->n = 0;
}

static void sentinel_dealloc(id_t self, SEL_t cmd) {
  (void)cmd;
  struct sentinel_ivars *s = (void *)self;
  pthread_mutex_lock(&weak_lock);
  zero_locs(s);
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
    class_addIvar(c, "dead", 8, 3, "Q");
    class_addMethod(c, sel_registerName("dealloc"), (IMP_t)sentinel_dealloc, "v@:");
    objc_registerClassPair(c);
    c_sentinel = c;
  }
  return c_sentinel;
}

/* ---- -dealloc wrappers ---- */
typedef void *Method_t;
Method_t class_getInstanceMethod(Class_t, SEL_t);
IMP_t method_getImplementation(Method_t);
IMP_t method_setImplementation(Method_t, IMP_t);
Class_t class_getSuperclass(Class_t);
signed char class_isMetaClass(Class_t);
const char *class_getName(Class_t);
char *strstr(const char *, const char *);

#define NHOOK 256
static struct { Class_t cls; IMP_t orig; } hooks[NHOOK];   /* orig 0: the method was added */
static int nhooks;   /* written under hook_lock; a slot is complete before it is published */
static pthread_mutex_t hook_lock = PTHREAD_MUTEX_INITIALIZER;
static SEL_t s_dealloc;

/* An instance of a hooked class starts deallocating: clear its weak references. */
static void weak_dying(id_t self) {
  pthread_mutex_lock(&weak_lock);
  struct sentinel_ivars *s = (void *)objc_getAssociatedObject(self, &sentinel_key);
  if (s && !s->dead) { zero_locs(s); s->dead = 1; }
  pthread_mutex_unlock(&weak_lock);
}

static void hooked_dealloc(int k, id_t self, SEL_t cmd) {
  weak_dying(self);
  if (hooks[k].orig) { ((void (*)(id_t, SEL_t))hooks[k].orig)(self, cmd); return; }
  /* the class had no -dealloc of its own: continue with its superclass's */
  struct { id_t receiver; Class_t super_class; } sup = { self, class_getSuperclass(hooks[k].cls) };
  extern void objc_msgSendSuper(void);
  ((void (*)(void *, SEL_t))objc_msgSendSuper)(&sup, cmd);
}
/* hook000..hook377: the digits are the index in octal (0##k makes it an octal literal) */
#define H(k) static void hook##k(id_t self, SEL_t cmd) { hooked_dealloc(0##k, self, cmd); }
#define H8(k) H(k##0) H(k##1) H(k##2) H(k##3) H(k##4) H(k##5) H(k##6) H(k##7)
#define H64(k) H8(k##0) H8(k##1) H8(k##2) H8(k##3) H8(k##4) H8(k##5) H8(k##6) H8(k##7)
H64(0) H64(1) H64(2) H64(3)
#define P(k) (IMP_t)hook##k,
#define P8(k) P(k##0) P(k##1) P(k##2) P(k##3) P(k##4) P(k##5) P(k##6) P(k##7)
#define P64(k) P8(k##0) P8(k##1) P8(k##2) P8(k##3) P8(k##4) P8(k##5) P8(k##6) P8(k##7)
static const IMP_t hook_imps[NHOOK] = { P64(0) P64(1) P64(2) P64(3) };

static void hook_class(Class_t c) {
  if (!c || class_isMetaClass(c)) return;   /* weak references to classes: never deallocated */
  int n = __atomic_load_n(&nhooks, __ATOMIC_ACQUIRE);
  for (int i = 0; i < n; i++) if (hooks[i].cls == c) return;
  const char *name = class_getName(c);
  /* toll-free bridged classes are freed by CF without -dealloc; the KVO subclass forwards
     -dealloc to the class it was made from, which is hooked when the reference is formed
     before observation starts, and otherwise falls back to the sentinel */
  if (!name || strstr(name, "NSCF") || !strncmp(name, "NSKVONotifying_", 15)) return;
  pthread_mutex_lock(&hook_lock);
  for (int i = 0; i < nhooks; i++) if (hooks[i].cls == c) goto out;
  if (nhooks == NHOOK) goto out;
  if (!s_dealloc) s_dealloc = sel_registerName("dealloc");
  Method_t m = class_getInstanceMethod(c, s_dealloc);
  Class_t sup = class_getSuperclass(c);
  if (!m) goto out;
  int k = nhooks;
  hooks[k].cls = c;
  if (sup && class_getInstanceMethod(sup, s_dealloc) == m) {   /* inherited: add one */
    hooks[k].orig = 0;
    if (!class_addMethod(c, s_dealloc, hook_imps[k], "v@:")) goto out;
  } else {                                                   /* the class's own: wrap it */
    IMP_t cur = method_getImplementation(m);
    for (int i = 0; i < nhooks; i++) if (cur == hook_imps[i]) goto out;
    hooks[k].orig = cur;
    if (method_setImplementation(m, hook_imps[k]) != cur) {   /* changed under us: undo */
      method_setImplementation(m, cur); goto out;
    }
  }
  __atomic_store_n(&nhooks, k + 1, __ATOMIC_RELEASE);
out:
  pthread_mutex_unlock(&hook_lock);
}

/* caller holds weak_lock */
static void weak_unregister(id_t *loc, id_t obj) {
  if (!obj) return;
  struct sentinel_ivars *s = (void *)objc_getAssociatedObject(obj, &sentinel_key);
  if (!s) return;
  for (size_t i = 0; i < s->n; i++)
    if (s->locs[i] == loc) { s->locs[i] = s->locs[--s->n]; return; }
}

/* caller holds weak_lock; 0 if obj is deallocating (the reference stays nil) */
static int weak_register(id_t *loc, id_t obj) {
  struct sentinel_ivars *s = (void *)objc_getAssociatedObject(obj, &sentinel_key);
  if (!s) {
    sels();
    id_t sent = SEND((id_t)sentinel_class(), s_alloc);
    s = (void *)sent;
    s->target = obj;
    objc_setAssociatedObject(obj, &sentinel_key, sent, 1 /* RETAIN_NONATOMIC */);
    SEND(sent, s_release);   /* now owned by the association */
  }
  if (s->dead) return 0;
  if (s->n == s->cap) {
    s->cap = s->cap ? s->cap * 2 : 4;
    s->locs = realloc(s->locs, s->cap * sizeof *s->locs);
  }
  s->locs[s->n++] = loc;
  return 1;
}

EXPORT id_t objc_storeWeak(id_t *loc, id_t obj) {
  pthread_mutex_lock(&weak_lock);
  id_t old = *loc;
  int fresh = 0;
  if (old != obj) {
    weak_unregister(loc, old);
    *loc = obj;
    if (obj && !weak_register(loc, obj)) *loc = obj = 0;
    fresh = obj != 0;
  }
  pthread_mutex_unlock(&weak_lock);
  /* outside weak_lock: this takes the runtime's locks */
  if (fresh) hook_class(object_getClass(obj));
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
