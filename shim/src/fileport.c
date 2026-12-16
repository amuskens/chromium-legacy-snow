/* libsnow: fileports for Mac OS X 10.6.
 *
 * 10.6's libSystem has fileport_makeport()/fileport_makefd() but its kernel answers ENOSYS
 * (fileports arrived in 10.7). Mojo wraps every file descriptor it sends between processes in
 * a fileport, so we emulate them:
 *
 *   makeport(fd)  allocate a Mach receive right P, remember dup(fd) under P, return a send
 *                 right to P. P joins a port set served by a "fileport server" thread.
 *   makefd(P)     same process: dup() the remembered fd.
 *                 other process: send a request to P; the owner replies with its pid and a
 *                 one-time 64-bit token; connect to the owner's Unix socket
 *                 /tmp/libsnow-fp-<uid>-<pid>, send the token, receive the fd (SCM_RIGHTS).
 *
 * Entries are dropped once no send rights to P exist anywhere (including in transit).
 *
 * Socket files: the owner unlinks its socket at exit (atexit; most child processes end with
 * _exit or a signal and never get there, and sandboxed ones may not unlink anyway), and every
 * process that starts a server first removes the sockets of dead processes. The browser,
 * unsandboxed, also removes its own child processes' sockets when it exits.
 */
#include "snow.h"

typedef unsigned int mach_port_t;
typedef int kern_return_t;
extern mach_port_t mach_task_self_;
kern_return_t mach_port_allocate(mach_port_t, int, mach_port_t *);
kern_return_t mach_port_insert_right(mach_port_t, mach_port_t, mach_port_t, int);
kern_return_t mach_port_mod_refs(mach_port_t, mach_port_t, int, int);
kern_return_t mach_port_move_member(mach_port_t, mach_port_t, mach_port_t);
kern_return_t mach_port_get_attributes(mach_port_t, mach_port_t, int, int *, unsigned int *);
kern_return_t mach_port_deallocate(mach_port_t, mach_port_t);
typedef struct { unsigned int bits, size; mach_port_t remote, local; unsigned int reserved; int id; } mach_msg_header_t;
kern_return_t mach_msg(mach_msg_header_t *, int, unsigned int, unsigned int, mach_port_t, unsigned int, mach_port_t);
#define MACH_PORT_RIGHT_RECEIVE 1
#define MACH_PORT_RIGHT_PORT_SET 3
#define MACH_MSG_TYPE_MOVE_SEND_ONCE 18
#define MACH_MSG_TYPE_COPY_SEND 19
#define MACH_MSG_TYPE_MAKE_SEND 20
#define MACH_MSG_TYPE_MAKE_SEND_ONCE 21
#define MACH_SEND_MSG 1
#define MACH_RCV_MSG 2
#define MACH_RCV_TIMEOUT 0x100
#define MACH_SEND_TIMEOUT 0x10
#define MACH_PORT_RECEIVE_STATUS 2
#define SNOW_MSG_ID 0x534e4f57   /* 'SNOW' */

