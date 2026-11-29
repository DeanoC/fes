#!/bin/bash
# wait-run.sh RUN: run the ST corpus claim (smoke + conformance + operator hold) once Kit D25 is FREE.
# hil-st-corpus.sh is scripts/powerboat/hil-de25-core.sh at e40c41731 with hil-st-corpus.diff applied.
R=/data/de25-st-t1; H=e40c41731512a08fd66264c78bd3123b6be9e942; RUN=${1-}
if [[ ! "$RUN" =~ ^[A-Za-z0-9][A-Za-z0-9._-]*$ ]]; then
  echo "RUN must be a non-empty name containing only letters, digits, dot, underscore, or hyphen" >&2
  exit 2
fi
RUN_DIR=$R/$RUN; RUN_LOG=$R/$RUN.log; RUN_FINISHED=$R/$RUN.finished
path_exists() { [ -e "$1" ] || [ -L "$1" ]; }
for output in "$RUN_DIR" "$RUN_LOG" "$RUN_FINISHED"; do
  if path_exists "$output"; then
    echo "refusing to overwrite existing output: $output" >&2
    exit 1
  fi
done
for attempt in $(seq 1 60); do
  until awk '/^## /{l=$0} END{exit !(l ~ /KIT D25 FREE \(baseline verified\)/)}' /home/deano/kit-status/de25-TRWU8J8G-STATUS.md; do sleep 30; done
  if ! mkdir "$RUN_DIR"; then
    echo "could not reserve output directory: $RUN_DIR" >&2
    exit 1
  fi
  if ! (set -o noclobber; : > "$RUN_LOG"); then
    echo "could not reserve output log: $RUN_LOG" >&2
    exit 1
  fi
  ST_HOLD_DRIVER=$R/kit/st_drv.py ST_HOLD_CAP=${ST_HOLD_CAP:-10800} "$R/hil-st-corpus.sh" D25 st-t1-corpus "$H" "$R/B" "$RUN_DIR" >> "$RUN_LOG" 2>&1
  if [ "$(cat "$RUN_DIR/verdict" 2>/dev/null)" = NOTSTARTED ] && grep -q 'lock busy\|is not FREE' "$RUN_LOG"; then
    if (( attempt == 60 )); then break; fi
    retry_dir=$R/$RUN.retry-$attempt; retry_log=$retry_dir.log
    if path_exists "$retry_dir" || path_exists "$retry_log"; then
      echo "refusing to overwrite retry output: $retry_dir" >&2
      exit 1
    fi
    if ! mv -- "$RUN_DIR" "$retry_dir" || ! mv -- "$RUN_LOG" "$retry_log"; then
      echo "could not preserve retry output for attempt $attempt" >&2
      exit 1
    fi
    sleep 60
    continue
  fi
  break
done
if ! (set -o noclobber; printf 'done\n' > "$RUN_FINISHED"); then
  echo "refusing to overwrite completion marker: $RUN_FINISHED" >&2
  exit 1
fi
