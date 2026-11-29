#!/bin/bash
# wait-run.sh RUN: run the ST corpus claim (smoke + conformance + operator hold) once Kit D25 is FREE.
# hil-st-corpus.sh is scripts/powerboat/hil-de25-core.sh at e40c41731 with hil-st-corpus.diff applied.
R=/data/de25-st-t1; H=e40c41731512a08fd66264c78bd3123b6be9e942; RUN=$1
for attempt in $(seq 1 60); do
  until awk '/^## /{l=$0} END{exit !(l ~ /KIT D25 FREE \(baseline verified\)/)}' /home/deano/kit-status/de25-TRWU8J8G-STATUS.md; do sleep 30; done
  rm -rf "$R/$RUN"; mkdir -p "$R/$RUN"
  ST_HOLD_DRIVER=$R/kit/st_drv.py ST_HOLD_CAP=${ST_HOLD_CAP:-10800} "$R/hil-st-corpus.sh" D25 st-t1-corpus "$H" "$R/B" "$R/$RUN" > "$R/$RUN.log" 2>&1
  if [ "$(cat "$R/$RUN/verdict" 2>/dev/null)" = NOTSTARTED ] && grep -q 'lock busy\|is not FREE' "$R/$RUN.log"; then sleep 60; continue; fi
  break
done
echo done > "$R/$RUN.finished"
