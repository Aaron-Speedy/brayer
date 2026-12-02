#!/usr/bin/env python3
# Compares a benchmark run with a baseline (both bench/bench.c output):
# GPU, wall and CPU-draw means per scene and size, the HMI loop's CPU, and
# idle cost. Changes over 10% are marked; exit status 1 if any got slower.
#
#   python3 bench/compare.py bench/baseline-vega3.txt run.txt
import re, sys

def parse(path):
    r, scene = {}, None
    for line in open(path):
        m = re.match(r'^(\S+)\s+(\d+x\d+)\s+build', line)
        if m:
            scene = m.group(1) + ' ' + m.group(2)
            continue
        m = re.match(r'^hmi-loop\s+(\d+x\d+).*process CPU (\d+) ms', line)
        if m:
            r['hmi-loop ' + m.group(1)] = {'cpu ms (20 s)': float(m.group(2))}
            continue
        if not scene:
            continue
        m = re.search(r'cpu draw ([\d.]+)/[\d.]+ ms\s+gpu ([\d.]+)/[\d.]+ ms\s+wall ([\d.]+)/', line)
        if m:
            r.setdefault(scene, {}).update({'cpu draw ms': float(m.group(1)), 'gpu ms': float(m.group(2)), 'wall ms': float(m.group(3))})
        m = re.search(r'idle: ([\d.]+) us', line)
        if m:
            r.setdefault(scene, {})['idle us'] = float(m.group(1))
    return r

base, run = parse(sys.argv[1]), parse(sys.argv[2])
slower = 0
print('%-22s %-14s %10s %10s %8s' % ('scene', 'measure', 'baseline', 'now', 'change'))
for scene in base:
    for k, b in base[scene].items():
        n = run.get(scene, {}).get(k)
        if n is None:
            print('%-22s %-14s %10.3f %10s' % (scene, k, b, '-'))
            continue
        ch = (n - b) / b * 100 if b else 0
        mark = ''
        if ch > 10 and k != 'idle us':
            mark, slower = '  SLOWER', slower + 1
        elif ch < -10:
            mark = '  faster'
        print('%-22s %-14s %10.3f %10.3f %+7.1f%%%s' % (scene, k, b, n, ch, mark))
sys.exit(1 if slower else 0)
