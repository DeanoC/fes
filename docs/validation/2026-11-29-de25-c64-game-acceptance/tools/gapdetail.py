#!/usr/bin/env python3
"""gapdetail.py WAV: list every flat stereo run of at least 1 ms with its length and the step into it (no rule)."""
import sys, wave, array
w = wave.open(sys.argv[1]); rate = w.getframerate(); ch = w.getnchannels(); n = w.getnframes()
a = array.array('h', w.readframes(n))
L = a[0::ch]; R = a[ch-1::ch]
run = 0; out = []
for i in range(1, n + 1):
    if i < n and L[i] == L[i-1] and R[i] == R[i-1]:
        run += 1; continue
    if run + 1 >= 48:
        b = i - run - 1
        if b >= 8:
            slope = max(sum(abs(x[k+1]-x[k]) for k in range(b-8, b)) / 8 for x in (L, R))
            entry = max(abs(x[b]-x[b-1]) for x in (L, R))
            if slope > 32 and entry > 8:
                out.append((b / rate, (run + 1) / rate * 1000, L[b], R[b], slope, entry))
    run = 0
for t, ms, l, r, s, e in out: print(f"{t:9.3f}s {ms:7.2f}ms held L={l} R={r} slope={s:.0f} entry={e}")
