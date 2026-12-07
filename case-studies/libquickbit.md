# libquickbit: find the next set/unset bit

**Result:** +48.5% on a hypercore-like mix. Draft PR [holepunchto/libquickbit#7](https://github.com/holepunchto/libquickbit/pull/7); CI passes.

**Regime:** throughput, single-threaded, CPU-bound.

## Benchmark

`bench/segment.c` replays hypercore's use of quickbit over one 256 KiB segment bitfield:
- 85% find-missing + set
- 10% range fills
- 5% counts

There are also random-start and sequential-start (previous result + 1) mixes. It is built with `-DQUICKBIT_BENCH=ON`, and `BENCH_CALIBRATE_SPIN` plants the calibration loop.

## Calibration

coz's predictions were close to the measured gains: within about 15%, on the low side, at large planted speedups. So the profile was trusted.

## Finding

`quickbit_find_first()`/`find_last()` checked single bits until they reached a 128-bit boundary, which is up to 127 iterations from an arbitrary start. That loop took 24–37% of samples, depending on the mix.

## Fix

Scan the unaligned head and tail 64 bits at a time:
- an endian-safe load that never reads past `len`
- mask the range
- `ctz`/`clz`, with an MSVC `_BitScan*` fallback

A single-bit check up front keeps the "first bit matches" case as cheap as before.

| Mix | Change |
|---|---|
| Default | **+48.5%** |
| Random starts | **+64%** |
| Sequential starts | **+5%** |

Without the single-bit fast path, random starts were +88% but sequential starts were −6%. **Measure every caller pattern.**

## Verification

- **Differential test:** about 18.6M comparisons against a bit-by-bit reference, using exact-size heap buffers so ASan catches over-reads.
- **Existing tests:** run in Debug, because Release defines `NDEBUG` and their asserts don't run.
- **Sanitizers:** clean under ASan/UBSan.

## Lessons

- **coz pointed straight at the head loop,** but in single-threaded code a sampling profiler would likely have too.
- **simdle's software ctz is the next hotspot, at about 24%.** keet's x64 prebuilds aren't built with SSE4.1/BMI, so they use simdle's generic path. Benchmark with the prebuilds' flags.
