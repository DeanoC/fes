#!/usr/bin/env python3
"""cases.py HOLD CASE...: PC/XT tier 1 closure cases inside the operator hold (xt_drv.py).

Every launch uses a fresh library entry bound to one disk with the smoke's
firmware selected. Disks are in /data/claude-pcxt-closure/private. Frames land
in HOLD/fr, audio and video in HOLD. Prints no ROM, disk or game identity.
Cases: setup com para1 para2 cat1 cat2 rogue1 rogue2 rogues mem quit"""
import json, random, subprocess, sys, time
from pathlib import Path

H = Path(sys.argv[1]); K = '/data/claude-pcxt-closure/kit'; P = '/data/claude-pcxt-closure/private'
NOTES = (H / 'notes.txt').open('a')


def note(*a):
    line = time.strftime('%T ') + ' '.join(map(str, a)); print(line, flush=True); NOTES.write(line + '\n'); NOTES.flush()


def cmd(*ops):
    out = subprocess.run([f'{K}/cmd.py', str(H), *map(json.dumps, ops)], capture_output=True, text=True, check=True).stdout
    return [json.loads(l) for l in out.splitlines() if l.strip()]


def cli(*args):
    a = cmd({'op': 'cli', 'args': list(args)})[0]['result']
    if a.get('rc') != 0: raise SystemExit(f'cli {args[0]} rc={a.get("rc")}: {a.get("out", "")[:300]} {a.get("err", "")[:200]} {a.get("error", "")}')
    return json.loads(a['out']) if a['out'].strip().startswith('{') else {}


def grab(name): r = cmd({'op': 'grab', 'name': name})[0]['result']; note('grab', name, r.get('ok')); return r.get('ok')
def typ(text, gap=0.12): cmd({'op': 'type', 'text': text, 'gap': gap})
def key(k, mods=(), hold=0.08): cmd({'op': 'key', 'k': k, 'mods': list(mods), 'hold': hold})
def sleep(s): time.sleep(s)
def stop(): r = cmd({'op': 'stop'})[0]['result']; note('stop', r); sleep(5)


def launch(gid, settle=30):
    r = cmd({'op': 'launch', 'game_id': gid})[0]['result']; note('launch', gid, json.dumps(r)[:200])
    if 'error' in r: raise SystemExit('launch failed')
    sleep(settle)


def gids(): return json.load(open(H / 'gids.json'))['entries']


def entry(name):
    """A fresh entry on the disk named by NAME's prefix (com, para, cat, rogue, mem)."""
    g = json.load(open(H / 'gids.json'))
    disk = next(d for d in ('com', 'para', 'cat', 'rogue', 'mem') if name.startswith(d))
    med = g['media'][disk]
    gid = None
    for role in ([g['role']] if g.get('role') else ['disk', 'floppy']):
        a = cmd({'op': 'cli', 'args': ['core-entry', f'XT closure {name} {time.strftime("%H%M%S")}', g['package_id'], role, med]})[0]['result']
        if a.get('rc') == 0:
            gid = json.loads(a['out'])['game_id']; g['role'] = role; break
        note('core-entry role', role, 'refused', a.get('out', '')[:200], a.get('err', '')[:200])
    if not gid: raise SystemExit('no media role accepted')
    r = cmd({'op': 'put', 'path': f'/api/v1/library/core-entries/{gid}/rom',
             'body': {'package_id': g['package_id'], 'rom_id': g['rom_id'], 'expected_media_id': '', 'media_id': g['firmware']}})[0]['result']
    if r.get('media_id') != g['firmware']: raise SystemExit(f'{name}: firmware selection failed: {str(r)[:200]}')
    g['entries'][name] = gid; json.dump(g, open(H / 'gids.json', 'w'), indent=1); note('entry', name, gid, g['role'])
    return gid


