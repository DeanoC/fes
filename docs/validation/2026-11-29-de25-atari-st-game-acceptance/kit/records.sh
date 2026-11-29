#!/bin/bash
# records.sh RUN MINUTES: copy every Kit D25 disk record (core-data/media/*/record.bin) changed in the last MINUTES
# into the private dir, and report for each which corpus base disk its payload came from and how many bytes differ.
# Prints record directory names (FogCast media IDs), disk names and counts; no bytes or hashes of the media.
R=$1; M=$2; P=/data/de25-st-t1/private/$R; mkdir -p $P; chmod 700 $P
K="/home/deano/lander-hilq/kits/kssh D25"
for id in $($K "find /media/fat/fogcast/core-data/media -name record.bin -mmin -$M" | awk -F/ '{print $(NF-1)}'); do
  $K "cat /media/fat/fogcast/core-data/media/$id/record.bin" > $P/$id.bin
  python3 - $P/$id.bin $id <<'PY'
import sys
from pathlib import Path
rec = open(sys.argv[1], 'rb').read(); best = None
for base in sorted(Path('/data/de25-st-t1/private').glob('*.st')):
    if base.name.startswith('lh-'): continue
    b = base.read_bytes(); n = len(b)
    if len(rec) < n: continue
    off = max(range(len(rec) - n + 1), key=lambda o: sum(x == y for x, y in zip(rec[o:o + 512], b[:512])))
    d = sum(x != y for x, y in zip(rec[off:off + n], b))
    if best is None or d < best[0]: best = (d, base.name, off)
print(sys.argv[2][:12], 'payload from', best[1], 'differs from it in', best[0], 'bytes')
PY
done
