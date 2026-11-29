#!/usr/bin/env python3
"""timing-run.py HOLD OUTDIR LABEL: inside an operator hold, import sttiming.st, make a library entry on the
smoke's package with the smoke's TOS media selected, launch it, grab frames at 60/90/120 s, stop.
Prints no ROM identity."""
import json, subprocess, sys
H, O, L = sys.argv[1:4]; K = '/data/de25-st-t1/kit'
def cmd(*ops):
    out = subprocess.run([f'{K}/cmd.py', H, *map(json.dumps, ops)], capture_output=True, text=True, check=True).stdout
    return [json.loads(l) for l in out.splitlines() if l.strip()]
def cli(*args):
    a = cmd({'op': 'cli', 'args': list(args)})[0]['result']
    try: v = json.loads(a['out'])
    except ValueError: v = {}
    if a['rc'] != 0: raise SystemExit(f'cli {args[0]} rc={a["rc"]}: {a["out"][:300]} {a["err"][:200]}')
    return v
res = json.load(open(f'{O}/result.json')); pkg = res['package_id']
imp = json.load(open(f'{O}/rom-import-atari-st-firmware.json')); tos = imp.get('media_id') or imp.get('id')
m = cli('core-media-install', '/data/de25-st-t1/sttiming.st'); med = m.get('media_id') or m.get('id')
print('media', med, 'keys', sorted(m))
e = cli('core-entry', f'ST timing {L}', pkg, 'disk', med); gid = e['game_id']; print('game', gid)
r = cmd({'op': 'put', 'path': f'/api/v1/library/core-entries/{gid}/rom',
         'body': {'package_id': pkg, 'rom_id': 'atari-st-firmware', 'expected_media_id': '', 'media_id': tos}})[0]['result']
print('rom selected', r.get('media_id') == tos, r.get('error', ''))
for a in cmd({'op': 'launch', 'game_id': gid}, {'op': 'sleep', 's': 60}, {'op': 'grab', 'name': f'{L}-060'},
             {'op': 'sleep', 's': 30}, {'op': 'grab', 'name': f'{L}-090'}, {'op': 'sleep', 's': 30},
             {'op': 'grab', 'name': f'{L}-120'}, {'op': 'stop'}):
    print(json.dumps(a)[:300])
