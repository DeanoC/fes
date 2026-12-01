#!/bin/bash
# wait-run.sh: PC/XT tier 1 closure claim (smoke + conformance + operator hold) once Kit D25 is FREE; one dir per attempt.
R=/data/claude-pcxt-closure; H=af9d79f79b9d82ddd5d44f9a8c8acb04b43d7374; B=$R/b
for attempt in $(seq 1 60); do
  until awk "/^## /{l=\$0} END{exit !(l ~ /KIT D25 FREE \\(baseline verified\\)/)}" /home/deano/kit-status/de25-TRWU8J8G-STATUS.md; do sleep 30; done
  D=$R/claim-${CLAIM_TAG:-b}$attempt; mkdir -p $D; echo $D > $R/current
  XT_HOLD_DRIVER=$R/kit/xt_drv.py XT_HOLD_CAP=14400 "$R/kit/hil-pcxt-closure.sh" D25 pcxt-t1-closure "$H" "$B" "$D" > "$D.log" 2>&1
  if [ "$(cat "$D/verdict" 2>/dev/null)" = NOTSTARTED ] && grep -q "lock busy\|is not FREE" "$D.log"; then sleep 60; continue; fi
  break
done
echo done > "$R/claim.finished"
