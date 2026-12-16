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

/* ---- entropy ----
 * getentropy (10.12): Chromium 127's base::RandBytes, PartitionAlloc and BoringSSL call it
 * unconditionally (124 checked for it). arc4random_buf (10.7): absl and others.
 * Both read /dev/urandom (10.6: Yarrow, seeded by the kernel) through a descriptor opened when
 * libsnow loads, before any sandbox is applied. Chromium's profiles allow reading /dev/urandom
 * too, so it is reopened if that descriptor is gone. Before each read the descriptor is checked
 * to still be the random device (same st_rdev): if something closed it and the number was reused
 * for another file, that file's bytes must not become key material.
 * No fallback to time, pid or 10.6's RC4 arc4random: getentropy fails with EIO (BoringSSL and
 * base::RandBytes then abort), arc4random_buf, which can't report errors, aborts. */
int open(const char *, int, ...); int close(int); int fcntl(int, int, ...);
ssize_t read(int, void *, size_t); int *__error(void);
struct snow_stat64 { int32_t dev; uint16_t mode, nlink; uint64_t ino; uint32_t uid, gid; int32_t rdev; char rest[120]; };
int fstat64(int, struct snow_stat64 *);
static int urandom_fd = -1;
static int32_t urandom_rdev = -1;
static pthread_mutex_t urandom_lock = PTHREAD_MUTEX_INITIALIZER;
static int urandom_is(int fd, int32_t rdev) {
  struct snow_stat64 st;
  return fd >= 0 && fstat64(fd, &st) == 0 && (st.mode & 0170000) == 0020000 /* S_IFCHR */ &&
         (rdev < 0 || st.rdev == rdev);
}
static int urandom_open(void) {   /* caller holds urandom_lock (or runs before threads exist) */
  int fd = open("/dev/urandom", 0 /* O_RDONLY */);
  if (fd < 0) return -1;
  struct snow_stat64 st;
  if (fstat64(fd, &st) != 0 || (st.mode & 0170000) != 0020000) { close(fd); return -1; }
  fcntl(fd, 2 /* F_SETFD */, 1 /* FD_CLOEXEC */);
  urandom_fd = fd; urandom_rdev = st.rdev;
  return fd;
}
__attribute__((constructor)) static void snow_urandom_init(void) { urandom_open(); }
static int urandom_fill(uint8_t *p, size_t n) {
  pthread_mutex_lock(&urandom_lock);
  int fd = urandom_fd;
  if (!urandom_is(fd, urandom_rdev)) fd = urandom_open();   /* the old number is not ours: don't close it */
  while (fd >= 0 && n) {
    ssize_t k = read(fd, p, n);
    if (k < 0 && *__error() == 4 /* EINTR */) continue;
    if (k <= 0) break;
    p += k; n -= (size_t)k;
  }
  pthread_mutex_unlock(&urandom_lock);
  return n ? -1 : 0;
}
EXPORT int getentropy(void *buf, size_t n) {
  if (n > 256) { *__error() = 5 /* EIO */; return -1; }
  if (urandom_fill(buf, n)) { *__error() = 5 /* EIO */; return -1; }
  return 0;
}
EXPORT void arc4random_buf(void *buf, size_t n) {
  if (urandom_fill(buf, n)) {
    static const char m[] = "libsnow: arc4random_buf: /dev/urandom unavailable\n";
    write(2, m, sizeof m - 1);
    abort();
  }
}

