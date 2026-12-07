#!/usr/bin/env python3
# Summarise tools/offwaketime.py folded output: which hand-offs happen, how
# often, and how long the woken thread slept.
#
# Usage: owsum.py <file.folded> [top=8] [trace_seconds]
#
# Each output row is one (blocked stack, waker stack) pair, sorted by number
# of blocks. Stacks are cut to their three innermost named frames, without
# main and libuv's loop frames; "?" means every frame was lost, typically
# inside libc (sem_wait, pthread_mutex_lock) on a build without frame pointers.
# Rows whose waker is not the traced program show the waker's name.
#
# Input lines: target;stack...;--;stack...;waker <blocked us> <blocks>

import collections
import sys

if len(sys.argv) < 2:
    sys.exit(__doc__ or "usage: owsum.py <file.folded> [top] [trace_seconds]")

top = int(sys.argv[2]) if len(sys.argv) > 2 else 8
seconds = float(sys.argv[3]) if len(sys.argv) > 3 else None

LOOP = {"main", "uv_run", "uv__io_poll", "uv__async_io"}


def short(frames):
    named = [f for f in frames if f != "[unknown]"]
    inner = [f for f in named if f not in LOOP] or named
    return ">".join(inner[-3:]) or "?"


rows = collections.defaultdict(lambda: [0, 0])
total_us = total_n = 0
program = None

for line in open(sys.argv[1]):
    line = line.rstrip("\n")
    if not line:
        continue
    stack, us, n = line.rsplit(" ", 2)
    us, n = int(us), int(n)
    frames = stack.split(";")
    split = frames.index("--")
    program = program or frames[0]
    key = (short(frames[1:split]), short(frames[split + 1:-1]), frames[-1])
    rows[key][0] += us
    rows[key][1] += n
    total_us += us
    total_n += n

print(f"total: {total_n} blocks, {total_us / 1e6:.2f} s blocked")
rate = f"{'per s':>8} " if seconds else ""
print(f"{'blocks':>9} {rate}{'blocked s':>9} {'mean us':>8}  blocked in  <-  woken by")
for (blocked, waker, waker_comm), (us, n) in sorted(rows.items(), key=lambda kv: -kv[1][1])[:top]:
    per_s = f"{n / seconds:8.0f} " if seconds else ""
    other = "" if waker_comm == program else f"  [{waker_comm}]"
    print(f"{n:9d} {per_s}{us / 1e6:9.2f} {us / n:8.1f}  {blocked}  <-  {waker}{other}")
