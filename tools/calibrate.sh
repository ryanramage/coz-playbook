#!/usr/bin/env bash
# Check coz's prediction for a planted busy-loop against the measured truth.
#
# The benchmark must have a busy-loop, controlled by an environment variable,
# on its own line (see template/bench.c). This script:
#   1. profiles with coz, with that line as the fixed experiment line
#   2. measures the real throughput with the loop shrunk by 25/50/75/100%
#   3. prints coz's prediction next to the measurement for each step
#
# coz's "program speedup" is the reduction in time per progress point, so the
# measurement is reported the same way: 1 - before/after throughput.
#
#   calibrate.sh <spin_var> <full_spin> <file:line> <scope> <seconds> -- <bench> [args...]
#   calibrate.sh BENCH_CALIBRATE_SPIN 2000 $PWD/bench/lex.c:44 '%/bare-module-lexer/%' 120 -- ./lex corpus.txt {}
#
# A `{}` argument is replaced by the run length: <seconds> for the coz run and
# CAL_TRUTH_SECONDS (default 4) for each truth run. The benchmark's first
# printed number must be its throughput. Set COZ_PRELOAD / LD_PRELOAD as usual
# (e.g. the libuv shim) before calling; CAL_OUT names the output files.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
var=$1 full=$2 line=$3 scope=$4 seconds=$5
shift 5
[ "$1" = "--" ] && shift
out=${CAL_OUT:-calibration}

with() { local d=$1; shift; for a in "$@"; do [ "$a" = "{}" ] && printf '%s\0' "$d" || printf '%s\0' "$a"; done; }
mapfile -d '' profile_cmd < <(with "$seconds" "$@")
mapfile -d '' truth_cmd < <(with "${CAL_TRUTH_SECONDS:-4}" "$@")

echo "profiling ${seconds}s with $var=$full, fixed line $line"
env "$var=$full" coz run -s "$scope" --fixed-line "$line" -o "$out.coz" --- "${profile_cmd[@]}" > /dev/null
coz plot --json "$out.json" -i "$out.coz" --no-browser > /dev/null 2>&1

echo "measuring truth (3 alternating rounds per step)"
declare -A runs
for _ in 1 2 3; do
  for pct in 0 25 50 75 100; do
    n=$(( full * (100 - pct) / 100 ))
    runs[$pct]+=" $(env "$var=$n" "${truth_cmd[@]}" 2>/dev/null | awk 'NR==1 {print $1}')"
  done
done
median() { printf '%s\n' $@ | sort -g | sed -n 2p; }
base=$(median ${runs[0]})
truth=()
for pct in 25 50 75 100; do
  m=$(median ${runs[$pct]})
  truth+=("$pct=$(awk -v b="$base" -v m="$m" 'BEGIN {printf "%.1f", (1 - b / m) * 100}')")
done

python3 "$here/calcompare.py" "$out.json" "${line##*/}" "${truth[@]}"
