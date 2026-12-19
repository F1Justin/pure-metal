"""Compare six permutations of the same three waits on the same thread."""
import csv
import json
from pathlib import Path
from statistics import median
import sys

out = Path(sys.argv[1])
samples = {}
with (out / 'intervals.csv').open() as f:
    for row in csv.DictReader(f):
        trial, hz, wall, cpu, i, elapsed = (int(row[k]) for k in ('trial','hz','wall_ns','cpu_ns','index','interval_ns'))
        key = row['method'] + str(hz)
        arm = samples.setdefault(key, {})
        w, c, v = arm.setdefault(trial, (wall, cpu, []))
        assert (w,c) == (wall,cpu) and i == len(v) + 1 and elapsed > 0 and cpu > 0
        v.append(elapsed)

assert len(samples) == 9
def stats(arm):
    assert set(arm) == set(range(6))
    trials = []
    for t, (w,c,v) in arm.items():
        assert len(v) == 2 * hz and sum(v) == w
        values = sorted(v)
        trials.append(dict(trial=t,hz=len(v)*1e9/w,cpu_pct=100*c/w,
                           median_ms=median(v)/1e6,p99_ms=values[(len(v)*99-1)//100]/1e6,max_ms=max(v)/1e6))
    typical={k:round(median(r[k] for r in trials),4) for k in trials[0] if k!='trial'}
    print(key,typical)
    return dict(median=typical,trials=trials)

report={}
for key,arm in sorted(samples.items()):
    hz=int(key[1:])
    report[key]=stats(arm)
text=json.dumps(report,indent=2)+'\n'
if '--check' in sys.argv: assert text==(out/'summary.json').read_text()
else: (out/'summary.json').write_text(text)
