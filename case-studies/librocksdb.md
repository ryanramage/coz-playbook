# librocksdb: concurrent reads (abandoned)

**Result:** no PR. coz's output couldn't be trusted, and fixing that wasn't converging.

**Regime:** latency/throughput of batched reads, with several batches in flight. Work runs on libuv's thread pool, and completions come back to the event loop through `uv_async_send`.

## What happened

- **Benchmark:** `test/bench/read-concurrent.c` populates a database, then keeps N read batches in flight and reports a latency histogram.
- **First calibration:** a spin planted inside the worker-thread read path gave wrong-signed predictions. coz doesn't see libuv's hand-off. The loop thread sleeps in `epoll_wait` and is woken by an 8-byte `write()` to an eventfd, so the loop thread paid every delay inserted while it slept.
- **The fix for that, [`tools/coz-libuv.c`](../tools/coz-libuv.c):** it maps those calls onto coz's blocking protocol. With **one** worker thread, calibration then passed.
- **Several workers:** calibration still failed.
  - We first blamed coz master paying delays right after a mutex is acquired, but that is untested here.
  - The same patch made almost no difference on the bare-kit queue.
  - The doubled cost of lock-heavy code under coz, seen on bare-kit, is another candidate, also untested here.

## Lessons

- **Start with simpler modules.** A large C++ dependency, a thread pool and a database's own background threads made every coz result hard to interpret.
- **libuv programs need the shim before coz is meaningful at all.**
- **Remove temporary calibration hooks before any PR.** A spin was added inside `src/rocksdb.cc` (`rocksdb__calibrate`), behind a `ROCKSDB_COZ_CALIBRATE` CMake option. Both are still uncommitted on the local `coz-profiling` branch.
