#!/usr/bin/env python3
"""xplay.py RUN SECONDS: Xenon play loop: fire taps with left/right/up/down moves, via c.py-style command append."""
import json, random, subprocess, sys, time
run, secs = sys.argv[1], float(sys.argv[2]); rng = random.Random(1528); t0 = time.time()
moves = ['left', 'right', 'up', 'down', 'left', 'right']
while time.time() - t0 < secs:
    m = rng.choice(moves); cmds = []
    cmds.append(json.dumps({'op': 'jdown', 'b': m}))
    for _ in range(4): cmds.append(json.dumps({'op': 'joy', 'b': 'fire', 'hold': 0.08})); cmds.append(json.dumps({'op': 'sleep', 's': 0.12}))
    cmds.append(json.dumps({'op': 'jup', 'b': m}))
    subprocess.run(['/data/de25-st-t1/kit/c.py', run, *cmds], capture_output=True)
