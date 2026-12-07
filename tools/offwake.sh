#!/bin/bash
# Trace who wakes whom in a running program, with tools/offwaketime.py, and
# summarise it with tools/owsum.py. Needs root (BPF) and bcc's Python module.
#
# Usage:
#   sudo tools/offwake.sh <out> [seconds=5] -- <command> [args...]
#   sudo tools/offwake.sh <out> [seconds=5] -p <pid>
#
# With a command: starts it, waits 2 s for it to warm up, traces for
# <seconds>, then kills it. The command must run for longer than the trace
# plus a few seconds: bcc resolves user-space symbols through
# /proc/<pid>/maps, so the process must still be alive when the trace ends.
# Give the benchmark a long duration (e.g. 600) and let this script stop it.
#
# Writes <out>.folded (raw stacks; lines end "<blocked us> <blocks>") and
# <out>.err, and prints the summary. Tracing slows the program, so compare
# counts across builds rather than reading them as native rates.
#
# Build what you trace with frame pointers (-fno-omit-frame-pointer):
# stacks are walked through them.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)

usage() { sed -n '5,7p' "$0" >&2; exit 2; }

[ $# -ge 2 ] || usage
out=$1; shift
seconds=5
if [[ $1 =~ ^[0-9]+$ ]]; then seconds=$1; shift; fi

pid=
started=
case ${1:-} in
  --)
    shift; [ $# -ge 1 ] || usage
    "$@" > /dev/null &
    pid=$!; started=1
    sleep 2
    kill -0 "$pid" 2>/dev/null || { echo "$1 exited during warm-up" >&2; exit 1; }
    ;;
  -p)
    [ $# -eq 2 ] || usage
    pid=$2
    ;;
  *) usage ;;
esac

cleanup() {
  if [ -n "$started" ]; then kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; fi
  if [ -n "${SUDO_UID:-}" ]; then chown "$SUDO_UID:$SUDO_GID" "$out".* 2>/dev/null || true; fi
}
trap cleanup EXIT

t0=$SECONDS
# -U: user stacks only (kernel symbolisation spins under kptr_restrict=2).
# SIGINT on timeout, so a stuck run leaves a traceback in <out>.err.
timeout -s INT $((seconds + 60)) python3 -u "$here/offwaketime.py" -U -f -p "$pid" "$seconds" \
  > "$out.folded" 2> "$out.err" || true

if [ ! -s "$out.folded" ]; then
  echo "offwaketime failed after $((SECONDS - t0)) s:" >&2
  grep -vE '^\s+(\^|~)' "$out.err" | tail -8 >&2
  exit 1
fi

python3 "$here/owsum.py" "$out.folded" 8 "$seconds"
