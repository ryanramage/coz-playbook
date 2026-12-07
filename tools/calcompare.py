#!/usr/bin/env python3
# Compare coz's predicted speedup curve (from `coz plot --json`) for one line
# against measured ground truth. Usage:
#   calcompare.py <coz.json> <line-suffix> [speedup_pct=measured_pct ...]
import json
import sys

path, line_suffix, *truth_args = sys.argv[1:]
truth = {}
for t in truth_args:
    k, v = t.split('=')
    truth[float(k)] = float(v)

data = json.load(open(path))

for result in data['results']:
    if not result['line'].endswith(line_suffix):
        continue
    print(f"progress point: {result['progress_point']}  slope={result['slope']:.3f}  points={result['num_points']}")
    print(f"  {'line speedup':>12}  {'coz predicts':>12}  {'measured':>9}")
    for m in result['measurements']:
        s = round(m['line_speedup_pct'])
        measured = f"{truth[s]:8.1f}%" if s in truth else ''
        print(f"  {s:11d}%  {m['program_speedup_pct']:11.1f}%  {measured:>9}")
    print()
