#!/usr/bin/env bash
# Alternating A/B of two builds of a benchmark. Runs A then B, `reps` times,
# and reports medians of the first number each run prints (e.g. "2.2M msg/s").
# Alternating, rather than all A then all B, cancels thermal and background
# drift. Environment variables pass through to both binaries.
#
#   ab.sh <binA> <binB> <reps> [args...]
#   BENCH_SIZE=4096 ab.sh ./bench.before ./bench.after 7 stream 2
set -euo pipefail
A=$1 B=$2 reps=$3
shift 3

a=() b=()
for _ in $(seq "$reps"); do
  a+=("$("$A" "$@" 2>/dev/null | awk 'NR==1 {print $1}')")
  b+=("$("$B" "$@" 2>/dev/null | awk 'NR==1 {print $1}')")
done

median() { printf '%s\n' "$@" | sort -g | awk '{v[NR]=$1} END {print (NR % 2) ? v[(NR+1)/2] : (v[NR/2] + v[NR/2+1]) / 2}'; }
ma=$(median "${a[@]}")
mb=$(median "${b[@]}")

echo "A median $ma   runs: ${a[*]}"
echo "B median $mb   runs: ${b[*]}"
awk -v a="$ma" -v b="$mb" 'BEGIN {printf "B vs A: %+.1f%%\n", (b / a - 1) * 100}'
