// LD_PRELOAD shim that teaches coz about libuv's cross-thread wakeups.
//
// coz only credits virtual delays across thread handoffs it can see (pthread
// mutexes, condition variables, join, sigwait). libuv's event loop instead
// sleeps in epoll_pwait() and is woken by another thread write()ing 8 bytes to
// an eventfd (uv_async_send, used by uv_queue_work completions). Without this
// shim the loop thread pays every delay inserted while it slept, so virtual
// speedups of worker-thread code show up as real slowdowns of the loop thread
// and coz reports wrong-signed results.
//
// The shim maps that handoff onto coz's own blocking protocol:
//   - before an 8-byte write() (an eventfd signal), the waker catches up on
//     its delays (like coz's pthread_cond_signal wrapper);
//   - a blocking epoll_wait()/epoll_pwait() is a blocked period; if it
//     returns events, the delays inserted meanwhile are skipped (like coz's
//     pthread_cond_wait wrapper). A timeout pays them.
//
// Approximation: every epoll wakeup with events is treated as thread-caused,
// which is right for threadpool-driven loops but over-credits wakeups caused
// by external I/O (sockets).
//
// Build:  cc -O2 -shared -fPIC -o libcoz-libuv.so coz-libuv.c -ldl
// Use:    LD_PRELOAD=$PWD/libcoz-libuv.so coz run ... --- <program>

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <signal.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <sys/epoll.h>
#include <sys/types.h>
#include <unistd.h>

typedef void (*coz_pre_block_fn)(void);
typedef void (*coz_post_block_fn)(int skip_delays);
typedef void (*coz_add_delays_fn)(void);

static coz_pre_block_fn coz_pre_block;
static coz_post_block_fn coz_post_block;
static coz_add_delays_fn coz_add_delays;

static int (*real_epoll_wait)(int, struct epoll_event *, int, int);
static int (*real_epoll_pwait)(int, struct epoll_event *, int, int, const sigset_t *);
static ssize_t (*real_write)(int, const void *, size_t);

static volatile int initialized = 0;

// Diagnostics, printed at exit when COZ_LIBUV_DEBUG is set.
static atomic_ulong epoll_blocks, epoll_skips, eventfd_signals;

static void
report(void) {
  fprintf(stderr, "coz-libuv: %lu blocking epoll waits (%lu skipped delays), %lu eventfd signals, coz %s\n", (unsigned long) epoll_blocks, (unsigned long) epoll_skips, (unsigned long) eventfd_signals, coz_pre_block ? "found" : "NOT found");
}

// COZ_LIBUV_TIMERSLACK_NS (if set) lowers the kernel timer slack of the main
// thread, inherited by threads created afterwards. coz pays virtual delays
// with nanosleep(), and the default 50us slack inflates every short sleep.
__attribute__((constructor)) static void
setup(void) {
  const char *slack = getenv("COZ_LIBUV_TIMERSLACK_NS");
  if (slack) prctl(PR_SET_TIMERSLACK, strtoul(slack, NULL, 10), 0, 0, 0);

  if (getenv("COZ_LIBUV_DEBUG")) atexit(report);
}

static void
init(void) {
  if (initialized) return;

  real_epoll_wait = dlsym(RTLD_NEXT, "epoll_wait");
  real_epoll_pwait = dlsym(RTLD_NEXT, "epoll_pwait");
  real_write = dlsym(RTLD_NEXT, "write");

  // Exported by libcoz.so when running under `coz run`; NULL otherwise.
  coz_pre_block = (coz_pre_block_fn) dlsym(RTLD_DEFAULT, "_coz_pre_block");
  coz_post_block = (coz_post_block_fn) dlsym(RTLD_DEFAULT, "_coz_post_block");
  coz_add_delays = (coz_add_delays_fn) dlsym(RTLD_DEFAULT, "_coz_add_delays");

  initialized = 1;
}

int
epoll_wait(int epfd, struct epoll_event *events, int maxevents, int timeout) {
  init();

  int blocking = timeout != 0 && coz_pre_block && coz_post_block;

  if (blocking) coz_pre_block();

  int n = real_epoll_wait(epfd, events, maxevents, timeout);

  if (blocking) {
    coz_post_block(n > 0);
    epoll_blocks++;
    if (n > 0) epoll_skips++;
  }

  return n;
}

int
epoll_pwait(int epfd, struct epoll_event *events, int maxevents, int timeout, const sigset_t *sigmask) {
  init();

  int blocking = timeout != 0 && coz_pre_block && coz_post_block;

  if (blocking) coz_pre_block();

  int n = real_epoll_pwait(epfd, events, maxevents, timeout, sigmask);

  if (blocking) {
    coz_post_block(n > 0);
    epoll_blocks++;
    if (n > 0) epoll_skips++;
  }

  return n;
}

ssize_t
write(int fd, const void *buf, size_t count) {
  init();

  // eventfd signals are exactly 8 bytes (uv_async_send).
  if (count == 8 && coz_add_delays) {
    coz_add_delays();
    eventfd_signals++;
  }

  return real_write(fd, buf, count);
}