int fcntl(int, int, ...); int close(int); int *__error(void); pid_t getpid(void); unsigned int getuid(void);
int socket(int, int, int); int bind(int, const void *, unsigned int); int listen(int, int);
int accept(int, void *, unsigned int *); int connect(int, const void *, unsigned int);
int setsockopt(int, int, int, const void *, unsigned int);
int getpeereid(int, unsigned int *, unsigned int *);
void mach_msg_destroy(mach_msg_header_t *);
struct snow_tv { long sec; int usec; };
#define SNOW_SO_SNDTIMEO 0x1005
#define SNOW_SO_RCVTIMEO 0x1006
ssize_t read(int, void *, size_t); int unlink(const char *); int chmod(const char *, unsigned short);
int snprintf(char *, size_t, const char *, ...);
struct iovec { void *base; size_t len; };
struct msghdr { void *name; uint32_t namelen; struct iovec *iov; int iovlen; void *control; uint32_t controllen; int flags; };
ssize_t sendmsg(int, const struct msghdr *, int); ssize_t recvmsg(int, struct msghdr *, int);
struct sockaddr_un { uint8_t len, family; char path[104]; };
/* 10.6 x86_64 readdir() (not $INODE64): 32-bit d_ino */
struct snow_dirent { uint32_t ino; uint16_t reclen; uint8_t type, namlen; char name[256]; };
void *opendir(const char *); struct snow_dirent *readdir(void *); int closedir(void *);
int kill(pid_t, int); int atexit(void (*)(void));
int proc_pidinfo(int, int, uint64_t, void *, int);
#define PROC_PIDTBSDINFO 3
#define ESRCH 3
typedef struct { long sig; char opaque[1160]; } pthread_attr_t_;
typedef void *pthread_t;
int pthread_create(pthread_t *, const void *, void *(*)(void *), void *);
int pthread_detach(pthread_t);
#define AF_UNIX 1
#define SOCK_STREAM 1
#define SOL_SOCKET 0xffff
#define SCM_RIGHTS 1
#define F_DUPFD 0
#define F_SETFD 2

struct fport { mach_port_t name; int fd; };
struct pending { uint64_t token; int fd; };
static struct fport *fports; static size_t nfports, capfports;
static struct pending pend[64]; static int npend;
static pthread_mutex_t fport_lock = PTHREAD_MUTEX_INITIALIZER;
static mach_port_t portset;
static int server_started;
static char sock_path[104];
static pid_t server_pid;

static int dupfd(int fd) {
  int c = fcntl(fd, F_DUPFD, 0);
  if (c >= 0) fcntl(c, F_SETFD, 1 /* FD_CLOEXEC */);
  return c;
}
/* tokens: /dev/urandom through libsnow's arc4random_buf (libc.c), which aborts rather than
   return weak bytes */
void arc4random_buf(void *, size_t);
static uint64_t rand64(void) { uint64_t t; arc4random_buf(&t, sizeof t); return t; }

/* Both ends of a transfer belong to the same user: the socket path is predictable and /tmp is
   shared, so another local user could squat it. Also bound the time either side waits, so a
   peer that connects and sends nothing can't stall the server thread. */
static int same_user_peer_ms(int sock, int ms) {
  struct snow_tv tv = {ms / 1000, (ms % 1000) * 1000};
  setsockopt(sock, SOL_SOCKET, SNOW_SO_RCVTIMEO, &tv, sizeof tv);
  setsockopt(sock, SOL_SOCKET, SNOW_SO_SNDTIMEO, &tv, sizeof tv);
  unsigned int uid = (unsigned int)-1, gid;
  return getpeereid(sock, &uid, &gid) == 0 && uid == getuid();
}

/* Client-side wait for a fileport's owner (fileport_makefd): FP_WAIT_MS normally, FP_WAIT_SHORT_MS
   for FP_PENALTY_S seconds after a wait ran out. */
#define FP_WAIT_MS 500
#define FP_WAIT_SHORT_MS 50
#define FP_PENALTY_S 10
long time(long *);
static volatile long last_timeout;
static int wait_ms(void) { return time(NULL) - last_timeout < FP_PENALTY_S ? FP_WAIT_SHORT_MS : FP_WAIT_MS; }
static void timed_out(void) {
  last_timeout = time(NULL);
  static const char msg[] = "libsnow: fileport owner did not answer in time\n"; write(2, msg, sizeof msg - 1);
}

static int port_has_senders(mach_port_t name) {
  int st[10] = {0}; unsigned int cnt = 10;
  if (mach_port_get_attributes(mach_task_self_, name, MACH_PORT_RECEIVE_STATUS, st, &cnt)) return 1;
  return st[6] != 0;   /* mps_srights */
}

