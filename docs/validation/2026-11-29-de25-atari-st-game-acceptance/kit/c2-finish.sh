#!/bin/bash
# c2-finish.sh: used once, in claim C2. runall.sh c2 was killed (its PID only) while case-tm.sh ran, so its quit
# never ran and this script is the only one that closes the hold. After claim C2's Terramex case, rerun The Lurking Horror on a fresh library entry (attempt 1 saw a
# black capture), check the disk records, and quit the hold.
cd /data/de25-st-t1/kit; R=c2; O=runs/$R; H=/data/de25-st-t1/C2/hold; OUT=/data/de25-st-t1/C2/out
note(){ echo "$(date +%T) $*" | tee -a $O/notes.txt; }
until grep -q "tm done" $O/notes.txt; do sleep 10; done
python3 - $O/gids.json $OUT <<"PY"
import json, subprocess, sys
g = json.load(open(sys.argv[1])); res = json.load(open(sys.argv[2] + "/result.json")); pkg = res["package_id"]
imp = json.load(open(sys.argv[2] + "/rom-import-atari-st-firmware.json")); tos = imp.get("media_id") or imp.get("id")
med = g["entries"]["lurking"]["media_id"]
def cmd(*ops):
    out = subprocess.run(["./cmd.py", "runs/c2", *map(json.dumps, ops)], capture_output=True, text=True, check=True).stdout
    return [json.loads(l) for l in out.splitlines() if l.strip()]
a = cmd({"op": "cli", "args": ["core-entry", "ST lurking c2 b", pkg, "disk", med]})[0]["result"]
gid = json.loads(a["out"])["game_id"]
r = cmd({"op": "put", "path": f"/api/v1/library/core-entries/{gid}/rom", "body": {"package_id": pkg, "rom_id": "atari-st-firmware", "expected_media_id": "", "media_id": tos}})[0]["result"]
assert r.get("media_id") == tos
g["entries"]["lurking-attempt1"] = g["entries"]["lurking"]; g["entries"]["lurking"] = {"game_id": gid, "media_id": med}
json.dump(g, open(sys.argv[1], "w"), indent=1); print("lurking entry", gid)
PY
for f in c2-lh-play1.mkv c2-lh-audio1.wav lhrun.log; do [ -e $O/$f ] && mv $O/$f $O/${f%.*}-attempt1.${f##*.}; done
for k in desktop window game; do [ -e $O/fr/c2-s1-$k.png ] && mv $O/fr/c2-s1-$k.png $O/fr/c2-s1-$k-attempt1.png; done
./case-lh.sh $R 1 3 > $O/case-lh-b.log 2>&1
./records.sh $R 300 > $O/records.txt 2>&1
note all cases done
./cmd.py $H "{\"op\":\"quit\"}" > /dev/null
