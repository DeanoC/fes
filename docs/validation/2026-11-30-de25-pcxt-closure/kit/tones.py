#!/usr/bin/env python3
"""tones.py WAV [--start S] [--end S] [--json OUT]: speaker tone bins of a recording.

The same method runs on the kit's HDMI audio and on MAME's -wavwrite output,
so the two are compared like for like:

- the recording is mixed to mono and cut into 50 ms windows (no overlap);
- a window counts as sounding when its RMS is at least 10% of the
  recording's 99th-percentile window RMS (a relative gate, because the kit
  and MAME record at different levels);
- each sounding window gets two estimates: the FFT peak (Hann window,
  zero-padded to 2^17, parabolic interpolation) and the zero-crossing rate
  (sign changes / 2 / 50 ms);
- the FFT estimates are clustered: sorted, a new cluster starts where the
  next estimate is more than 50 cents above the cluster's first one;
- each cluster reports its window count and median FFT and zero-crossing
  frequencies.
"""
import argparse, json, math, subprocess, sys
import numpy as np


def load(path, start, end):
    cmd = ['ffmpeg', '-loglevel', 'error', '-i', path]
    if start: cmd += ['-ss', str(start)]
    if end: cmd += ['-to', str(end)]
    cmd += ['-ac', '1', '-ar', '48000', '-f', 's16le', '-']
    raw = subprocess.run(cmd, capture_output=True, check=True).stdout
    return np.frombuffer(raw, dtype='<i2').astype(np.float64), 48000


def windows(x, rate, ms=50):
    n = rate * ms // 1000
    k = len(x) // n
    return x[:k * n].reshape(k, n), n


def fft_peak(w, rate, pad=1 << 17):
    w = (w - w.mean()) * np.hanning(len(w))
    s = np.abs(np.fft.rfft(w, pad))
    s[:int(60 * pad / rate)] = 0  # ignore DC and hum below 60 Hz
    i = int(np.argmax(s))
    if 0 < i < len(s) - 1:
        a, b, c = np.log(s[i - 1] + 1e-12), np.log(s[i] + 1e-12), np.log(s[i + 1] + 1e-12)
        d = 0.5 * (a - c) / (a - 2 * b + c) if (a - 2 * b + c) != 0 else 0.0
    else:
        d = 0.0
    return (i + d) * rate / pad


def zero_cross(w, rate):
    w = w - w.mean()
    signs = np.signbit(w)
    return np.count_nonzero(signs[1:] != signs[:-1]) / 2 / (len(w) / rate)


def cents(a, b): return 1200 * math.log2(a / b)


def analyse(path, start=None, end=None):
    x, rate = load(path, start, end)
    W, n = windows(x, rate)
    rms = W.std(axis=1)  # AC RMS: the speaker can rest high, a DC level
    gate = 0.10 * np.percentile(rms, 99)
    idx = np.nonzero(rms >= gate)[0]
    est = sorted(e for e in ((fft_peak(W[i], rate), zero_cross(W[i], rate)) for i in idx) if e[0] > 0)  # a flat window has no peak
    clusters = []
    for f, z in est:
        if clusters and cents(f, clusters[-1][0][0]) <= 50: clusters[-1].append((f, z))
        else: clusters.append([(f, z)])
    out = [{'windows': len(c), 'fft_hz': round(float(np.median([f for f, _ in c])), 2),
            'zc_hz': round(float(np.median([z for _, z in c])), 2)} for c in clusters]
    out.sort(key=lambda c: -c['windows'])
    return {'file': path.rsplit('/', 1)[-1], 'seconds': round(len(x) / rate, 1), 'windows': len(W),
            'sounding': len(idx), 'sounding_fraction': round(len(idx) / max(1, len(W)), 3), 'clusters': out}


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('wav'); p.add_argument('--start', type=float); p.add_argument('--end', type=float)
    p.add_argument('--top', type=int, default=8); p.add_argument('--json')
    a = p.parse_args()
    r = analyse(a.wav, a.start, a.end)
    if a.json: json.dump(r, open(a.json, 'w'), indent=1)
    print(f"{r['file']}: {r['seconds']} s, {r['sounding']}/{r['windows']} windows sounding ({r['sounding_fraction']})")
    for c in r['clusters'][:a.top]: print(f"  {c['windows']:5d} windows  FFT {c['fft_hz']:9.2f} Hz  ZC {c['zc_hz']:9.2f} Hz")
