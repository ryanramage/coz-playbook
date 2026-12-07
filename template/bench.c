// Template for a coz-ready throughput benchmark. Copy it next to the module,
// replace the three TODOs, and keep the rest: each part exists because a
// profile or a calibration went wrong without it.
//
// Usage:
//   bench [seconds=10]   Run the workload repeatedly and print its throughput.
//                        The first number printed is the throughput, which
//                        tools/ab.sh and tools/calibrate.sh read.
//   bench --digest       Run the workload once and print a hash of its output,
//                        for checking that an optimisation changes no result.
//
// BENCH_CALIBRATE_SPIN (iterations) adds a busy-loop of known cost per unit
// of work, for checking coz's predictions against measured results.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// TODO: include the module under test.

#ifdef HAVE_COZ
#include <coz.h>
#else
#define COZ_PROGRESS_NAMED(name)
#endif

// Volatile, so the loop survives optimisation on any compiler. Keep the loop
// on its own line: that line is what `coz run --fixed-line` names.
static volatile uint64_t spin_sink;
static uint64_t calibrate_spin = 0;

static void
calibrate(void) {
  for (uint64_t i = 0; i < calibrate_spin; i++) spin_sink += i; // CALIBRATE_LINE
}

static double
now(void) {
  struct timespec ts;
  timespec_get(&ts, TIME_UTC); // C11 and Windows, unlike clock_gettime()
  return ts.tv_sec + ts.tv_nsec / 1e9;
}

static inline uint64_t
mix(uint64_t hash, uint64_t value) {
  hash ^= value;
  hash *= 0x100000001b3ULL; // FNV-1a
  return hash;
}

// One unit of work: the thing whose rate you want to improve. Load inputs up
// front (in main) so that a run measures the module, not I/O.
//
// TODO: call the module on a realistic input. Prefer real data (e.g. files
// from node_modules, a recorded trace) to synthetic data, and mixes that match
// how callers use it. Return a hash of everything it produced.
static uint64_t
work(uint64_t i) {
  (void) i;
  return 0;
}

int
main(int argc, char **argv) {
  bool digest_only = argc > 1 && strcmp(argv[1], "--digest") == 0;
  double seconds = argc > 1 && !digest_only ? atof(argv[1]) : 10;

  // TODO: load inputs here.
  uint64_t units = 1000; // Units of work per pass over the inputs

  if (digest_only) {
    uint64_t hash = 0xcbf29ce484222325ULL;
    for (uint64_t i = 0; i < units; i++) hash = mix(hash, work(i));
    printf("digest=%016llx\n", (unsigned long long) hash);
    return 0;
  }

  const char *spin = getenv("BENCH_CALIBRATE_SPIN");
  if (spin) calibrate_spin = strtoull(spin, NULL, 10);

  double start = now();
  double deadline = start + seconds;

  uint64_t done = 0;

  while (now() < deadline) {
    for (uint64_t i = 0; i < units; i++) {
      calibrate();

      work(i);

      done++;

      // One progress point per unit of work. If units differ a lot in size
      // (files of different lengths, say), count fixed amounts of input
      // instead, so that progress is proportional to work.
      COZ_PROGRESS_NAMED("unit");
    }
  }

  double elapsed = now() - start;

  printf("%.0f units/s over %.2fs\n", done / elapsed, elapsed);

  return 0;
}
