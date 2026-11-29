#!/usr/bin/env python3
"""sweep-report.py KITREC BASE REFDISK: for every /data/de25-st-t1/sweep/H/FES1528.SAV, print H, the move counter
(global 2), the urchin's parent (object 100) and whether the save equals the kit's save or the published reference
save. Values only; no bytes or hashes."""
import struct, sys
from pathlib import Path

def save_from_disk(d):
    bps, spc, res, nf, nd, ns, md, spf = struct.unpack_from('<HBHBHHBH', d, 11)
    root = (res + nf * spf) * bps; data = root + nd * 32; F = d[res * bps:(res + spf) * bps]
    for i in range(nd):
        e = d[root + i * 32:root + i * 32 + 32]
        if e[:11] == b'FES1528 SAV':
            c, size = struct.unpack_from('<H', e, 26)[0], struct.unpack_from('<I', e, 28)[0]; body = bytearray()
            while 2 <= c < 0xff8 and len(body) < size:
                body += d[data + (c - 2) * spc * bps:data + (c - 1) * spc * bps]
                v = F[c * 3 // 2] | F[c * 3 // 2 + 1] << 8; c = v >> 4 if c & 1 else v & 0xfff
            return bytes(body[:size])

rec, base, refdisk = (open(p, 'rb').read() for p in sys.argv[1:4]); n = len(base)
off = max(range(len(rec) - n + 1), key=lambda o: sum(a == b for a, b in zip(rec[o:o + 512], base[:512])))
kit, ref = save_from_disk(rec[off:off + n]), save_from_disk(refdisk)

def state(s):
    m = s[512:]; glob = struct.unpack_from('>H', m, 0x0C)[0]; objt = struct.unpack_from('>H', m, 0x0A)[0]
    return struct.unpack_from('>H', m, glob + 4)[0], m[objt + 62 + 99 * 9 + 4]

print('kit       moves %d urchin parent %d' % state(kit))
print('reference moves %d urchin parent %d' % state(ref))
for d in sorted(Path('/data/de25-st-t1/sweep3').iterdir()):
    f = d / 'FES1528.SAV'
    if not f.is_file():
        print(d.name, 'no save'); continue
    s = f.read_bytes()
    print(d.name, 'moves %d urchin parent %d' % state(s), '| equals kit save:', s == kit, '| equals reference save:', s == ref)
