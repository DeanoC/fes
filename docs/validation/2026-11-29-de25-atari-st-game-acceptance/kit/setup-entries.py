#!/usr/bin/env python3
"""setup-entries.py HOLD OUTDIR TAG: inside an operator hold, import the corpus disks and the timing disk, make one
library entry per disk on the smoke's package with the smoke's TOS media selected, and write HOLD/gids.json
({name: {game_id, media_id}}). Prints no ROM or disk identity."""
import json, subprocess, sys
H, O, TAG = sys.argv[1:4]; K = '/data/de25-st-t1/kit'; P = '/data/de25-st-t1/private'
DISKS = {'xenon': f'{P}/xenon.st', 'gomoku': f'{P}/gomoku.st', 'lurking': f'{P}/lurking.st',
         'terramex1': f'{P}/terramex1.st', 'terramex2': f'{P}/terramex2.st', 'timing': '/data/de25-st-t1/sttiming.st'}
def cmd(*ops):
    out = subprocess.run([f'{K}/cmd.py', H, *map(json.dumps, ops)], capture_output=True, text=True, check=True).stdout
    return [json.loads(l) for l in out.splitlines() if l.strip()]
def cli(*args):
    a = cmd({'op': 'cli', 'args': list(args)})[0]['result']
    if a['rc'] != 0: raise SystemExit(f'cli {args[0]} rc={a["rc"]}: {a["out"][:300]} {a["err"][:200]}')
    return json.loads(a['out'])
res = json.load(open(f'{O}/result.json')); pkg = res['package_id']
imp = json.load(open(f'{O}/rom-import-atari-st-firmware.json')); tos = imp.get('media_id') or imp.get('id')
gids = {}
for name, path in DISKS.items():
    med = cli('core-media-install', path)['media_id']
    gid = cli('core-entry', f'ST {name} {TAG}', pkg, 'disk', med)['game_id']
    r = cmd({'op': 'put', 'path': f'/api/v1/library/core-entries/{gid}/rom',
             'body': {'package_id': pkg, 'rom_id': 'atari-st-firmware', 'expected_media_id': '', 'media_id': tos}})[0]['result']
    if r.get('media_id') != tos: raise SystemExit(f'{name}: ROM selection failed: {str(r)[:200]}')
    gids[name] = {'game_id': gid, 'media_id': med}
    print(name, gid)
json.dump({'package_id': pkg, 'entries': gids}, open(f'{H}/gids.json', 'w'), indent=1)
