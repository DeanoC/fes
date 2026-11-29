#!/usr/bin/env python3
"""moving.py WAV: 1 s windows whose RMS about the window's own mean is above -50 dBFS (sound that moves), and the
number of distinct parked levels: windows that are exactly constant at a non-zero value, grouped by value."""
import sys, wave, array, math
w = wave.open(sys.argv[1]); rate = w.getframerate(); ch = w.getnchannels(); n = w.getnframes()
a = array.array('h', w.readframes(n)); L = a[0::ch]
mov = tot = parked = 0; levels = set()
for i in range(0, n - rate + 1, rate):
    s = L[i:i+rate]; m = sum(s) / rate; tot += 1
    r = math.sqrt(sum((x - m) ** 2 for x in s) / rate) / 32768
    if r > 0 and 20 * math.log10(r) > -50: mov += 1
    if min(s) == max(s) and s[0] != 0: parked += 1; levels.add(s[0])
print(f"{sys.argv[1].split('/')[-1]}: moving {mov}/{tot} s; parked at a non-zero constant {parked} s over {len(levels)} levels")
