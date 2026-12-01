#!/bin/bash
# hold-cases.sh: when the claim opens its hold, run every closure case inside it, then quit the driver.
R=/data/claude-pcxt-closure
until [ -e $R/current ] && [ -e "$(cat $R/current)/HOLD-READY" ]; do [ -e $R/claim.finished ] && exit 0; sleep 10; done
D=$(cat $R/current); sleep 5
$R/kit/cases.py $D/hold setup com para1 para2 cat1 cat2 rogue1 rogue2 rogues mem40 > $D/hold-cases.log 2>&1
echo "cases rc=$?" >> $D/hold-cases.log
$R/kit/cases.py $D/hold quit >> $D/hold-cases.log 2>&1