/* aligned_alloc (C11, 10.15): weak in Chromium 127 (Dawn), called without a check. */
int posix_memalign(void **, size_t, size_t);
EXPORT void *aligned_alloc(size_t align, size_t size) {
  void *p = NULL;
  if (align < sizeof(void *)) align = sizeof(void *);
  return posix_memalign(&p, align, size) == 0 ? p : NULL;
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

/* ---- POSIX_SPAWN_CLOEXEC_DEFAULT (10.7) ----
 * base::LaunchProcess starts every child (renderers, GPU, utilities) with posix_spawn and
 * POSIX_SPAWN_CLOEXEC_DEFAULT: the child gets only the descriptors named in the file actions.
 * 10.6 rejects the flag, so it has to be stripped, and 10.6 also ignores O_CLOEXEC in open().
 * Without more, every child inherited all of the browser's descriptors: the profile's
 * databases (Cookies, Login Data, History, Web Data...), sockets, pipes. A sandboxed renderer
 * could read and write them through the inherited descriptors, whatever its profile says.
 *
 * Emulation: whenever the flag is asked for (posix_spawnattr_setflags) and again right before
 * the spawn (posix_spawn/posix_spawnp, for an attr that asked for it), every descriptor >= 3 of
 * the parent is marked close-on-exec. The file actions still pass what Chromium hands the child:
 * dup2 clears close-on-exec on its target, and posix_spawn_file_actions_addinherit_np below is a
 * dup2 round trip. 0-2 are left alone (Chromium maps them explicitly). The marks stay in the
 * parent: nothing there relies on a plain exec inheriting a descriptor (on 10.7+ none would). */
#define SNOW_POSIX_SPAWN_CLOEXEC_DEFAULT 0x4000
int proc_pidinfo(int, int, uint64_t, void *, int);
int getdtablesize(void); pid_t getpid(void);
struct snow_proc_fdinfo { int32_t fd; uint32_t type; };
static void cloexec_all(void) {
  struct snow_proc_fdinfo stackbuf[512], *fds = stackbuf;
  int cap = (int)(sizeof stackbuf), got = proc_pidinfo(getpid(), 1 /* PROC_PIDLISTFDS */, 0, fds, cap);
  if (got >= cap) {   /* more than 512 descriptors: ask for the size */
    int need = proc_pidinfo(getpid(), 1, 0, NULL, 0);
    fds = need > 0 ? malloc((size_t)need + 64 * sizeof *fds) : NULL;
    got = fds ? proc_pidinfo(getpid(), 1, 0, fds, need + 64 * (int)sizeof *fds) : -1;
  }
  if (got > 0) {
    for (int i = 0; i < got / (int)sizeof *fds; i++) {
      int fd = fds[i].fd, fl;
      if (fd > 2 && (fl = fcntl(fd, 1 /* F_GETFD */)) >= 0 && !(fl & 1)) fcntl(fd, 2 /* F_SETFD */, fl | 1);
    }
  } else {   /* proc_pidinfo failed: walk the table */
    int max = getdtablesize();
    if (max > 65536) max = 65536;
    for (int fd = 3; fd < max; fd++) {
      int fl = fcntl(fd, 1);
      if (fl >= 0 && !(fl & 1)) fcntl(fd, 2, fl | 1);
    }
  }
  if (fds != stackbuf) free(fds);
}
/* attrs (the opaque pointer inside posix_spawnattr_t) that asked for the flag */
static void *cloexec_attrs[64];
static unsigned cloexec_next;
static pthread_mutex_t cloexec_lock = PTHREAD_MUTEX_INITIALIZER;

typedef int (*setflags_fn)(posix_spawnattr_t *, short);
EXPORT int posix_spawnattr_setflags(posix_spawnattr_t *attr, short flags) {
  static setflags_fn real;
  if (!real) {
    void *h = dlopen("/usr/lib/libSystem.B.dylib", RTLD_LAZY | RTLD_NOLOAD);
    real = (setflags_fn)dlsym(h, "posix_spawnattr_setflags");
  }
  if ((flags & SNOW_POSIX_SPAWN_CLOEXEC_DEFAULT) && attr) {
    pthread_mutex_lock(&cloexec_lock);
    cloexec_attrs[cloexec_next++ % 64] = *attr;
    pthread_mutex_unlock(&cloexec_lock);
    cloexec_all();
  }
  return real(attr, (short)(flags & ~SNOW_POSIX_SPAWN_CLOEXEC_DEFAULT));
}
static void cloexec_before_spawn(const posix_spawnattr_t *attr) {
  if (!attr || !*attr) return;
  int hit = 0;
  pthread_mutex_lock(&cloexec_lock);
  for (int i = 0; i < 64 && !hit; i++) hit = cloexec_attrs[i] == *attr;
  pthread_mutex_unlock(&cloexec_lock);
  if (hit) cloexec_all();   /* descriptors opened since setflags */
}
typedef int (*spawn_fn)(pid_t *, const char *, const posix_spawn_file_actions_t *, const posix_spawnattr_t *,
                        char *const[], char *const[]);
EXPORT int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa,
                       const posix_spawnattr_t *attr, char *const argv[], char *const envp[]) {
  static spawn_fn real;
  if (!real) real = (spawn_fn)dlsym(dlopen("/usr/lib/libSystem.B.dylib", RTLD_LAZY | RTLD_NOLOAD), "posix_spawn");
  cloexec_before_spawn(attr);
  return real(pid, path, fa, attr, argv, envp);
}
EXPORT int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *fa,
                        const posix_spawnattr_t *attr, char *const argv[], char *const envp[]) {
  static spawn_fn real;
  if (!real) real = (spawn_fn)dlsym(dlopen("/usr/lib/libSystem.B.dylib", RTLD_LAZY | RTLD_NOLOAD), "posix_spawnp");
  cloexec_before_spawn(attr);
  return real(pid, file, fa, attr, argv, envp);
}

/* libdispatch data objects arrived in 10.7. Only ANGLE's Metal path uses this. */
EXPORT void *dispatch_data_create(const void *buf, size_t size, void *queue, void *destructor) {
  (void)buf; (void)size; (void)queue; (void)destructor;
  return NULL;
}

/* Sandbox extensions don't exist on 10.6 (profiles: see sandbox.c). */
EXPORT const char *const APP_SANDBOX_READ = "com.apple.app-sandbox.read";
EXPORT const char *const APP_SANDBOX_READ_WRITE = "com.apple.app-sandbox.read-write";
EXPORT char *sandbox_extension_issue_file(const char *ext, const char *path, uint32_t flags) {
  (void)ext; (void)path; (void)flags; return NULL;
}
EXPORT int64_t sandbox_extension_consume(const char *token) { (void)token; return -1; }
EXPORT int sandbox_extension_release(int64_t h) { (void)h; return 0; }
/* sandbox_init_with_parameters, sandbox_compile_string, sandbox_apply: see sandbox.c */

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

