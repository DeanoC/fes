#!/bin/bash
# case-tm.sh RUN SECONDS: Terramex disk swap inside a hold, two launches: library Play boots disk 1; at the game's
# "insert disk 2" prompt the host's library disk insert puts the disk 2 entry into unit 0 of the running session,
# a key continues, then SECONDS of joystick play (tmplay4.sh). Recording RUN-tm-play, audio RUN-tm-audio.
R=$1; T=${2:-660}; cd /data/de25-st-t1/kit; O=runs/$R; F=$O/fr
note(){ echo "$(date +%T) $*" | tee -a $O/notes.txt; }
snap(){ cp $O/live.png $F/$R-$1.png; }
e(){ python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["entries"][sys.argv[2]][sys.argv[3]])' $O/gids.json $1 $2; }
at(){ until [ $(date +%s) -ge $1 ]; do sleep 1; done; }
./vrec.sh $R $R-tm-play $(( 2 * T + 600 )) > /dev/null 2>&1 & VP=$!; sleep 3
./cmd.py $O "{\"op\":\"audio_start\",\"name\":\"$R-tm-audio\",\"s\":$(( 2 * T + 600 ))}" > /dev/null
for l in 1 2; do
  ./cmd.py $O '{"op":"stop"}' "{\"op\":\"launch\",\"game_id\":\"$(e terramex1 game_id)\"}" > /dev/null; t=$(date +%s); note tm$l launched
  curl -s --noproxy '*' 127.0.0.1:19789/api/v1/session > $O/tm$l-session-before.json
  at $((t+60)); snap tm$l-prompt60; at $((t+100)); snap tm$l-prompt100
  ./cmd.py $O "{\"op\":\"insert\",\"game_id\":\"$(e terramex2 game_id)\",\"media_id\":\"$(e terramex2 media_id)\"}" '{"op":"key","k":"space"}' '{"op":"sleep","s":20}' > $O/tm$l-insert.txt
  curl -s --noproxy '*' 127.0.0.1:19789/api/v1/session > $O/tm$l-session-after.json; snap tm$l-after-swap
  note tm$l play start; bash tmplay4.sh $R $T tm$l > $O/tmplay-$l.log 2>&1; note tm$l play end; tail -1 $O/tmplay-$l.log
done
./cmd.py $O '{"op":"stop"}' '{"op":"audio_stop"}' > /dev/null; kill $VP; wait $VP 2>/dev/null; sleep 2; note tm done
