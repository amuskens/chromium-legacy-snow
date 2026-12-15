/* libsnow: libSystem functions that Chromium Legacy imports but 10.6 lacks. */
#include "snow.h"

EXPORT size_t strnlen(const char *s, size_t n) {
  const char *e = memchr(s, 0, n);
  return e ? (size_t)(e - s) : n;
}

EXPORT wchar_t *wcsdup(const wchar_t *s) {
  size_t n = (wcslen(s) + 1) * sizeof(wchar_t);
  wchar_t *d = malloc(n);
  if (d) memcpy(d, s, n);
  return d;
}

EXPORT void arc4random_buf(void *buf, size_t n) {
  uint8_t *p = buf;
  while (n) {
    uint32_t r = arc4random();
    size_t k = n < 4 ? n : 4;
    memcpy(p, &r, k);
    p += k; n -= k;
  }
}

EXPORT __attribute__((noreturn)) void abort_report_np(const char *fmt, ...) {
  char buf[1024];
  va_list ap; va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof buf - 1, fmt, ap);
  va_end(ap);
  if (n < 0) n = 0;
  if (n > (int)sizeof buf - 2) n = sizeof buf - 2;
  buf[n++] = '\n';
  write(2, buf, n);
  abort();
}

struct snow_float2 { float s, c; };
EXPORT struct snow_float2 __sincosf_stret(float x) {
  struct snow_float2 r = { sinf(x), cosf(x) };
  return r;
}

/* 10.7 API: like getsectbynamefromheader_64 but returns the slid address. */
EXPORT uint8_t *getsectiondata(const struct mach_header_64 *mh, const char *segname,
                               const char *sectname, unsigned long *size) {
  const uint8_t *p = (const uint8_t *)(mh + 1);
  intptr_t slide = 0; int have_slide = 0;
  for (uint32_t i = 0; i < mh->ncmds; i++, p += ((const struct load_command *)p)->cmdsize) {
    const struct load_command *lc = (const void *)p;
    if (lc->cmd != LC_SEGMENT_64) continue;
    const struct segment_command_64 *sg = (const void *)p;
    if (!have_slide && strcmp(sg->segname, "__TEXT") == 0) {
      slide = (intptr_t)mh - (intptr_t)sg->vmaddr; have_slide = 1;
    }
  }
  p = (const uint8_t *)(mh + 1);
  for (uint32_t i = 0; i < mh->ncmds; i++, p += ((const struct load_command *)p)->cmdsize) {
    const struct load_command *lc = (const void *)p;
    if (lc->cmd != LC_SEGMENT_64) continue;
    const struct segment_command_64 *sg = (const void *)p;
    if (strncmp(sg->segname, segname, 16)) continue;
    const struct section_64 *s = (const void *)(sg + 1);
    for (uint32_t k = 0; k < sg->nsects; k++, s++) {
      if (strncmp(s->sectname, sectname, 16) == 0) {
        *size = s->size;
        return (uint8_t *)(s->addr + slide);
      }
    }
  }
  *size = 0;
  return NULL;
}

EXPORT int pthread_mutexattr_setpolicy_np(pthread_mutexattr_t *a, int policy) {
  (void)a; (void)policy;
  return 0;
}

/* 10.7: keep fd open across exec even if FD_CLOEXEC. Emulate with dup2 via a spare slot,
   which clears close-on-exec on the restored descriptor. */
EXPORT int posix_spawn_file_actions_addinherit_np(posix_spawn_file_actions_t *fa, int fd) {
  int tmp = fd + 1000, r;
  if ((r = posix_spawn_file_actions_adddup2(fa, fd, tmp))) return r;
  if ((r = posix_spawn_file_actions_adddup2(fa, tmp, fd))) return r;
  return posix_spawn_file_actions_addclose(fa, tmp);
}

/* posix_spawnattr_setflags: strip POSIX_SPAWN_CLOEXEC_DEFAULT (10.7+), which 10.6 rejects. */
typedef int (*setflags_fn)(posix_spawnattr_t *, short);
EXPORT int posix_spawnattr_setflags(posix_spawnattr_t *attr, short flags) {
  static setflags_fn real;
  if (!real) {
    void *h = dlopen("/usr/lib/libSystem.B.dylib", RTLD_LAZY | RTLD_NOLOAD);
    real = (setflags_fn)dlsym(h, "posix_spawnattr_setflags");
  }
  return real(attr, (short)(flags & ~0x4000));
}

