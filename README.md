# coz playbook

How to use the [coz](https://github.com/plasma-umass/coz) causal profiler on the native (C) parts of our Bare modules, and when not to. Distilled from profiling four modules that keet uses or will use; the [case studies](case-studies/) have the details.

## Is it worth it?

**Yes, in a narrow lane, and mostly for the workflow around it rather than for coz itself.**

Three attempts produced draft PRs with verified speedups:

| Module | Change | Result | Did coz find it? |
|---|---|---|---|
| [libquickbit](case-studies/libquickbit.md) | Scan unaligned bits 64 at a time | **+48.5%** on a hypercore-like mix | Yes, but a sampling profiler would likely have too |
| [bare-module-lexer](case-studies/bare-module-lexer.md) | Byte-class lookup table | **+12.8%** on 38.5 MB of real JS | Yes, but a sampling profiler would likely have too |
| [bare-kit queue](case-studies/bare-kit-queue.md) | Wake a blocked writer in batches | **+14–49%** when the reader is slower | No; native counters found it. `offwaketime`, tried afterwards, points straight at it |
| [librocksdb](case-studies/librocksdb.md) | (none) | coz's answers were wrong | No; abandoned |

What we learned:

- **Single-threaded, CPU-bound C (parsers, bitfield ops, encoders): coz works.** After calibration its predictions matched measured speedups closely (within 1.5 points on the lexer). But in single-threaded code coz's ranking is close to plain sample share, so it mostly confirms what `perf` would show.
- **Multi-threaded code: don't trust coz without calibration, and expect it to fail.**
  - It can't see libuv's thread hand-offs (we wrote a [shim](tools/coz-libuv.c)).
  - Its mutex wrappers doubled the cost per operation of lock-heavy code, so it was predicting a different program from the one we run.
  - It misses threads that run in microsecond bursts between sleeps, so it is blind in latency-bound regimes.
- **Multi-threaded code: map the wake-ups first, with [`tools/offwake.sh`](tools/offwake.sh).** It uses BPF to record every time a thread blocks: where it blocked, who woke it and how long it slept. It covers exactly where coz is blind (thread hand-offs, bursty threads, latency). On the bare-kit queue its top line was the bug. It needs root, and it shows where threads wait, not how much a fix would gain.
- **The wins came from the workflow:**
  - a realistic benchmark
  - calibration against a planted cost
  - an output digest or differential test
  - native counters
  - alternating A/B runs

  That is worth the team's time on any module, with or without coz.

**Recommendation:** use the workflow below on a module when you have a performance question. If the code has threads, start with step 3's wake-up map. Use coz in step 5 only for single-threaded CPU-bound code. Use it on anything else only if step 4's calibration passes. Time-box the coz part: the profiling runs take minutes, so if calibration fails, don't spend a day trying to make coz agree.

## Setup (once)

Build coz from source; distribution packages are old.

```sh
git clone https://github.com/plasma-umass/coz.git && cd coz
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$HOME/.local
cmake --build build -j && cmake --install build
```

Allow unprivileged perf events. coz fails with "Failed to open perf event" at the default level of 2:

```sh
echo 'kernel.perf_event_paranoid = 1' | sudo tee /etc/sysctl.d/99-coz.conf
sudo sysctl --system
```

**Which coz build:** these notes used coz `master` at `63f83f4` (November 2026).
- Since v0.2.5, master has paid virtual delays right after a mutex is acquired. [`patches/libcoz-no-delay-after-mutex-lock.patch`](patches/libcoz-no-delay-after-mutex-lock.patch) undoes that.
- It made little difference in our tests (29% vs 31% predicted on the bare-kit queue).
- To try it, build the patched library in a scratch directory and select it per run with `COZ_PRELOAD=/path/to/libcoz.so`. Don't replace the installed one.

**For multi-threaded code,** install bcc's Python bindings, used by [`tools/offwake.sh`](tools/offwake.sh). Running it needs root.

```sh
sudo pacman -S bcc python-bcc          # Arch / CachyOS
sudo apt install bpfcc-tools python3-bpfcc   # Debian / Ubuntu
```

bcc compiles its BPF program at run time, so it also needs your kernel's headers (`linux-cachyos-headers`, `linux-headers-$(uname -r)`, …). Use [our copy](tools/offwaketime.py) of `offwaketime`, not the packaged one. Stock bcc v0.37.0 fails on a kernel with `kernel.kptr_restrict = 2` (as on the machine we tested). Its fallback path also records the wrong thread's stack. See the header of [`tools/offwaketime.py`](tools/offwaketime.py) and [`patches/bcc-offwaketime.patch`](patches/bcc-offwaketime.patch).

**`coz suggest-points`** asks an LLM where to put progress points. It sends your source to the Anthropic API, so get an OK before running it on anything private. We didn't need it: with a benchmark, the progress point is obvious.

## The workflow

### 1. Pick the module and the regime

- The code must be native C that runs a lot in keet: a hot loop, a parser, a queue.
- Decide whether you're measuring **throughput** (units of work per second) or **latency** (time per request). The regime changes the benchmark and how far you can trust coz (see [limits](#where-coz-fails)).
- Prefer single-threaded, CPU-bound code for a first attempt.
- Check that keet actually ships the version you're profiling. keet-mobile ships bare-kit 2.5.4, but the queue we sped up only exists from 3.x.

### 2. Write a benchmark

Start from [`template/bench.c`](template/bench.c). It must:

- **Use realistic input.** Real files from `node_modules` for the lexer; a replay of hypercore's call pattern for quickbit. Synthetic inputs find synthetic problems.
- **Load inputs up front,** so a run measures the module and not I/O.
- **Print throughput as the first number,** so [`tools/ab.sh`](tools/ab.sh) and [`tools/calibrate.sh`](tools/calibrate.sh) can read it.
- **Have a `--digest` mode** that hashes all output, to prove an optimisation changes no result.
- **Have one `COZ_PROGRESS_NAMED` per unit of work,** behind `#ifdef HAVE_COZ`. If units vary in size, count fixed amounts of input (the lexer counts every 64 KiB).
- **Have a calibration busy-loop** on its own line, controlled by an environment variable.
- **Cover every caller mix.** quickbit's fix was +88% on random starts but −6% on sequential ones until we added a fast path. Measure all the mixes callers use.
- **Avoid timing-dependent consumers in multi-threaded benchmarks.** A blocked side must sleep, not spin, or it soaks up samples.
- **Take a duration argument** long enough to outlive a trace (step 3 kills it when done).

Build it outside the repository with debug info: `-DCMAKE_BUILD_TYPE=RelWithDebInfo`. A Release build has no debug info, and coz reports "Debug information was not found". Add `-fno-omit-frame-pointer` (the template does), to the module's sources and libuv too, or step 3's stacks come back as `[unknown]`. Use the same compiler flags as the prebuilds (no `-march=native`): simdle silently falls back to generic code without `-msse4.1`/`-mbmi`, and so do our x64 prebuilds.

### 3. If it has threads: map who wakes whom

Skip this step for single-threaded code. For anything with threads (queues, thread pools, libuv hand-offs) do it before coz. It takes a minute, and it covers coz's blind spots.

```sh
sudo tools/offwake.sh /tmp/slow 5 -- env BENCH_SPIN_CONSUMER=300 /tmp/bench-orig/bench_queue stream 600
```

Output (bare-kit, original queue, reader slower than writer):

```
total: 521408 blocks, 1.18 s blocked
   blocks    per s blocked s  mean us  blocked in  <-  woken by
   419094    83819      0.93      2.2  ?  <-  bare_queue_read>on_recv_uv
    52577    10515      0.11      2.2  ?  <-  uv__async_io>uv__io_poll>uv_run
    42917     8583      0.10      2.4  uv_run>uv__io_poll>uv__async_io  <-  ?
     5904     1181      0.01      2.3  bare_queue_write  <-  bare_queue_read>on_recv_uv
```

Each row is a hand-off: a thread blocked at one stack and woken from another.
- **Look at the top rows by count.** Here 80% of all blocks were the writer woken by the reader's `bare_queue_read`, about 84,000 times a second, sleeping 2.2 µs each time.
- **Read the mean sleep.** Tens of thousands of microsecond sleeps a second mean a thread is woken too early or too often. That was the bug: the reader woke the writer as soon as one slot freed up.
- **Compare builds.** After the fix the same row read 22,158 blocks with a 68 µs mean: 19× fewer wakes, 31× longer sleeps.
- **Read the latency path.** In request/response (pingpong) mode, the two top rows are the two halves of a round trip, with each thread's sleep time.

Limits:
- It shows where threads wait. It doesn't predict how much a change would gain; measure that with the A/B (step 8).
- A sleep includes both the scheduler's wake-up delay and the other thread's own work. bcc's `runqlat` or `perf sched timehist` separate the two.
- Tracing slows the program: pingpong lost about a third of its rate. Compare counts across builds rather than reading them as native rates.
- `?` means all frames were lost, usually inside libc (`sem_wait`, `pthread_mutex_lock`). The other side of the row is usually intact.
- Pass `-p <pid>` instead of a command to attach to a running process, such as an app. Either way the process must outlive the trace, because bcc resolves names through `/proc/<pid>/maps`. If the process has exited, the tool spins.

### 4. Calibrate coz

This step is what makes coz's output trustworthy or tells you it isn't. Plant a busy-loop of known cost, ask coz what removing it would do, then actually remove it and compare:

```sh
tools/calibrate.sh BENCH_CALIBRATE_SPIN 2000 $PWD/bench/lex.c:44 '%/bare-module-lexer/%' 120 \
  -- /tmp/lexer-bench/lex corpus.txt {}
```

Output (bare-module-lexer, a pass):

```
  line speedup  coz predicts   measured
           25%         12.7%      12.7%
           50%         25.5%      25.1%
           75%         35.7%      37.2%
          100%         49.5%      49.4%
```

How to read it:

- coz's "program speedup" is the **reduction in time per progress point**, not the throughput gain. Removing half the time is +100% throughput but a "50%" speedup. `calibrate.sh` converts the measurement for you; convert by hand if you compare elsewhere.
- **Size the spin** to 20–50% of the work. A spin that's 5% of a round trip is lost in noise.
- **Plant it in each thread that matters.** In a multi-threaded benchmark, calibrate each side separately, and both throughput and latency regimes.
- **Within a few points: trust the profile.**
- **Consistently low or high, but the right shape:** coz can rank lines, but its magnitudes aren't real. Find out why before using it: check `duration/delta` of the zero-speedup experiments against native time per unit. On the bare-kit queue coz's own overhead doubled it.
- **Flat near zero, or the wrong sign:** coz can't see this program. Stop using coz here, and use native counters and A/B runs.

### 5. Profile

```sh
coz run -s '%/libquickbit/src/%' -o profile.coz --- /tmp/quickbit-bench/segment 120
coz plot --json profile.json -i profile.coz --no-browser
tools/summarize.py profile.coz profile.json 6 /libquickbit/
```

- **Run for at least two minutes,** so there are a few hundred experiments.
- **Lines with fewer than six data points** have meaningless slopes.

**Choosing the scope (`-s`)** matters more than anything else here:

- **Include the module's source files.** Leave out the benchmark, except while calibrating, when the busy-loop line must be in scope.
- **Header-only or `static inline` code** is charged to the outermost in-scope call site. The lexer's first profile put 99% on the benchmark's call line. Scope to the header: `-s '%/lib/lex.h'`.
- **Time in libc** (malloc, free, memcpy, mutexes) is charged to the nearest in-scope caller. Frame-pointer unwinding often skips the immediate caller, so you see the call site one level up. Include the benchmark in scope when you need to tell such calls apart.
- **Patterns are `%`-globs over full paths.** To profile libuv, build it from source with debug info and use `%libuv-src/src/%`.
- **zsh doesn't split unquoted variables,** so `S="-s a -s b"; coz run $S` passes one argument and coz reports "Fixed line not found". Write the flags out.
- **libuv programs** need the shim (see [limits](#where-coz-fails)):

  ```sh
  cc -O2 -shared -fPIC -o /tmp/libcoz-libuv.so tools/coz-libuv.c -ldl
  COZ_LIBUV_DEBUG=1 LD_PRELOAD=/tmp/libcoz-libuv.so coz run ...
  ```

  `COZ_LIBUV_DEBUG` prints how many epoll waits and eventfd signals it handled; check that they're non-zero.

### 6. Confirm natively before changing anything

Treat a coz finding, or a suspicious row in step 3's wake-up map, as a hypothesis. Confirm it with a cheap native experiment:
- a counter (for example, how many writes returned `would_block`)
- a variant that skips the suspect call
- a parameter sweep (message size, input mix)

The bare-kit fix came from a refused-writes counter: 21.7% of writes were refused before the fix and 0.2% after.

Keep experiment variants out of the A/B. A `getenv()` left in a hot loop made the queue's consumer slow enough to produce a +14.5% "win" that vanished on a clean build.

### 7. Fix and verify

- **Output:** the `--digest` result is unchanged across the whole corpus.
- **Logic:** a differential test against the old implementation or a bit-by-bit reference. quickbit's `test/find-random.c` ran about 18.6M comparisons.
- **The module's own tests, in a Debug build.** Release builds define `NDEBUG`, so `assert()`-based tests silently check nothing.
- **Sanitizers:** `-fsanitize=address,undefined` for memory changes, `-fsanitize=thread` for anything concurrent.
- **If you change documented behaviour,** change the test that asserts it, and make sure the new assertions fail against the old code.

### 8. Measure with an alternating A/B

```sh
tools/ab.sh /tmp/before/bench /tmp/after/bench 7 stream 2
```

- Alternate the A and B runs, and use medians of at least 5–9 runs.
- Measure every regime and caller mix, not just the one you optimised. Report the ones that didn't move or got worse; the reviewer needs them.
- Benchmarks leave out the JS → native call cost, so say that application gains will be smaller.

### 9. Write the PR

- Open it as a draft, with a results table and a verification list.
- Say what wasn't tested: for example "the MSVC branch was not compiled locally", or "the full Bare build relies on CI".
- Credit what actually found the change. Don't credit coz for what a counter found.
- For a threading change, include the step 3 wake counts before and after: they show the mechanism, while the A/B shows the gain.
- Add the benchmark in a separate commit. Make it opt-in, so it doesn't run in CI, and portable C, because CI builds on MSVC.

## Where coz fails

| Situation | Symptom | What to do |
|---|---|---|
| libuv event loop woken by another thread (`uv_async_send`, `uv_queue_work` completions) | Wrong-signed or flat results | [`tools/coz-libuv.c`](tools/coz-libuv.c) maps epoll waits and eventfd writes onto coz's blocking protocol. It assumes every wake-up came from a thread, so it over-credits network I/O. See the hand-offs directly with [`tools/offwake.sh`](tools/offwake.sh) (step 3). |
| Lock-heavy code (a mutex per message) | Calibration predicts low: coz's lock wrappers roughly double the cost per operation, so coz profiles a slower program | Use coz only to rank lines; confirm natively. `offwake.sh` shows the lock's wake-ups if threads block on it |
| Threads that run in short bursts between sleeps (request/response, ping-pong) | Planted spins get near-zero predictions | A per-thread `task-clock` sampler loses samples on bursty threads. [`tools/sampling-check.c`](tools/sampling-check.c) shows about 72% loss without coz; coz lost about 98%, and the rest is unexplained. Don't use coz for these regimes; map the round trip with [`tools/offwake.sh`](tools/offwake.sh) (step 3). |
| Several worker threads sharing locks (librocksdb) | Calibration failed even with the shim | Unresolved. The libcoz mutex patch didn't fix the analogous bare-kit case. |
| Header-only / inlined code | Everything lands on the caller's line | Scope to the header |
| No debug info | "Debug information was not found" | Build with RelWithDebInfo |

## Tools

| Path | What it does |
|---|---|
| [`tools/calibrate.sh`](tools/calibrate.sh) | Runs a coz experiment on the planted line, measures the real effect of shrinking it, and prints them side by side |
| [`tools/calcompare.py`](tools/calcompare.py) | Compares one line's prediction curve with measured values (used by `calibrate.sh`) |
| [`tools/summarize.py`](tools/summarize.py) | Lists a profile's top sampled lines and the lines with causal data |
| [`tools/ab.sh`](tools/ab.sh) | Runs an alternating A/B of two builds, with medians |
| [`tools/coz-libuv.c`](tools/coz-libuv.c) | LD_PRELOAD shim for libuv's cross-thread wake-ups |
| [`tools/sampling-check.c`](tools/sampling-check.c) | Checks whether coz's sampler sees a thread that runs in bursts |
| [`tools/offwake.sh`](tools/offwake.sh) | Traces who wakes whom in a program (root, BPF), then summarises it: step 3 |
| [`tools/offwaketime.py`](tools/offwaketime.py) | bcc's `offwaketime`, fixed for our kernels and extended with block counts (used by `offwake.sh`) |
| [`tools/owsum.py`](tools/owsum.py) | Summarises `offwaketime` folded output by hand-off: blocks, rate, mean sleep |
| [`patches/`](patches/) | The libcoz patch that stops delays being paid while a mutex is held, and our changes to bcc's `offwaketime` |
| [`template/`](template/) | Benchmark skeleton and CMake setup |

## Other toolchain notes

- Some modules (librocksdb's headers) don't build with GCC 16 (designated-initialiser ordering errors); use clang.
- Use `timespec_get()`, not `clock_gettime()`, in benchmarks. It is strict C11 and also builds on Windows.
- Keep coz's output files (`.coz`, `.json`) with the PR's notes. Re-running `summarize.py` on them is free; re-profiling isn't.