def setup():
    res = json.load(open(H / 'result.json')); pkg = res['package_id']
    imp = sorted(H.glob('rom-import-*.json'))
    if len(imp) != 1: raise SystemExit(f'expected one firmware import, found {len(imp)}')
    rom_id = imp[0].stem[len('rom-import-'):]; fw = json.load(open(imp[0])); fw = fw.get('media_id') or fw.get('id')
    media = {d: cli('core-media-install', f'{P}/{d}.img')['media_id'] for d in ('com', 'para', 'cat', 'rogue', 'mem')}
    json.dump({'package_id': pkg, 'rom_id': rom_id, 'firmware': fw, 'media': media, 'entries': {}}, open(H / 'gids.json', 'w'), indent=1)
    note('setup', pkg[:12], rom_id, 'disks', len(media))


def com():
    g = entry('com')
    launch(g); grab('q-com-boot')
    typ('FESCOM\n'); sleep(2); grab('q-com-ready'); key('k'); sleep(2); typ('DIR\n'); sleep(3); grab('q-com-pass')
    # 2. Save, Stop, relaunch, readback
    typ('ECHO FES2329 CLOSURE SAVED>SAVED.TXT\n'); sleep(4)
    a = cmd({'op': 'cli', 'args': ['save-disk']})[0]['result']; note('save-disk rc', a.get('rc'), a.get('out', '')[-300:])
    stop(); launch(g); typ('TYPE SAVED.TXT\n'); sleep(3); grab('q-com-saved-readback')
    # 3. Unsaved write, Stop, relaunch
    typ('ECHO FES2329 CLOSURE UNSAVED>UNSAVED.TXT\n'); sleep(4)
    stop(); launch(g); typ('TYPE UNSAVED.TXT\n'); sleep(3); grab('q-com-unsaved-readback')
    # 4. Ctrl+Alt+Del at A:\>
    key('delete', ('lctrl', 'lalt'), 0.2); sleep(4); grab('q-com-cad-post')
    sleep(26); grab('q-com-cad-prompt'); typ('DIR\n'); sleep(3); grab('q-com-after-reset-dir')
    stop(); cmd({'op': 'launch', 'game_id': g}); sleep(3)
    for i in range(4): grab(f'q-com-relaunch-{i}'); sleep(1)
    sleep(15); grab('q-com-relaunch-prompt'); stop()


def para(n):
    g = entry(f'para{n}'); rnd = random.Random(1000 + n)
    cmd({'op': 'audio_start', 'name': f'para{n}-audio', 's': 780})
    launch(g); typ('TROOPER\n'); sleep(6); grab(f'para{n}-title'); key('space'); sleep(3)
    t0 = time.monotonic(); clip = False; nextgrab = 30; nextspace = 20
    while (el := time.monotonic() - t0) < 600:
        if not clip and n == 1 and el > 90 or not clip and n == 2 and el > 120:
            cmd({'op': 'video_start', 'name': f'para{n}-clip', 's': 60, 'scale': '960:540', 'crf': 15}); clip = True; clipend = el + 66
        k = rnd.choice(['left', 'right'])
        cmd({'op': 'down', 'k': k}); sleep(rnd.uniform(0.15, 0.9)); cmd({'op': 'up', 'k': k})
        for _ in range(rnd.randint(1, 4)): key('up', hold=0.06); sleep(0.15)
        if el > nextspace: key('space'); nextspace += 20
        if clip is True and el > clipend: cmd({'op': 'video_stop'}); clip = 'done'; note(f'para{n} clip done')
        if clip is not True and el > nextgrab: grab(f'para{n}-m{int(el):03d}'); nextgrab += 60
    if clip is True: cmd({'op': 'video_stop'})
    grab(f'para{n}-end'); cmd({'op': 'audio_stop'}); stop()


