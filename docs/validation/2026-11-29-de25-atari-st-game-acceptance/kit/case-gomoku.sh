#!/bin/bash
# case-gomoku.sh RUN GAMES: Gomoku and Renju (mouse) inside a hold: each game is Stop, library relaunch, open
# GOMOKU.PRG from the desktop and play White to the result (gnew.sh / gomoku.py). Recording RUN-g-play, audio RUN-g-audio.
R=$1; N=${2:-8}; cd /data/de25-st-t1/kit; O=runs/$R
note(){ echo "$(date +%T) $*" | tee -a $O/notes.txt; }
python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["entries"]["gomoku"]["game_id"])' $O/gids.json > $O/game_id
T0=$(date +%s); ./vrec.sh $R $R-g-play 3000 > /dev/null 2>&1 & VP=$!; for i in $(seq 30); do [ $(stat -c %Y runs/$R/live.png 2>/dev/null || echo 0) -gt $T0 ] && break; sleep 1; done
./cmd.py $O "{\"op\":\"audio_start\",\"name\":\"$R-g-audio\",\"s\":3000}" > /dev/null
for n in $(seq 1 $N); do note gomoku launch $n; ./gnew.sh $R gomoku$n 2>&1 | tail -2; done
./cmd.py $O '{"op":"stop"}' '{"op":"audio_stop"}' > /dev/null; kill $VP; wait $VP 2>/dev/null; note gomoku done
