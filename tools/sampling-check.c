// Does a per-thread task-clock sampler, configured like coz's (1 ms period,
// user mode only), see a thread that runs in short bursts between sleeps?
//
//   cc -O2 -o sampling-check sampling-check.c -lpthread
//   ./sampling-check <burst_iterations> <pingpong 0|1> [exclude_kernel=1]
//   ./sampling-check 4000 1      # bursts of ~4 us between semaphore waits
//   ./sampling-check 400000 1    # long bursts, for comparison
//
// Compares the samples recorded with the thread's task-clock time. On Linux
// 7.3 bursts of a few microseconds got about 28% of the expected samples;
// long bursts got all of them.
#define _GNU_SOURCE
#include <linux/perf_event.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static sem_t a, b;
static volatile uint64_t sink;
static int stop;

static void *peer(void *arg) {
  while (!stop) { sem_wait(&b); sem_post(&a); }
  return NULL;
}

static double cpu(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec + t.tv_nsec / 1e9; }

int main(int argc, char **argv) {
  long burst = atol(argv[1]); int pp = atoi(argv[2]); int kern = argc > 3 ? atoi(argv[3]) : 1;
  struct perf_event_attr pe; memset(&pe, 0, sizeof pe);
  pe.type = PERF_TYPE_SOFTWARE; pe.size = sizeof pe; pe.config = PERF_COUNT_SW_TASK_CLOCK;
  pe.sample_period = 1000000; pe.sample_type = PERF_SAMPLE_IP; pe.exclude_idle = 1; pe.exclude_kernel = kern; pe.disabled = 1;
  int fd = syscall(SYS_perf_event_open, &pe, 0, -1, -1, 0);
  if (fd < 0) { perror("perf_event_open"); return 1; }
  size_t ps = sysconf(_SC_PAGESIZE), n = 1 + 1024;
  struct perf_event_mmap_page *m = mmap(NULL, n * ps, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  sem_init(&a, 0, 0); sem_init(&b, 0, 0);
  pthread_t t; pthread_create(&t, NULL, peer, NULL);
  ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);
  double c0 = cpu(); struct timespec w0, w1; clock_gettime(CLOCK_MONOTONIC, &w0);
  double spin_cpu = 0;
  for (;;) {
    double s0 = cpu();
    for (long i = 0; i < burst; i++) sink += i;
    spin_cpu += cpu() - s0;
    if (pp) { sem_post(&b); sem_wait(&a); }
    clock_gettime(CLOCK_MONOTONIC, &w1);
    if (w1.tv_sec - w0.tv_sec >= 3) break;
  }
  ioctl(fd, PERF_EVENT_IOC_DISABLE, 0);
  uint64_t count; read(fd, &count, sizeof count);
  // count PERF_RECORD_SAMPLE records
  uint64_t head = m->data_head; __sync_synchronize();
  char *data = (char *) m + ps; size_t size = (n - 1) * ps; uint64_t samples = 0, lost = 0;
  for (uint64_t off = m->data_tail; off < head;) {
    struct perf_event_header *h = (void *) (data + (off % size));
    if (h->type == PERF_RECORD_SAMPLE) samples++; else if (h->type == PERF_RECORD_LOST) lost++;
    off += h->size;
  }
  stop = 1; sem_post(&b);
  printf("burst=%ld pingpong=%d exclude_kernel=%d: thread cpu %.3fs (spin %.3fs), task-clock %.3fs -> expect ~%.0f samples, got %lu (lost recs %lu)\n",
    burst, pp, kern, cpu() - c0, spin_cpu, count / 1e9, count / 1e6, samples, lost);
  return 0;
}
