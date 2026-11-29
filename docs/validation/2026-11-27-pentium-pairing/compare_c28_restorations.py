"""Compare independent C28 restorations on the original frame 1 to 109 interval."""
import argparse
import json
from pathlib import Path
from board_quake_result import measure, messages

parser = argparse.ArgumentParser(description=__doc__)
for name in ('demo', 'c28', 'forwarding', 'l1d', 'l1i'):
    parser.add_argument(name, type=Path)
args = parser.parse_args()
reference = messages(args.demo.read_bytes())
arms = {name: measure(getattr(args, name), reference) for name in ('c28', 'forwarding', 'l1d', 'l1i')}
base = arms['c28']
first, end = 1, 109
summary = {}
shared = set(range(first, end + 1))
for name, arm in arms.items():
    for field in ('clock_hz', 'board', 'bench', 'firmware', 'disk', 'verilator', 'oracle'):
        assert arm['inputs'][field] == base['inputs'][field], (name, field)
    frames = arm['frames']
    assert len(frames) > end
    matching = {f for f in range(first, end + 1)
                if frames[f]['image_sha256'] == base['frames'][f]['image_sha256']}
    shared &= matching
    clocks = frames[end]['cycle'] - frames[first]['cycle']
    base_clocks = base['frames'][end]['cycle'] - base['frames'][first]['cycle']
    summary[name] = dict(source=arm['inputs']['source'], cpu_archive=arm['inputs']['cpu_archive'],
        binary=arm['inputs']['machine_binary'], start_cycle=frames[first]['cycle'],
        end_cycle=frames[end]['cycle'], cycles=clocks, fps=(end-first)*2350000000/21/clocks,
        throughput_gain_pct=100*(base_clocks/clocks-1), exact_captures=len(matching),
        first_image_matches=first in matching, last_image_matches=end in matching,
        matched_demo_messages=arm['matched_demo_messages'], cpu_profile_sha256=arm['cpu_profile_sha256'],
        log_sha256=arm['run_log_sha256'])
assert first in shared and max(shared) > first
common_end = max(shared)
for name, arm in arms.items():
    frames = arm['frames']
    clocks = frames[common_end]['cycle'] - frames[first]['cycle']
    control = base['frames'][common_end]['cycle'] - base['frames'][first]['cycle']
    summary[name]['common_endpoint_cycles'] = clocks
    summary[name]['common_endpoint_throughput_gain_pct'] = 100*(control/clocks-1)
print(json.dumps(dict(first=first, end=end, common_pixel_matched_end=common_end, arms=summary), indent=2))
