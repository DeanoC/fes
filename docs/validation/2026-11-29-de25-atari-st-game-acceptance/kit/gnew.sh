#!/bin/bash
# gnew.sh RUN TAG: Stop, library relaunch, open GOMOKU.PRG from the desktop (select + File > Open), play to the result.
R=$1; T=$2; cd /data/de25-st-t1/kit
./c.py $R '{"op":"stop"}' "{\"op\":\"launch\",\"game_id\":\"$(cat runs/$R/game_id)\"}" '{"op":"sleep","s":30}' | cut -c1-120
./goto.py 163 107 133 90 click; ./goto.py 133 90 88 6; sleep 0.6; ./goto.py 88 6 88 17 click; sleep 15
cp runs/$R/live.png runs/$R/fr/$R-$T-start.png
./goto.py 88 17 290 150; echo '[290, 150]' > runs/$R/pointer.json
timeout 900 ./gomoku.py $R 90; sleep 2; cp runs/$R/live.png runs/$R/fr/$R-$T-end.png; tail -1 runs/$R/gomoku.log; date +%T
