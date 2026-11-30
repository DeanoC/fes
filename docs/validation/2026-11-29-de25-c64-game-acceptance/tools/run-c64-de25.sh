#!/bin/bash
# run-c64-de25.sh RUN SCRIPT.jsonl: one C64 game acceptance case on Kit D25 (fes#2329, Claude for Deano).
# Takes both D25 locks and claims J8G only if its status file logs it FREE (baseline verified). Installs and
# activates the kit-software bundle built from the plan's main (J8G's baseline software rejects this sealed
# package at admission), and checks the running mister-runtime against that bundle's manifest. The image and
# boot config are not touched. Runs c64run_de25.py (a private FogCast host built from main, library launches
# of the sealed DE25 fes.c64 PAL package with the 36 KiB firmware and the D64s). Cleanup removes only the
# FogCast data paths this run created and activates the baseline bundle again. It logs FREE only after
# scripts/de25_restore.py verifies the baseline and the HDMI capture shows the MENU again. Otherwise the ledger
# says RESTORE_INCOMPLETE and the kit stays claimed.
# Paths under /data/de25-c64-t1 and the kssh wrapper are Powerboat's: a receipt of what ran, not a portable tool.
set -Eeuo pipefail
RUN=$1 SCRIPT=$2
G=/data/de25-c64-t1/corpus2
OUT=$G/runs/$RUN-$(date +%Y%m%d-%H%M%S)
FES_SRC=/data/de25-c64-t1/corpus2/src
KS=/home/deano/kit-status
STATUS=$KS/de25-TRWU8J8G-STATUS.md
LOCK1=$KS/de25-TRWU8J8G-STATUS.lock
LOCK2=$KS/de25-TRWU8J8G-STATUS.md.lock
BASE=/home/deano/fes-hil/baselines/current-restore-de25.json
PLAN=$G/plan.json
HEAD=$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["main"])' "$PLAN")
PKG_SHA=$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["package_sha256"])' "$PLAN")
PKG=$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["package"])' "$PLAN")
API_TARGET=http://192.168.10.119:8182
TARGET_ID=e2a51a4f-bae2-4041-a4e4-51f6774d4e45
KSSH=/home/deano/lander-hilq/kits/kssh
VID=/dev/v4l/by-id/fes-ms2109-hil
OWNER=Claude-c64-corpus
SW_BUNDLE=$G/sw/kit-software/bundle.tar
SW_BUNDLE_ID=$(cat "$G/sw/bundle-id")
SW_RUNTIME_SHA=$(cat "$G/sw/runtime.sha256")
FESSW=$G/bin/fes-software
[[ "$SW_BUNDLE_ID" =~ ^[0-9a-f]{64}$ ]] || { echo "bad bundle id"; exit 2; }
[ -e "$OUT" ] && { echo "run dir exists"; exit 2; }
mkdir -p "$OUT/logs" "$OUT/frames"
cp "$PLAN" "$OUT/plan.json"; cp "$SCRIPT" "$OUT/script.jsonl"
st(){ echo "$(date '+%F %T %Z') $*" | tee -a "$OUT/logs/wrapper.log"; }
[ "$(sha256sum "$PKG" | cut -d' ' -f1)" = "$PKG_SHA" ] || { st "package digest mismatch"; exit 2; }
free=$(df -B1 --output=avail /data | tail -n 1)
[ "$free" -ge $((30 * 1024 * 1024 * 1024)) ] || { st "under 30 GiB free on /data; J8G not claimed"; exit 6; }

exec 8>"$LOCK1" 9>"$LOCK2"
flock -n 8 || { st "J8G lock1 busy"; exit 3; }
flock -n 9 || { st "J8G lock2 busy"; exit 3; }
last=$(awk '/^## /{line=$0} END{print line}' "$STATUS")
[[ "$last" == *"KIT D25 FREE (baseline verified)"* ]] || { st "J8G is not FREE: ${last:0:160}"; exit 3; }

CLAIMED=0 SW_TOUCHED=0 HOME_DIR=$OUT/private-home
mkdir -p "$HOME_DIR/.config/fogcast"; chmod 700 "$HOME_DIR"
CONFIG=$HOME_DIR/.config/fogcast/config.toml
API=127.0.0.1:19791 HOSTPID=

