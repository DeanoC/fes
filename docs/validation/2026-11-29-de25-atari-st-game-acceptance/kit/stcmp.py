#!/usr/bin/env python3
"""stcmp.py RECORD BASE REF [NAME]: locate the .st payload in a FogCast disk record (the one offset where it best
matches BASE), then compare it with REF (a reference disk): differing byte count, the FAT12 directory entries that
differ, and whether file NAME is byte-identical in both. Prints offsets, counts and names only; no bytes or hashes."""
import struct, sys
rec, base, ref = (open(p, 'rb').read() for p in sys.argv[1:4]); name = sys.argv[4] if len(sys.argv) > 4 else 'FES1528 SAV'
n = len(base)
off = max(range(len(rec) - n + 1), key=lambda o: sum(a == b for a, b in zip(rec[o:o + 512], base[:512])))
img = rec[off:off + n]
print('payload offset', off, 'of', len(rec), 'header+trailer', len(rec) - n)
print('differs from base disk:', sum(a != b for a, b in zip(img, base)), 'bytes')
print('differs from reference disk:', sum(a != b for a, b in zip(img, ref)), 'bytes')
def fat(d):
    bps, spc, res, nf, nd, ns, md, spf = struct.unpack_from('<HBHBHHBH', d, 11)
    root = (res + nf * spf) * bps; data = root + nd * 32
    F = d[res * bps:(res + spf) * bps]
    def nxt(c):
        v = F[c * 3 // 2] | F[c * 3 // 2 + 1] << 8
        return v >> 4 if c & 1 else v & 0xfff
    ents = {}
    for i in range(nd):
        e = d[root + i * 32:root + i * 32 + 32]
        if e[0] in (0, 0xe5) or e[11] & 8: continue
        nm = (e[:8].decode('latin1').rstrip() + ' ' + e[8:11].decode('latin1').rstrip()).strip()
        cl, size = struct.unpack_from('<H', e, 26)[0], struct.unpack_from('<I', e, 28)[0]
        body = bytearray(); c = cl
        while 2 <= c < 0xff8 and len(body) < size:
            body += d[data + (c - 2) * spc * bps:data + (c - 1) * spc * bps]; c = nxt(c)
        ents[nm] = (e, bytes(body[:size]))
    return root, ents
r1, a = fat(img); r2, b = fat(ref)
for nm in sorted(set(a) | set(b)):
    if nm not in a or nm not in b: print('only in', 'kit' if nm in a else 'reference', nm); continue
    de = [i for i in range(32) if a[nm][0][i] != b[nm][0][i]]
    if de or a[nm][1] != b[nm][1]:
        print(nm, 'dir-entry bytes differ at', de, '; file body', 'identical' if a[nm][1] == b[nm][1] else 'differs (%d bytes)' % sum(x != y for x, y in zip(a[nm][1], b[nm][1])))
print(name, 'present on kit disk:', name in a, '; identical to reference:', name in a and name in b and a[name][1] == b[name][1])
