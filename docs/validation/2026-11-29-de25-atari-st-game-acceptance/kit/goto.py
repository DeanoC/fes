#!/usr/bin/env python3
"""goto.py FROMX FROMY TOX TOY [click|none]: move the ST pointer (1 count = 1 low-res pixel, packets of <=6) and optionally left-click."""
import subprocess, sys, time
fx, fy, tx, ty = map(int, sys.argv[1:5]); act = sys.argv[5] if len(sys.argv) > 5 else 'none'
M = '/data/de25-st-t1/kit/m.py'
dx, dy = tx - fx, ty - fy
while dx or dy:
    sx = max(-6, min(6, dx)); sy = max(-6, min(6, dy))
    subprocess.run([M, str(sx), str(sy), '0', '1', '0.02']); dx -= sx; dy -= sy
time.sleep(0.3)
if act == 'click':
    subprocess.run([M, '0', '0', '1', '1', '0.12']); subprocess.run([M, '0', '0', '0'])