static void collect(void) {   /* caller holds fport_lock */
  for (size_t i = 0; i < nfports;) {
    if (!port_has_senders(fports[i].name)) {
      close(fports[i].fd);
      mach_port_mod_refs(mach_task_self_, fports[i].name, MACH_PORT_RIGHT_RECEIVE, -1);
      fports[i] = fports[--nfports];
    } else i++;
  }
}

/* ---- server side ---- */
struct reply { mach_msg_header_t h; int32_t pid; int32_t ok; uint64_t token; };

static void *mach_server(void *arg) {
  (void)arg;
  for (;;) {
    struct { mach_msg_header_t h; uint8_t body[256]; } req;
    memset(&req, 0, sizeof req);
    if (mach_msg(&req.h, MACH_RCV_MSG, 0, sizeof req, portset, 0, 0) != 0) continue;
    /* Anyone holding a send right to a fileport can send here (a compromised renderer too).
       A request is a bare header with a reply right; anything else is destroyed, so rights
       and out-of-line memory sent to us don't pile up in this process. */
    unsigned int rbits = req.h.bits & 0x1f;
    if ((req.h.bits & 0x80000000u) || req.h.id != SNOW_MSG_ID || !req.h.remote ||
        (rbits != MACH_MSG_TYPE_MOVE_SEND_ONCE && rbits != 17 /* MACH_MSG_TYPE_PORT_SEND */)) {
      mach_msg_destroy(&req.h);
      continue;
    }
    struct reply r; memset(&r, 0, sizeof r);
    r.h.bits = rbits; r.h.size = sizeof r; r.h.remote = req.h.remote;
    r.h.id = SNOW_MSG_ID + 1; r.pid = getpid();
    pthread_mutex_lock(&fport_lock);
    for (size_t i = 0; i < nfports; i++) {
      if (fports[i].name != req.h.local) continue;
      int c = dupfd(fports[i].fd);
      if (c >= 0) {
        if (npend == 64) { close(pend[0].fd); pend[0] = pend[--npend]; }
        pend[npend].token = rand64(); pend[npend].fd = c;
        r.token = pend[npend++].token; r.ok = 1;
      }
      break;
    }
    pthread_mutex_unlock(&fport_lock);
    if (mach_msg(&r.h, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof r, 0, 0, 1000, 0) != 0)
      mach_port_deallocate(mach_task_self_, req.h.remote);   /* the reply right we didn't use */
  }
  return NULL;
}

static int send_fd(int sock, int fd) {
  char byte = 0; struct iovec io = {&byte, 1};
  uint32_t cbuf[4] = {16, SOL_SOCKET, SCM_RIGHTS, (uint32_t)fd};   /* cmsghdr + one int */
  struct msghdr m = {0, 0, &io, 1, cbuf, 16, 0};
  return sendmsg(sock, &m, 0) == 1 ? 0 : -1;
}

static void *socket_server(void *arg) {
  int ls = (int)(intptr_t)arg;
  for (;;) {
    int c = accept(ls, NULL, NULL);
    if (c < 0) continue;
    if (!same_user_peer_ms(c, 3000)) { close(c); continue; }
    uint64_t token = 0; size_t got = 0;
    while (got < 8) { ssize_t n = read(c, (char *)&token + got, 8 - got); if (n <= 0) break; got += n; }
    int fd = -1;
    pthread_mutex_lock(&fport_lock);
    for (int i = 0; got == 8 && i < npend; i++)
      if (pend[i].token == token) { fd = pend[i].fd; pend[i] = pend[--npend]; break; }
    pthread_mutex_unlock(&fport_lock);
    if (fd >= 0) {
      /* Keep the descriptor and the connection open until the client confirms receipt:
         closing early lets 10.6's unix-socket GC discard an in-flight socket (e.g. the
         audio sync socket), which then shows up as EPIPE on the other end. */
      if (send_fd(c, fd) == 0) { char ack; read(c, &ack, 1); }
      close(fd);
    }
    close(c);
  }
  return NULL;
}