/* libdispatch data objects arrived in 10.7. Only ANGLE's Metal path uses this. */
EXPORT void *dispatch_data_create(const void *buf, size_t size, void *queue, void *destructor) {
  (void)buf; (void)size; (void)queue; (void)destructor;
  return NULL;
}

/* Sandbox: 10.6 has no sandbox extensions and no parameterised profiles that Chromium understands.
   Run Chromium with --no-sandbox; these make that explicit instead of failing silently. */
EXPORT const char *const APP_SANDBOX_READ = "com.apple.app-sandbox.read";
EXPORT const char *const APP_SANDBOX_READ_WRITE = "com.apple.app-sandbox.read-write";
EXPORT char *sandbox_extension_issue_file(const char *ext, const char *path, uint32_t flags) {
  (void)ext; (void)path; (void)flags; return NULL;
}
EXPORT int64_t sandbox_extension_consume(const char *token) { (void)token; return -1; }
EXPORT int sandbox_extension_release(int64_t h) { (void)h; return 0; }
EXPORT int sandbox_init_with_parameters(const char *profile, uint64_t flags, const char *const params[], char **errorbuf) {
  (void)profile; (void)flags; (void)params;
  if (errorbuf) *errorbuf = strdup("libsnow: sandbox profiles are not supported on Mac OS X 10.6; use --no-sandbox");
  return -1;
}

/* CoreFoundation 10.7 hyphenation */
EXPORT Boolean CFStringIsHyphenationAvailableForLocale(CFLocaleRef l) { (void)l; return 0; }
EXPORT CFIndex CFStringGetHyphenationLocationBeforeIndex(CFStringRef s, CFIndex i, CFRange r, CFOptionFlags o,
                                                         CFLocaleRef l, uint32_t *c) {
  (void)s; (void)i; (void)r; (void)o; (void)l; if (c) *c = 0; return kCFNotFound;
}

/* ---- syscall(): emulate per-thread cwd calls that 10.6's kernel lacks ----
   base::LaunchProcess uses __pthread_chdir (348) / __pthread_fchdir (349) to give the
   launching thread its own working directory. 10.6 answers with SIGSYS. We fall back to a
   process-wide chdir and restore the previous directory on __pthread_fchdir(-1). */
int open(const char *, int, ...); int close(int); int chdir(const char *); int fchdir(int);
int *__error(void);
typedef long (*syscall_fn)(int, ...);
static int saved_cwd = -1;
static pthread_mutex_t cwd_lock = PTHREAD_MUTEX_INITIALIZER;

EXPORT long syscall(int number, ...) {
  va_list ap; va_start(ap, number);
  long a1 = __builtin_va_arg(ap, long), a2 = __builtin_va_arg(ap, long), a3 = __builtin_va_arg(ap, long);
  long a4 = __builtin_va_arg(ap, long), a5 = __builtin_va_arg(ap, long), a6 = __builtin_va_arg(ap, long);
  va_end(ap);
  if (number == 348) {                       /* __pthread_chdir(path) */
    pthread_mutex_lock(&cwd_lock);
    if (saved_cwd < 0) saved_cwd = open(".", 0);
    int r = chdir((const char *)a1);
    pthread_mutex_unlock(&cwd_lock);
    return r;
  }
  if (number == 349) {                       /* __pthread_fchdir(fd); -1 = back to process cwd */
    pthread_mutex_lock(&cwd_lock);
    int r = 0;
    if ((int)a1 == -1) {
      if (saved_cwd >= 0) { r = fchdir(saved_cwd); close(saved_cwd); saved_cwd = -1; }
    } else {
      if (saved_cwd < 0) saved_cwd = open(".", 0);
      r = fchdir((int)a1);
    }
    pthread_mutex_unlock(&cwd_lock);
    return r;
  }
  static syscall_fn real;
  if (!real) {
    void *h = dlopen("/usr/lib/libSystem.B.dylib", RTLD_LAZY | RTLD_NOLOAD);
    real = (syscall_fn)dlsym(h, "syscall");
  }
  return real(number, a1, a2, a3, a4, a5, a6);
}

/* A syscall 10.6 doesn't know raises SIGSYS, which kills the process. Ignore it so the call
   just fails with ENOSYS, as it does on later systems for most unsupported calls. */
typedef void (*sighandler_t)(int);
sighandler_t signal(int, sighandler_t);
__attribute__((constructor)) static void snow_signals(void) {
  signal(12 /* SIGSYS */, (sighandler_t)1 /* SIG_IGN */);
}