cleanup(){
  local rc=$?
  set +e
  if [ "$CLAIMED" = 1 ]; then
    "$KSSH" D25 'T=$(grep "^token" /media/fat/fogcast/agent.toml | cut -d= -f2 | xargs); curl -sS --max-time 20 -X POST -H "Authorization: Bearer $T" http://127.0.0.1:8182/v1/stop >/dev/null 2>&1 || true'
    "$KSSH" D25 'find /media/fat/fogcast/disk-images /media/fat/fogcast/core-data/games /media/fat/fogcast/core-data/media -maxdepth 1 2>/dev/null | sort' > "$OUT/kit-paths-after.txt"
    python3 - "$OUT/kit-paths-before.txt" "$OUT/kit-paths-after.txt" "$KSSH" > "$OUT/kit-paths-removed.txt" <<'PY'
import re, subprocess, sys
before = set(open(sys.argv[1]).read().splitlines())
after = set(open(sys.argv[2]).read().splitlines())
pat = re.compile(r"^/media/fat/fogcast/(core-data/(games|media)/[0-9a-f]{64}|disk-images/[0-9a-f]{64}\.img|core-data/(games|media)/[A-Za-z0-9._-]+)$")
for p in sorted(p for p in after - before if pat.match(p)):
    print(p)
    subprocess.run([sys.argv[3], "D25", f'rm -rf -- "{p}"'], check=False)
PY
    "$KSSH" D25 'find /media/fat/fogcast/disk-images /media/fat/fogcast/core-data/games /media/fat/fogcast/core-data/media -maxdepth 1 2>/dev/null | sort' > "$OUT/kit-paths-final.txt"
    "$KSSH" D25 'dmesg | grep -c "arm-smmu" || true; dmesg | grep -c "C_BAD_STREAMID" || true' > "$OUT/smmu-after.txt"
    start_host
    BASE_SW=$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["kit_sw"])' "$BASE")
    if [ "$SW_TOUCHED" = 1 ]; then
      software --action activate --candidate "$BASE_SW" --requester "$OWNER-restore" >"$OUT/software-restore.json" 2>"$OUT/logs/software-restore.log"
      for attempt in $(seq 1 36); do
        software_settled "$BASE_SW" "$OUT/baseline-after.json" "$OUT/software-status-restore.json" && break
        sleep 5
      done
    fi
    python3 "$G/snapshot.py" "http://$API" D25 "$OUT/baseline-after.json" >/dev/null 2>&1
    RESTORE_OK=0
    if cmp -s "$OUT/kit-paths-before.txt" "$OUT/kit-paths-final.txt" && cmp -s "$OUT/smmu-before.txt" "$OUT/smmu-after.txt" && \
       python3 "$FES_SRC/scripts/de25_restore.py" --baseline "$BASE" --before "$OUT/baseline-before.json" \
         --after "$OUT/baseline-after.json" > "$OUT/restore-verification.json"; then
      for attempt in 1 2 3 4 5; do
        timeout -k 3s 15s ffmpeg -nostdin -loglevel error -y -f v4l2 -i "$VID" -vf 'select=gte(n\,10)' -frames:v 1 "$OUT/frames/hdmi-after-restore.png"
        tesseract "$OUT/frames/hdmi-after-restore.png" stdout --psm 11 > "$OUT/restore-menu.txt" 2>/dev/null
        menu_restored "$OUT/restore-menu.txt" && { RESTORE_OK=1; break; }
        sleep 2
      done
    fi
    stop_host
    VERDICT=FAIL; [ "$rc" = 0 ] && VERDICT=COMPLETE
    if [ "$RESTORE_OK" = 1 ]; then
      printf '\n## KIT D25 FREE (baseline verified) — de25-j8g; owner %s run %s (C64 corpus; main kit-software bundle %s installed, baseline bundle reactivated) main=%s package sha256=%s driver=%s restore=PASS; released %s. Evidence %s\n' \
        "$OWNER" "$RUN" "$SW_BUNDLE_ID" "$HEAD" "$PKG_SHA" "$VERDICT" "$(date -Is)" "$OUT" >> "$STATUS"
      st "restore verified; J8G released FREE"
    else
      printf '\n## KIT D25 RESTORE_INCOMPLETE (de25-j8g) — owner %s run %s main=%s driver rc=%s; restore checks or MENU OCR failed at %s. Evidence %s\n' \
        "$OWNER" "$RUN" "$HEAD" "$rc" "$(date -Is)" "$OUT" >> "$STATUS"
      st "RESTORE INCOMPLETE: J8G stays claimed"
    fi
  fi
  stop_host
  rm -f "$CONFIG"
}
start_host(){
  [ -n "$HOSTPID" ] && return
  env HOME="$HOME_DIR" "$G/bin/fogcast-api" -headless -listen "$API" -config "$CONFIG" >>"$OUT/logs/snapshot-host.log" 2>&1 &
  HOSTPID=$!
  for i in $(seq 1 60); do curl --noproxy '*' -fsS "http://$API/api/v1/health" -o /dev/null 2>/dev/null && return; sleep 1; done
}
software(){ env HOME="$HOME_DIR" timeout 900 "$FESSW" --config "$CONFIG" "$@"; }
software_settled(){ # BUNDLE SNAPSHOT STATUS: the kit reports BUNDLE active and selected with nothing pending
  python3 "$G/snapshot.py" "http://$API" D25 "$2" >/dev/null 2>&1 || true
  software --action status >"$3" 2>/dev/null || return 1
  [ "$(jq -r '.host_health.target.software.active_bundle // empty' "$2" 2>/dev/null)" = "$1" ] &&
  [ "$(jq -r '.selected // empty' "$3" 2>/dev/null)" = "$1" ] &&
  [ "$(jq -r 'if .pending == null then "clear" else "pending" end' "$3" 2>/dev/null)" = clear ]
}
menu_restored(){ # OCR: the MENU's Home page, as scripts/powerboat/hil-de25-core.sh checks it; never the room error overlay
  local screen; screen=$(<"$1")
  grep -Eiq '\bRoom[[:space:]]+failed\b' <<< "${screen//$'\n'/ }" && return 1
  { grep -iwq FES "$1" && grep -Eiq '^[[:space:]]*Home[[:space:]]*$' "$1"; } ||
    { grep -Eiq '^[[:space:]]*FES[[:space:]|]+Library[[:space:]]*$' "$1" && grep -iwq Home "$1"; } ||
    grep -Eiq '\bWelcome[[:space:]]+to[[:space:]]+FES\b' "$1"
}
stop_host(){ [ -n "$HOSTPID" ] && { kill "$HOSTPID" 2>/dev/null; wait "$HOSTPID" 2>/dev/null; HOSTPID=; }; return 0; }
trap cleanup EXIT

