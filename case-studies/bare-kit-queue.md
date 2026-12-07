# bare-kit: host ↔ worklet message queue (`src/queue.c`)

**Result:** throughput +14% to +49% when the reader is slower than the writer; no change elsewhere. Draft PR [holepunchto/bare-kit#156](https://github.com/holepunchto/bare-kit/pull/156); CI passes on all 15 checks.

**Regime:** multi-threaded. One host thread and one libuv thread share a mutex-guarded ring, and a `uv_async` wakes the libuv side. Two benchmark modes:
- **stream** (throughput)
- **pingpong** (round-trip latency)

**Shipping status:** this queue only exists from bare-kit 3.x. keet-mobile currently ships bare-kit 2.5.4, through react-native-bare-kit 0.15.6.

## Calibration

Planted spins of known cost, on each side, in each mode:

| Mode / spin side | coz predicted at 100% | Measured |
|---|---|---|
| stream / producer | ~29–31% | 49% |
| stream / consumer | ~27–30% | 44% |
| pingpong / producer | ~0% | 38% |
| pingpong / consumer | ~0–4% | 38% |

- **Stream:** the cost of a message under coz (`duration/delta` of zero-speedup experiments) was about 1,690 ns, against 861 ns natively. coz's wrappers around every mutex lock/unlock doubled the cost of each message. Relative to the slowed program, coz's prediction was roughly right. So it can rank lines here, but its magnitudes don't describe the real program.
- **Pingpong:** coz recorded about 4 samples per experiment on a line that should have had over 100. Its `task-clock` sampler under-samples threads that run in microsecond bursts between sleeps; `tools/sampling-check.c` shows about 72% loss even without coz. coz lost about 98%, and the rest is unexplained. **coz is blind here.**
- **libcoz mutex patch** (no delays right after acquiring a lock): moved stream predictions from about 29% to 31%. Not the main problem.

## Finding

The real profile was consumer-bound. coz charged its costs to the consumer's `free()` and `bare_queue_read()` call sites, and, under coz, gave the producer's `bare_queue_write()` call causal weight too. Given the lock-wrapper overhead that was only a hint.

Native experiments pinned it down:
- **Skipping the consumer's `free()`:** +76% throughput. The cross-thread free is part of the read API's ownership contract, so it's out of scope.
- **A refused-writes counter:** with a slower reader, 21.7% of writes returned `would_block`.

The reader woke the writer as soon as **one** slot freed up. The writer wrote one message and blocked again, so the reader paid a wakeup of the writer for every message.

## Fix

Remember that a write was refused, and wake the writer once the ring is down to three-quarters full. Waking at half full instead regressed the balanced 4 KiB case by 2.6%.

## Verification

- **Queue tests:** pass with asserts on, and the new assertions fail against the old code.
- **ThreadSanitizer:** clean on the tests and the benchmark.
- **CI:** runs the `worklet-ipc*` tests, which exercise the real readers.
- **A/B:** all regimes measured, including the ones that didn't move.

## Lessons

- **Don't believe a multi-threaded coz profile without per-thread, per-regime calibration.**
- **Check coz's observer effect** by comparing `duration/delta` with native time per unit.
- **Native counters beat the profiler for coordination problems.**
- **Keep experiment variants out of the A/B.** A `getenv()` in the consumer's hot loop made a +14.5% artifact.