/* ---- diagnostics / robustness for Mach IPC ---- */
typedef const char *(*mach_err_fn)(int);
static void *libsystem(void) { return dlopen("/usr/lib/libSystem.B.dylib", RTLD_LAZY | RTLD_NOLOAD); }

/* 10.6 can return NULL for codes outside its tables; Chromium's MACH_LOG then crashes in strlen. */
EXPORT const char *mach_error_string(int kr) {
  static mach_err_fn real;
  if (!real) real = (mach_err_fn)dlsym(libsystem(), "mach_error_string");
  const char *s = real ? real(kr) : NULL;
  return s ? s : "(unknown mach error)";
}

/* ---- fileports ----
   10.6's libSystem has fileport_makeport/fileport_makefd, but the 10.6 kernel answers ENOSYS
   (fileports arrived in 10.7). Mojo wraps every file descriptor it sends in a fileport.
   In-process emulation: a fileport is a Mach port we allocate, and we keep a dup() of the fd
   keyed by the port name. fileport_makefd() returns a new dup(). This covers a browser running
   with --single-process; a port from another task is not in our table (-> ENOSYS). */
typedef unsigned int mach_port_t;
typedef int kern_return_t;
extern mach_port_t mach_task_self_;
kern_return_t mach_port_allocate(mach_port_t, int, mach_port_t *);
kern_return_t mach_port_insert_right(mach_port_t, mach_port_t, mach_port_t, int);
kern_return_t mach_port_mod_refs(mach_port_t, mach_port_t, int, int);
kern_return_t mach_port_get_attributes(mach_port_t, mach_port_t, int, int *, unsigned int *);
int fcntl(int, int, ...);
#define MACH_PORT_RIGHT_RECEIVE 1
#define MACH_MSG_TYPE_MAKE_SEND 20
#define MACH_PORT_RECEIVE_STATUS 2
struct fport { mach_port_t name; int fd; };
static struct fport *fports; static size_t nfports, capfports;
static pthread_mutex_t fport_lock = PTHREAD_MUTEX_INITIALIZER;

static int port_has_senders(mach_port_t name) {
  int st[10] = {0}; unsigned int cnt = 10;
  if (mach_port_get_attributes(mach_task_self_, name, MACH_PORT_RECEIVE_STATUS, st, &cnt)) return 0;
  return st[6] != 0;   /* mps_srights: send rights exist anywhere, including in transit */
}

static void fport_collect(void) {   /* caller holds fport_lock */
  for (size_t i = 0; i < nfports;) {
    if (!port_has_senders(fports[i].name)) {
      close(fports[i].fd);
      mach_port_mod_refs(mach_task_self_, fports[i].name, MACH_PORT_RIGHT_RECEIVE, -1);
      fports[i] = fports[--nfports];
    } else i++;
  }
}

EXPORT int fileport_makeport(int fd, mach_port_t *port) {
  int copy = fcntl(fd, 0 /* F_DUPFD */, 0);
  if (copy < 0) return -1;
  fcntl(copy, 2 /* F_SETFD */, 1 /* FD_CLOEXEC */);
  mach_port_t name = 0;
  if (mach_port_allocate(mach_task_self_, MACH_PORT_RIGHT_RECEIVE, &name) ||
      mach_port_insert_right(mach_task_self_, name, name, MACH_MSG_TYPE_MAKE_SEND)) {
    close(copy); *__error() = 12 /* ENOMEM */; return -1;
  }
  pthread_mutex_lock(&fport_lock);
  fport_collect();
  if (nfports == capfports) {
    capfports = capfports ? capfports * 2 : 64;
    fports = realloc(fports, capfports * sizeof *fports);
  }
  fports[nfports++] = (struct fport){name, copy};
  pthread_mutex_unlock(&fport_lock);
  *port = name;
  return 0;
}

EXPORT int fileport_makefd(mach_port_t port) {
  int r = -1;
  pthread_mutex_lock(&fport_lock);
  for (size_t i = 0; i < nfports; i++)
    if (fports[i].name == port) { r = fcntl(fports[i].fd, 0 /* F_DUPFD */, 0); break; }
  pthread_mutex_unlock(&fport_lock);
  if (r < 0) {
    static const char msg[] = "libsnow: fileport_makefd: port not from this process (run with --single-process)\n";
    write(2, msg, sizeof msg - 1);
    *__error() = 78 /* ENOSYS */;
  }
  return r;
}
