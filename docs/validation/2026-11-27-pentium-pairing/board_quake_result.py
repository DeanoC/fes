"""Compare two completed board_quake.py outputs against the game demo."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct

def sha(data):
    return hashlib.sha256(data).hexdigest()

def messages(demo):
    assert sha(demo) == '893e5279e3a84fed0416a1101dfc2b6bca1ebd28787323daa8e22cefe54883c1'
    offset = demo.index(b'\n') + 1
    result = []
    while offset < len(demo):
        size, = struct.unpack_from('<I', demo, offset)
        offset += 16  # length and three view angles
        result.append(demo[offset:offset + size])
        offset += size
    assert offset == len(demo)
    return result

def measure(directory, reference):
    inputs = json.loads((directory / 'inputs.json').read_text())
    assert inputs['board']['I486'] == inputs['board']['X87_PRESENT'] == 1
    assert inputs['oracle']['cpu_level'] == 4
    game = directory / 'dx-quake'
    assert json.loads((game / 'result.json').read_text())['return_code'] == 0
    log = (game / 'run.log').read_text()
    assert re.search(r'^RTL retired=\d+ oracle_steps=0 protected_steps=0 ', log, re.M)
    assert re.search(r'^END rtl-window ', log, re.M)
    assert not re.search(r'^(CPU-RESET|SHUTDOWN|STOP) ', log.split('RTL-BEGIN ')[1], re.M)
    rows = re.findall(r'^DEMO-FRAME (\d+) (\d+) (\d+)$', log, re.M)
    frames = []
    for n, row in enumerate(rows):
        consumed, ordinal, cycle = map(int, row)
        assert ordinal == n and consumed == n + 4
        image = game / 'frames' / f'boundary-{consumed}.ppm'
        frames.append(dict(frame=n, cycle=cycle, image_sha256=sha(image.read_bytes())))
    packets = list((game / 'frames').glob('message-*.bin'))
    assert len(packets) >= len(rows) + 3
    for i in range(len(packets)):
        assert (game / 'frames' / f'message-{i + 1}.bin').read_bytes() == reference[i]
    return dict(inputs=inputs, frames=frames, matched_demo_messages=len(packets),
                cpu_profile_sha256=sha((game / 'cpu.prof').read_bytes()), run_log_sha256=sha(log.encode()))

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('demo', 'c28', 'prototype'):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    reference = messages(args.demo.read_bytes())
    arms = [measure(path, reference) for path in (args.c28, args.prototype)]
    for field in ('clock_hz', 'board', 'bench', 'firmware', 'disk', 'verilator'):
        assert arms[0]['inputs'][field] == arms[1]['inputs'][field]
    end = min(len(a['frames']) for a in arms) - 1
    first = 1  # omit the first timedemo interval, as Quake does
    assert end > first and arms[0]['inputs']['clock_hz'] == '2350000000/21'
    matched = [f for f in range(first, end + 1) if
               arms[0]['frames'][f]['image_sha256'] == arms[1]['frames'][f]['image_sha256']]
    assert first in matched and end in matched
    cycles = [a['frames'][end]['cycle'] - a['frames'][first]['cycle'] for a in arms]
    print(json.dumps(dict(first_frame=first, last_frame=end, intervals=end-first,
                          cycles=cycles, fps=[(end-first)*2350000000/21/c for c in cycles],
                          throughput_gain_pct=100*(cycles[0]/cycles[1]-1),
                          matching_boundary_captures=len(matched),
                          arms=dict(zip(('c28','prototype'), arms))), indent=2))
