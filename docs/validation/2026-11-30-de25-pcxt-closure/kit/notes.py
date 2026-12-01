#!/usr/bin/env python3
"""notes.py WAV --start S --end S [--json OUT]: the note sequence of a tune.

Runs the same way on the kit's HDMI audio and MAME's -wavwrite output:

- mono, 48 kHz, 10 ms frames; a frame sounds when its AC RMS (over a 20 ms
  window) is at least 10% of the segment's 99th-percentile frame RMS;
- each sounding frame's pitch is the FFT peak of a 40 ms Hann window,
  zero-padded to 2^16, with parabolic interpolation;
- a note is a run of sounding frames whose pitch stays within 50 cents of
  the run's first frame; a silent frame or a pitch step ends it;
- each note reports its onset (s from the segment start), duration, the
  median FFT pitch of its frames (hz), and its period pitch (period_hz): the
  sample rate over the median time between consecutive rising zero
  crossings inside the note (crossings interpolated between samples; the
  median ignores the cycles at the note's edges). The speaker is a square wave, so the period pitch
  resolves a 70 ms note to well under a cent, where a 40 ms FFT window does
  not. Notes shorter than 40 ms are dropped.
"""
import argparse, json, math
import numpy as np
from tones import load


def pitch(seg, rate, pad=1 << 16):
    w = (seg - seg.mean()) * np.hanning(len(seg))
    s = np.abs(np.fft.rfft(w, pad)); s[:int(60 * pad / rate)] = 0
    i = int(np.argmax(s))
    if 0 < i < len(s) - 1:
        a, b, c = (np.log(s[j] + 1e-12) for j in (i - 1, i, i + 1))
        d = 0.5 * (a - c) / (a - 2 * b + c) if (a - 2 * b + c) != 0 else 0.0
    else:
        d = 0.0
    return (i + d) * rate / pad


def period_hz(seg, rate):
    seg = seg - seg.mean()
    i = np.nonzero((seg[:-1] < 0) & (seg[1:] >= 0))[0]
    if len(i) < 3: return None
    t = i + seg[i] / (seg[i] - seg[i + 1])  # linear interpolation of each rising crossing
    return rate / float(np.median(np.diff(t)))


def notes(path, start, end):
    x, rate = load(path, start, end)
    hop, half = rate // 100, rate // 50
    centres = range(half, len(x) - half, hop)
    rms = np.array([x[c - rate // 100:c + rate // 100].std() for c in centres])
    gate = 0.10 * np.percentile(rms, 99)
    out, cur = [], None
    for k, c in enumerate(centres):
        if rms[k] < gate:
            f = None
        else:
            f = pitch(x[c - half:c + half], rate)
        if f and cur and abs(1200 * math.log2(f / cur['f0'])) <= 50:
            cur['p'].append(f); continue
        if cur: out.append(cur)
        cur = {'t': c / rate, 'c': c, 'f0': f, 'p': [f]} if f else None
    if cur: out.append(cur)
    res = []
    for n in out:
        if len(n['p']) < 4: continue
        a, b = n['c'] - hop // 2, n['c'] + (len(n['p']) - 1) * hop + hop // 2
        ph = period_hz(x[a:b], rate)
        res.append({'onset_s': round(n['t'], 3), 'dur_s': round(len(n['p']) / 100, 2), 'hz': round(float(np.median(n['p'])), 2),
                    'period_hz': round(ph, 2) if ph else None})
    return res


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('wav'); p.add_argument('--start', type=float, required=True); p.add_argument('--end', type=float, required=True)
    p.add_argument('--json'); a = p.parse_args()
    r = notes(a.wav, a.start, a.end)
    if a.json: json.dump(r, open(a.json, 'w'), indent=1)
    for n in r: print(f"{n['onset_s']:8.3f}  {n['dur_s']:5.2f} s  {n['hz']:9.2f} Hz  period {n['period_hz']} Hz")
