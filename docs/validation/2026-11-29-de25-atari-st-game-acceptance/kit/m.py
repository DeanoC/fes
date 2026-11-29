#!/usr/bin/env python3
"""m.py dx dy buttons [n] [gap]: relative mouse packets straight to the private host's session input (fes#1528)."""
import json, struct, sys, time, urllib.request
dx, dy, b = int(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3]); n = int(sys.argv[4]) if len(sys.argv) > 4 else 1; gap = float(sys.argv[5]) if len(sys.argv) > 5 else 0.03
v = struct.unpack('<i', struct.pack('<HH', dx & 0xffff, dy & 0xffff))[0]
o = urllib.request.build_opener(urllib.request.ProxyHandler({}))
for _ in range(n):
    r = urllib.request.Request('http://127.0.0.1:19789/api/v1/session/input/event', data=json.dumps({'event': {'Player': 0, 'Device': 2, 'Kind': 4, 'Action': 3, 'Code': b, 'Value': v}}).encode(), headers={'Content-Type': 'application/json'})
    o.open(r, timeout=10).read(); time.sleep(gap)
