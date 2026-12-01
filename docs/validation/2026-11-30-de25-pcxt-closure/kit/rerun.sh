#!/bin/bash
# rerun.sh: stop the first case runner (hold-cases.sh 4071836, cases.py 4104722, both started by this session), then rerun
# Alley Cat with 1.5 s N/K holds and the remaining cases in the same hold, then quit the driver.
kill 4071836 4104722; sleep 3
D=/data/claude-pcxt-closure/claim-b1
/data/claude-pcxt-closure/kit/cmd.py $D/hold '{"op":"stop"}' > /dev/null
/data/claude-pcxt-closure/kit/cases.py $D/hold cat3 cat4 rogue1 rogue2 rogues mem40 >> $D/hold-cases.log 2>&1
echo "rerun cases rc=$?" >> $D/hold-cases.log
/data/claude-pcxt-closure/kit/cases.py $D/hold quit >> $D/hold-cases.log 2>&1
