/* libsnow: mach_msg() for Chromium's Mojo channels on Mac OS X 10.6.
 *
 * Mojo's ChannelMac sends a message that doesn't fit its 4 KB send buffer as out-of-line
 * memory: the descriptor points at the message's own heap buffer, copy = MACH_MSG_VIRTUAL_COPY,
 * deallocate = false, and the message is freed as soon as mach_msg returns. Virtual copy is
 * copy-on-write, so the receiver should still see the bytes as they were at send time. On 10.6
 * it sometimes doesn't: the receiver sees what the sender wrote into that heap block later (the
 * next Mojo message), so the channel header no longer parses, Channel::TryDispatchMessage fails,
 * the channel is closed as "received malformed data", and a child process whose browser
 * channel breaks exits at once with code 0 and no log line. That is how the GPU process
 * "restarted silently" under load (see docs/HOW-IT-WORKS.md, "Mojo out-of-line messages").
 *
 * The fix: before such a send, copy the out-of-line data into fresh pages of our own and hand
 * them to the kernel with deallocate = true. Nothing in this process can write to those pages
 * after the send, so there is nothing for copy-on-write to get wrong. The caller's message
 * buffer is restored afterwards, so the caller sees no difference.
 *
 * Only plain sends (MACH_SEND_MSG without MACH_RCV_MSG) of complex messages are touched, and only
 * MACH_MSG_OOL_DESCRIPTORs of at least 4 KB (smaller ones the kernel copies physically anyway).
 */
#include "snow.h"

typedef unsigned int mach_port_t;
typedef int kern_return_t;
typedef unsigned long vm_address_t;
extern mach_port_t mach_task_self_;
kern_return_t vm_allocate(mach_port_t, vm_address_t *, size_t, int);
kern_return_t vm_deallocate(mach_port_t, vm_address_t, size_t);
typedef struct { unsigned int bits, size; mach_port_t remote, local; unsigned int reserved; int id; } mach_msg_header_t;
typedef kern_return_t (*mach_msg_fn)(mach_msg_header_t *, int, unsigned int, unsigned int, mach_port_t, unsigned int,
                                     mach_port_t);

#define MACH_SEND_MSG 1
#define MACH_RCV_MSG 2
#define MACH_MSGH_BITS_COMPLEX 0x80000000u
#define VM_FLAGS_ANYWHERE 1
#define PAGE 4096UL
#define MACH_SEND_INVALID_DATA 0x10000002
#define MACH_SEND_INVALID_DEST 0x10000003
#define MACH_SEND_TIMED_OUT 0x10000004
#define MACH_SEND_INTERRUPTED 0x10000007
#define MACH_SEND_MSG_TOO_SMALL 0x10000008
#define MACH_SEND_INVALID_REPLY 0x10000009
#define MACH_SEND_INVALID_NOTIFY 0x1000000c
#define MACH_SEND_NO_BUFFER 0x1000000d
#define MACH_SEND_TOO_LARGE 0x1000000e
#define MACH_SEND_INVALID_HEADER 0x10000010

/* 64-bit descriptor layouts (as the sender writes them) */
typedef struct { mach_port_t name; unsigned int pad1; uint16_t pad2; uint8_t disposition, type; } port_desc_t; /* 12 */
typedef struct { uint64_t address; uint8_t deallocate, copy, pad1, type; unsigned int size; } ool_desc_t;     /* 16 */
#define DESC_PORT 0
#define DESC_OOL 1
#define DESC_OOL_PORTS 2
#define DESC_OOL_VOLATILE 3
#define MACH_MSG_VIRTUAL_COPY 1
#define MAX_FIXED 8

static size_t page_span(uint64_t a, size_t n) { return ((a + n + PAGE - 1) & ~(PAGE - 1)) - (a & ~(PAGE - 1)); }

EXPORT kern_return_t mach_msg(mach_msg_header_t *msg, int option, unsigned int send_size, unsigned int rcv_size,
                              mach_port_t rcv_name, unsigned int timeout, mach_port_t notify) {
  static mach_msg_fn real;
  if (!real) real = (mach_msg_fn)dlsym(dlopen("/usr/lib/libSystem.B.dylib", RTLD_LAZY | RTLD_NOLOAD), "mach_msg");
  if ((option & (MACH_SEND_MSG | MACH_RCV_MSG)) != MACH_SEND_MSG || !(msg->bits & MACH_MSGH_BITS_COMPLEX) ||
      send_size < sizeof *msg + 4)
    return real(msg, option, send_size, rcv_size, rcv_name, timeout, notify);

  /* find large virtual-copy OOL descriptors the kernel would share copy-on-write */
  uint8_t *p = (uint8_t *)(msg + 1), *end = (uint8_t *)msg + send_size;
  unsigned int count = *(unsigned int *)p; p += 4;
  ool_desc_t *fixed[MAX_FIXED]; uint64_t orig[MAX_FIXED]; int nfixed = 0;
  for (unsigned int i = 0; i < count; i++) {
    if (p + 12 > end) break;
    uint8_t type = p[11];
    if (type == DESC_PORT) { p += 12; continue; }
    if (p + 16 > end) break;
    ool_desc_t *d = (ool_desc_t *)p;
    p += 16;
    if ((type != DESC_OOL && type != DESC_OOL_VOLATILE) || d->copy != MACH_MSG_VIRTUAL_COPY || d->deallocate ||
        d->size < PAGE || !d->address || nfixed == MAX_FIXED)
      continue;
    vm_address_t a = 0;
    if (vm_allocate(mach_task_self_, &a, page_span(0, d->size), VM_FLAGS_ANYWHERE) != 0) continue;
    memcpy((void *)a, (const void *)(uintptr_t)d->address, d->size);
    fixed[nfixed] = d; orig[nfixed++] = d->address;
    d->address = a; d->deallocate = 1;
  }
  if (!nfixed) return real(msg, option, send_size, rcv_size, rcv_name, timeout, notify);

  kern_return_t kr = real(msg, option, send_size, rcv_size, rcv_name, timeout, notify);
  for (int i = 0; i < nfixed; i++) {
    ool_desc_t *d = fixed[i];
    if (kr == MACH_SEND_TIMED_OUT || kr == MACH_SEND_INTERRUPTED) {
      /* not queued: the kernel took our pages and pseudo-received the data back into new
         memory, whose address is now in the descriptor. The caller resends from its own
         buffer, so that copy is not needed. */
      if (d->address) vm_deallocate(mach_task_self_, d->address & ~(PAGE - 1), page_span(d->address, d->size));
    } else if (kr == MACH_SEND_INVALID_DEST || kr == MACH_SEND_INVALID_HEADER || kr == MACH_SEND_INVALID_REPLY ||
               kr == MACH_SEND_INVALID_NOTIFY || kr == MACH_SEND_MSG_TOO_SMALL || kr == MACH_SEND_NO_BUFFER ||
               kr == MACH_SEND_TOO_LARGE) {
      /* refused before the body was copied in: our pages are still ours */
      vm_deallocate(mach_task_self_, d->address, page_span(0, d->size));
    }
    /* sent, or a body error (MACH_SEND_INVALID_DATA and the like can come part-way through the
       body, after the kernel has already deallocated some of our pages: freeing them again
       could unmap memory reused since, so a rare error leaks a copy instead) */
    d->address = orig[i]; d->deallocate = 0;
  }
  return kr;
}
