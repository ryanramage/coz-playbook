#!/usr/bin/env python3
# Summarize a coz profile: top sampled lines and lines with enough causal data.
#
#   coz plot --json profile.json -i profile.coz --no-browser
#   summarize.py profile.coz profile.json [min_points=6] [strip_prefix ...]
#
# profile.coz is the raw output of `coz run -o`; profile.json the export of it.
# Sample share is what a conventional profiler would show; the causal list is
# what coz adds: how much the program speeds up per unit of line speedup.
import collections
import json
import sys

raw, exported, *rest = sys.argv[1:]
min_points = int(rest[0]) if rest else 6
prefixes = rest[1:]


def short(path):
    for p in prefixes:
        if p in path:
            return path.split(p, 1)[1]
    return path


records = [json.loads(line) for line in open(raw) if line.strip()]
samples = collections.Counter()
for r in records:
    if r['type'] == 'samples':
        samples[r['location']] += r['count']
total = sum(samples.values()) or 1

print(f"experiments: {sum(1 for r in records if r['type'] == 'experiment')}")
print('\nTop sampled lines:')
for loc, n in samples.most_common(20):
    print(f"  {100 * n / total:5.1f}%  {short(loc)}")

print(f'\nCausal (>= {min_points} points), by max predicted program speedup:')
results = json.load(open(exported))['results']
results = [r for r in results if r['num_points'] >= min_points]
results.sort(key=lambda r: -max(m['program_speedup_pct'] for m in r['measurements']))
for r in results:
    peak = max(m['program_speedup_pct'] for m in r['measurements'])
    print(f"  slope={r['slope']:6.3f}  max={peak:5.1f}%  n={r['num_points']:2d}  {short(r['line'])}  [{r['progress_point']}]")