/* Parent pid of `pid`, or -1 (struct proc_bsdinfo: flags, status, xstatus, pid, ppid, ...). */
static int parent_of(pid_t pid) {
  uint32_t bi[64];
  if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, bi, sizeof bi) < 20) return -1;
  return (int)bi[4];
}
/* Remove /tmp/libsnow-fp-<uid>-<pid> sockets whose process is gone, and with `children`
   also those of our own child processes (the browser at exit: they are on their way out). */
static void sweep(int children) {
  char prefix[40];
  int pl = snprintf(prefix, sizeof prefix, "libsnow-fp-%u-", getuid());
  void *d = opendir("/tmp");
  if (!d) return;
  for (struct snow_dirent *e; (e = readdir(d));) {
    if (strncmp(e->name, prefix, pl)) continue;
    pid_t pid = 0; const char *q = e->name + pl;
    if (!*q) continue;
    for (; *q >= '0' && *q <= '9'; q++) pid = pid * 10 + (*q - '0');
    if (*q || pid <= 0 || pid == getpid()) continue;
    int gone = kill(pid, 0) != 0 && *__error() == ESRCH;
    if (gone || (children && parent_of(pid) == getpid())) {
      char path[104];
      snprintf(path, sizeof path, "/tmp/%s", e->name);
      unlink(path);
    }
  }
  closedir(d);
}
static void at_exit(void) {
  if (server_pid != getpid()) return;   /* a fork()ed copy doesn't own the socket */
  unlink(sock_path);
  sweep(1);
}

static void start_server(void) {   /* caller holds fport_lock */
  if (server_started) return;
  server_started = 1;
  mach_port_allocate(mach_task_self_, MACH_PORT_RIGHT_PORT_SET, &portset);
  snprintf(sock_path, sizeof sock_path, "/tmp/libsnow-fp-%u-%d", getuid(), getpid());
  sweep(0);
  unlink(sock_path);
  int ls = socket(AF_UNIX, SOCK_STREAM, 0);
  struct sockaddr_un a; memset(&a, 0, sizeof a);
  a.family = AF_UNIX; memcpy(a.path, sock_path, strlen(sock_path) + 1); a.len = sizeof a;
  if (ls >= 0 && bind(ls, &a, sizeof a) == 0 && listen(ls, 64) == 0) {
    chmod(sock_path, 0600);
    fcntl(ls, F_SETFD, 1);
    server_pid = getpid();
    atexit(at_exit);
    pthread_t t;
    pthread_create(&t, NULL, socket_server, (void *)(intptr_t)ls); pthread_detach(t);
  }
  pthread_t t;
  pthread_create(&t, NULL, mach_server, NULL); pthread_detach(t);
}

/* Called before a sandbox is applied: start the fileport server (bind its socket) while the
   process may still create files in /tmp. A sandboxed process that sends descriptors (the
   audio service sends its sync sockets to renderers) can't bind afterwards. */
void snow_fileport_prestart(void) {
  pthread_mutex_lock(&fport_lock);
  start_server();
  pthread_mutex_unlock(&fport_lock);
}

EXPORT int fileport_makeport(int fd, mach_port_t *port) {
  int copy = dupfd(fd);
  if (copy < 0) return -1;
  mach_port_t name = 0;
  if (mach_port_allocate(mach_task_self_, MACH_PORT_RIGHT_RECEIVE, &name) ||
      mach_port_insert_right(mach_task_self_, name, name, MACH_MSG_TYPE_MAKE_SEND)) {
    close(copy); *__error() = 12; return -1;
  }
  pthread_mutex_lock(&fport_lock);
  start_server();
  mach_port_move_member(mach_task_self_, name, portset);
  collect();
  if (nfports == capfports) {
    capfports = capfports ? capfports * 2 : 64;
    fports = realloc(fports, capfports * sizeof *fports);
  }
  fports[nfports++] = (struct fport){name, copy};
  pthread_mutex_unlock(&fport_lock);
  *port = name;
  return 0;
}

