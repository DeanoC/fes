#!/usr/bin/env python3
"""zsave.py KITREC BASE REF: decode where a Lurking Horror FES1528.SAV (512-byte stack block, then Z-machine v3
dynamic memory) differs from the reference save: header, globals (by number, with both values) or object table
(object number and field). Prints state values only, no bytes of the disk beyond those numbers."""
import struct, sys
sys.path.insert(0, '/data/de25-st-t1/kit')
rec, base, ref = (open(p, 'rb').read() for p in sys.argv[1:4]); n = len(base)
off = max(range(len(rec) - n + 1), key=lambda o: sum(a == b for a, b in zip(rec[o:o + 512], base[:512])))
def save(d):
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
a, b = save(rec[off:off + n]), save(ref)
ma, mb = a[512:], b[512:]
glob = struct.unpack_from('>H', mb, 0x0C)[0]; objt = struct.unpack_from('>H', mb, 0x0A)[0]
print('stack block differs:', a[:512] != b[:512], '; globals at', hex(glob), 'objects at', hex(objt))
g = lambda m, i: struct.unpack_from('>H', m, glob + 2 * i)[0]
for i in range(240):
    if g(ma, i) != g(mb, i): print('global', i, 'kit', g(ma, i), 'ref', g(mb, i))
print('score/moves globals 1,2: kit', g(ma, 1), g(ma, 2), 'ref', g(mb, 1), g(mb, 2), '; location global 0 kit', g(ma, 0), 'ref', g(mb, 0))
ob = objt + 31 * 2
diffs = [i for i in range(min(len(ma), len(mb))) if ma[i] != mb[i]]
seen = set()
for i in diffs:
    if glob <= i < glob + 480: continue
    if ob <= i < glob:
        o = (i - ob) // 9 + 1; f = ['attr'] * 4 + ['parent', 'sibling', 'child', 'props', 'props'][(i - ob) % 9 - 4 if (i - ob) % 9 >= 4 else 0:][:1]
        k = (i - ob) % 9; fld = 'attr' if k < 4 else ['parent', 'sibling', 'child', 'props', 'props'][k - 4]
        if (o, fld) in seen: continue
        seen.add((o, fld)); print('object', o, fld, 'kit', ma[ob + (o - 1) * 9 + k], 'ref', mb[ob + (o - 1) * 9 + k])
    else: print('other dynamic byte at', hex(i))
print(len(diffs), 'dynamic-memory bytes differ; sizes', len(a), len(b))
