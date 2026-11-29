#!/bin/bash
# case-lh.sh RUN FIRST LAST: The Lurking Horror (keyboard, disk save) inside a hold through lhrun.py: session 1 plays
# the fixed script to SAVE FES1528; sessions 2 and 3 Stop, relaunch, RESTORE and play on. Recording RUN-lh-play.
R=$1; A=${2:-1}; B=${3:-3}; cd /data/de25-st-t1/kit; O=runs/$R
note(){ echo "$(date +%T) $*" | tee -a $O/notes.txt; }
G=$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["entries"]["lurking"]["game_id"])' $O/gids.json)
T0=$(date +%s); ./vrec.sh $R $R-lh-play$A 2400 > /dev/null 2>&1 & VP=$!; for i in $(seq 30); do [ $(stat -c %Y runs/$R/live.png 2>/dev/null || echo 0) -gt $T0 ] && break; sleep 1; done
./cmd.py $O "{\"op\":\"audio_start\",\"name\":\"$R-lh-audio$A\",\"s\":2400}" > /dev/null
note lh sessions $A-$B start; python3 lhrun.py $R $G $A $B; note lh sessions $A-$B end rc=$?
./cmd.py $O '{"op":"audio_stop"}' > /dev/null; kill $VP; wait $VP 2>/dev/null; sleep 2; note lh recorder stopped