def cat(n):
    g = entry(f'cat{n}'); rnd = random.Random(2000 + n)
    launch(g); grab(f'cat{n}-prompt')
    cmd({'op': 'audio_start', 'name': f'cat{n}-audio', 's': 780}); sleep(1)
    typ('CAT\n')
    for i in range(8): sleep(2); grab(f'cat{n}-title-{i}')
    key('n', hold=1.5); sleep(2); grab(f'cat{n}-after-n'); key('k', hold=1.5); sleep(3); grab(f'cat{n}-start')
    t0 = time.monotonic(); nextgrab = 30
    while (el := time.monotonic() - t0) < 600:
        k = rnd.choice(['left', 'right', 'right', 'up', 'up', 'down'])
        cmd({'op': 'down', 'k': k}); sleep(rnd.uniform(0.1, 0.8)); cmd({'op': 'up', 'k': k}); sleep(rnd.uniform(0.05, 0.3))
        if rnd.random() < 0.03: key('space')
        if el > nextgrab: grab(f'cat{n}-m{int(el):03d}'); nextgrab += 30
    grab(f'cat{n}-end'); cmd({'op': 'audio_stop'}); stop()


def rogue(n):
    g = entry(f'rogue{n}'); rnd = random.Random(3000 + n)
    launch(g); typ('ROGUE\n'); sleep(6); grab(f'rogue{n}-name'); typ('fes\n'); sleep(4); grab(f'rogue{n}-start')
    t0 = time.monotonic(); nextgrab = 20
    while (el := time.monotonic() - t0) < 300:
        d = rnd.choice('hjklyubn')
        if rnd.random() < 0.6: key(d, ('lshift',))
        else: key(d)
        sleep(0.4); key('space'); sleep(0.2)
        if rnd.random() < 0.15: key('.', ('lshift',)); sleep(0.4); key('space')  # '>' takes stairs when on them
        if el > nextgrab: grab(f'rogue{n}-t{int(el):03d}'); nextgrab += 20
    grab(f'rogue{n}-end'); stop()


def rogues():
    g = entry('rogues')
    launch(g); typ('ROGUE\n'); sleep(6); typ('fes\n'); sleep(4)
    for d in 'lljjhhkk': key(d); sleep(0.3); key('space'); sleep(0.2)
    grab('rogues-before-save'); key('s', ('lshift',)); sleep(2); grab('rogues-save-prompt')
    typ('\n'); sleep(6); grab('rogues-saved')
    a = cmd({'op': 'cli', 'args': ['save-disk']})[0]['result']; note('save-disk rc', a.get('rc'), a.get('out', '')[-300:])
    stop(); launch(g); typ('DIR ROGUE.SAV\n'); sleep(3); grab('rogues-dir')
    typ('ROGUE ROGUE.SAV\n'); sleep(8); grab('rogues-restored'); key('space'); sleep(2); grab('rogues-restored-map'); stop()


def mem(minutes):
    g = entry('mem')
    launch(g); typ('FESMEM\n'); sleep(10); grab('mem-start')
    t0 = time.monotonic(); nextgrab = 300
    while time.monotonic() - t0 < minutes * 60:
        sleep(10)
        if time.monotonic() - t0 > nextgrab: grab(f'mem-m{int((time.monotonic()-t0)/60):03d}'); nextgrab += 300
    key('space'); sleep(60); grab('mem-done'); stop()


for c in sys.argv[2:]:
  note('case', c, 'start')
  try:
      if c == 'setup': setup()
      elif c == 'com': com()
      elif c.startswith('para'): para(int(c[4:]))
      elif c.startswith('cat'): cat(int(c[3:]))
      elif c == 'rogues': rogues()
      elif c.startswith('rogue'): rogue(int(c[5:]))
      elif c.startswith('mem'): mem(int(c[3:] or 40))
      elif c == 'quit': cmd({'op': 'quit'})
  except BaseException as e:
    note('case', c, 'FAILED', repr(e)[:400])
    if c == 'setup': raise
    try: cmd({'op': 'stop'})
    except Exception: pass
  note('case', c, 'end')