printf '\n## KIT D25 IN USE (de25-j8g) — owner %s, PR C64 corpus (fes#2329), main %s, scope C64 PAL game acceptance run %s (sealed package sha256 %s; main kit-software bundle install then baseline bundle restore; no image or boot change) + restore; evidence %s; started %s.\n' \
  "$OWNER" "$HEAD" "$RUN" "$PKG_SHA" "$OUT" "$(date -Is)" >> "$STATUS"
CLAIMED=1
st "claimed J8G for $RUN"

TOKEN=$("$KSSH" D25 'grep "^token" /media/fat/fogcast/agent.toml | cut -d= -f2 | xargs')
[ -n "$TOKEN" ]
umask 077
FOGCAST_AGENT_TOKEN="$TOKEN" python3 - "$CONFIG" "$API_TARGET" "$TARGET_ID" <<'PY'
import os, sys
from pathlib import Path
q = lambda v: '"' + v.replace("\\", "\\\\").replace('"', '\\"') + '"'
src = ('selected_target = "de25"\nrequest_timeout_seconds = 30\nupload_timeout_seconds = 120\n\n[[targets]]\n'
       f'name = "de25"\nenabled = true\naddress = {q(sys.argv[2])}\ntarget_id = {q(sys.argv[3])}\n'
       f'agent = {q(os.environ["FOGCAST_AGENT_TOKEN"])}\n\n[remote_input]\nenabled = true\n\n'
       '[media]\nenabled = false\n\n[metadata]\nenabled = false\n')
Path(sys.argv[1]).write_text(src)
PY
umask 022
unset TOKEN

start_host
python3 "$G/snapshot.py" "http://$API" D25 "$OUT/baseline-before.json"
stop_host
"$KSSH" D25 'find /media/fat/fogcast/disk-images /media/fat/fogcast/core-data/games /media/fat/fogcast/core-data/media -maxdepth 1 2>/dev/null | sort' > "$OUT/kit-paths-before.txt"
"$KSSH" D25 'dmesg | grep -c "arm-smmu" || true; dmesg | grep -c "C_BAD_STREAMID" || true' > "$OUT/smmu-before.txt"
timeout -k 3s 15s ffmpeg -nostdin -loglevel error -y -f v4l2 -i "$VID" -vf 'select=gte(n\,10)' -frames:v 1 "$OUT/frames/hdmi-before.png"

start_host
SW_TOUCHED=1
software --action install --bundle "$SW_BUNDLE" >"$OUT/software-install.json" 2>"$OUT/logs/software-install.log"
software --action activate --candidate "$SW_BUNDLE_ID" --requester "$OWNER" >"$OUT/software-activate.json" 2>"$OUT/logs/software-activate.log"
SW_OK=0
for attempt in $(seq 1 36); do
  software_settled "$SW_BUNDLE_ID" "$OUT/candidate-active.json" "$OUT/software-status-candidate.json" && { SW_OK=1; break; }
  sleep 5
done
stop_host
[ "$SW_OK" = 1 ] || { st "main kit-software did not settle active"; exit 4; }
"$KSSH" D25 'p=$(pidof mister-runtime); test -n "$p"; sha256sum /proc/$p/exe | cut -d" " -f1' > "$OUT/runtime-active.sha256"
python3 "$FES_SRC/scripts/de25_kit_software.py" verify-runtime --expected "$SW_RUNTIME_SHA" \
  --observed-file "$OUT/runtime-active.sha256" > "$OUT/runtime-manifest-verification.txt" || { st "running runtime differs from bundle manifest"; exit 4; }
st "main kit-software $SW_BUNDLE_ID active and verified"

timeout -k 30 7800 python3 "$G/c64run_de25.py" "$OUT" "$OUT/plan.json" "$OUT/script.jsonl" "$CONFIG" "$G/bin/fogcast-api" \
  > "$OUT/logs/driver.out" 2>&1
st "driver finished"
