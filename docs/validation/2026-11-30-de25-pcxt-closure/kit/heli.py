#!/usr/bin/env python3
"""heli.py SOURCE --fps F [--json OUT]: Paratrooper helicopter speed in CGA pixels per second.

SOURCE is a video file (the kit's HDMI clip) or a directory of PNG frames
(MAME snapshots, one per emulated frame). The same steps run on both:

- the CGA picture is located from the ground line, the one bright row that
  spans the full 320-pixel width near the bottom; its left and right ends
  give the horizontal scale; the picture fills the frame height (200 CGA
  rows), with the ground line at CGA row 190;
- a pixel is lit when any channel is above 100;
- in the helicopter band (CGA rows 0 to 24) each frame's lit columns are
  grouped into blobs (a gap of more than 6 CGA pixels splits them) and blobs
  narrower than 10 CGA pixels are dropped (bullets, debris);
- blobs are linked into tracks when the centre moves at most 4 CGA pixels
  (plus 1.5 per missed frame, up to 10 missed frames) (the rotor animation jitters the centre, so the direction is
  not checked frame to frame);
- frames where the blob touches either edge of the picture are left out of
  its track; a track counts when at least 1 s of frames remain and its
  positions fit a straight line to within 2 CGA pixels RMS (a helicopter
  shot down, linked with its debris, does not), and its speed is the slope of a least-squares line through its
  centre positions, times the frame rate;
- the result is the median speed over the counted tracks, by lane (upper
  band rows 0 to 11, lower band rows 12 to 24).
"""
import argparse, json, subprocess
from pathlib import Path
import numpy as np


def frames(source):
    p = Path(source)
    if p.is_dir():
        for f in sorted(p.glob('*.png'), key=lambda q: int(q.stem)):
            raw = subprocess.run(['ffmpeg', '-loglevel', 'error', '-i', str(f), '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'],
                                 capture_output=True, check=True).stdout
            yield np.frombuffer(raw, np.uint8).reshape(200, 320, 3)  # MAME CGA snapshots
        return
    probe = subprocess.run(['ffprobe', '-v', 'error', '-select_streams', 'v:0', '-show_entries', 'stream=width,height', '-of', 'csv=p=0', source],
                           capture_output=True, text=True, check=True).stdout.strip().split(',')
    w, h = int(probe[0]), int(probe[1])
    proc = subprocess.Popen(['ffmpeg', '-loglevel', 'error', '-i', source, '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], stdout=subprocess.PIPE)
    n = w * h * 3
    while True:
        b = proc.stdout.read(n)
        if len(b) < n: break
        yield np.frombuffer(b, np.uint8).reshape(h, w, 3)


def ground(img):
    lit = img.max(axis=2) > 100
    h, w = lit.shape
    best = None
    for y in range(h - 1, h // 2, -1):
        xs = np.nonzero(lit[y])[0]
        if len(xs) and (xs[-1] - xs[0]) > 0.6 * w and len(xs) > 0.9 * (xs[-1] - xs[0]):
            best = (y, xs[0], xs[-1]); break
    return best


def track(source, fps):
    tracks, live, geom = [], [], None
    for k, img in enumerate(frames(source)):
        if geom is None:
            g = ground(img)
            if g is None: continue
            y, gx0, gx1 = g
            sx = (gx1 - gx0 + 1) / 320.0
            sy = img.shape[0] / 200.0  # the CGA picture fills the frame height
            geom = (gx0, sx, y - 190 * sy, sy)
        x0, sx, top, sy = geom
        lit = img.max(axis=2) > 100
        blobs = []
        for lane, (r0, r1) in enumerate(((0, 11), (12, 24))):
            band = lit[int(top + r0 * sy):int(top + (r1 + 1) * sy)]
            cols = np.nonzero(band.any(axis=0))[0]
            if not len(cols): continue
            cga = (cols - x0) / sx
            start = prev = cga[0]
            for c in list(cga[1:]) + [None]:
                if c is None or c - prev > 6:
                    if prev - start >= 10: blobs.append((lane, (start + prev) / 2, prev - start, start, prev))
                    if c is not None: start = c
                if c is not None: prev = c
        nxt = []
        for lane, cx, wd, a, b in blobs:
            edge = a < 1 or b > 318
            match = None
            for t in live:
                gap = k - t['k'][-1]
                if t['lane'] == lane and 1 <= gap <= 10 and abs(cx - t['x'][-1]) <= 4 + 1.5 * gap and not any(t is u for u in nxt):
                    match = t; break
            if match is None: match = {'lane': lane, 'x': [], 'k': [], 'e': []}
            match['x'].append(cx); match['k'].append(k); match['e'].append(edge); nxt.append(match)
        for t in live:
            if not any(t is u for u in nxt):
                if k - t['k'][-1] < 10: nxt.append(t)  # missed for a frame or two: keep it open
                else: tracks.append(t)
        live = nxt
    tracks += live
    out = {0: [], 1: []}
    for t in tracks:
        keep = [i for i, e in enumerate(t['e']) if not e]
        if len(keep) < fps: continue
        tt, xx = np.array(t['k'])[keep] / fps, np.array(t['x'])[keep]
        fit = np.polyfit(tt, xx, 1)
        if np.sqrt(np.mean((xx - np.polyval(fit, tt)) ** 2)) > 2: continue  # not one helicopter in level flight
        out[t['lane']].append(abs(float(fit[0])))
    lanes = {name: {'tracks': len(v), 'median': round(float(np.median(v)), 2) if v else None,
                    'min': round(min(v), 2) if v else None, 'max': round(max(v), 2) if v else None}
             for name, v in (('upper', out[0]), ('lower', out[1]))}
    allv = out[0] + out[1]
    return {'source': str(source).rsplit('/', 1)[-1], 'fps': fps, 'lanes': lanes,
            'tracks': len(allv), 'median': round(float(np.median(allv)), 2) if allv else None}


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('source'); p.add_argument('--fps', type=float, required=True); p.add_argument('--json')
    a = p.parse_args()
    r = track(a.source, a.fps)
    if a.json: json.dump(r, open(a.json, 'w'), indent=1)
    print(json.dumps(r))