static int recv_fd(int sock) {
  char byte; struct iovec io = {&byte, 1};
  uint32_t cbuf[8] = {0};   /* cmsghdr {len, level, type} + up to 5 descriptors */
  struct msghdr m = {0, 0, &io, 1, cbuf, sizeof cbuf, 0};
  if (recvmsg(sock, &m, 0) <= 0) return -1;
  if (m.controllen < 16 || cbuf[0] < 16 || cbuf[0] > sizeof cbuf || cbuf[1] != SOL_SOCKET || cbuf[2] != SCM_RIGHTS)
    return -1;
  /* exactly one descriptor is expected: close any others */
  for (uint32_t k = 4; k < cbuf[0] / 4; k++) close((int)cbuf[k]);
  return (int)cbuf[3];
}

EXPORT int fileport_makefd(mach_port_t port) {
  int r = -1;
  pthread_mutex_lock(&fport_lock);
  for (size_t i = 0; i < nfports; i++)
    if (fports[i].name == port) { r = dupfd(fports[i].fd); break; }
  pthread_mutex_unlock(&fport_lock);
  if (r >= 0) return r;

  /* Port from another process: ask its owner. */
  mach_port_t reply = 0;
  if (mach_port_allocate(mach_task_self_, MACH_PORT_RIGHT_RECEIVE, &reply)) goto fail;
  struct { mach_msg_header_t h; struct reply body_space; } buf;
  memset(&buf, 0, sizeof buf);
  buf.h.bits = MACH_MSG_TYPE_COPY_SEND | (MACH_MSG_TYPE_MAKE_SEND_ONCE << 8);
  buf.h.size = sizeof(mach_msg_header_t); buf.h.remote = port; buf.h.local = reply; buf.h.id = SNOW_MSG_ID;
  /* This runs on the caller's thread: in the browser, the IO thread reading a child's Mojo
     channel. The port's owner answers from a dedicated thread, in well under a millisecond
     when it is a real fileport; a compromised child can hand over a port it holds itself and
     never answer, or answer and then stall the socket. So the waits are short, and shorter
     still for a while after one of them ran out: a burst of fake descriptors costs the IO
     thread tens of milliseconds each, not seconds. */
  int ms = wait_ms();
  kern_return_t kr = mach_msg(&buf.h, MACH_SEND_MSG | MACH_RCV_MSG | MACH_SEND_TIMEOUT | MACH_RCV_TIMEOUT,
                              sizeof(mach_msg_header_t), sizeof buf, reply, ms, 0);
  mach_port_mod_refs(mach_task_self_, reply, MACH_PORT_RIGHT_RECEIVE, -1);
  struct reply *rp = (struct reply *)&buf.h;
  if (kr == 0x10004003 /* MACH_RCV_TIMED_OUT */ || kr == 0x10000004 /* MACH_SEND_TIMED_OUT */) timed_out();
  if (kr != 0 || rp->h.id != SNOW_MSG_ID + 1 || !rp->ok) goto fail;
  char path[104];
  snprintf(path, sizeof path, "/tmp/libsnow-fp-%u-%d", getuid(), rp->pid);
  int s = socket(AF_UNIX, SOCK_STREAM, 0);
  if (s < 0) goto fail;
  struct sockaddr_un a; memset(&a, 0, sizeof a);
  a.family = AF_UNIX; memcpy(a.path, path, strlen(path) + 1); a.len = sizeof a;
  if (connect(s, &a, sizeof a) == 0 && same_user_peer_ms(s, ms) && write(s, &rp->token, 8) == 8) r = recv_fd(s);
  if (r >= 0) { char ack = 1; write(s, &ack, 1); }
  else if (*__error() == 35 /* EAGAIN: SO_RCVTIMEO ran out */) timed_out();
  close(s);
  if (r >= 0) { fcntl(r, F_SETFD, 1); return r; }
fail:
  { static const char msg[] = "libsnow: fileport_makefd failed\n"; write(2, msg, sizeof msg - 1); }
  *__error() = 9 /* EBADF */;
  return -1;
}
