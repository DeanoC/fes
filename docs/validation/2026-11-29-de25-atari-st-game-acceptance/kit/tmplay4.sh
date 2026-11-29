#!/bin/bash
# tmplay4.sh RUN SECONDS TAG: tmplay3.sh with the title found by the blue TERRAMEX logo (b>200, r<140 at 400,250 and 455,250 of the 960x540 live.png), not grey at 200,450 (darker on DE25).
R=$1; T=$2; G=$3; F=runs/$R/fr; end=$(( $(date +%s) + T )); i=0; play=0; restarts=0
while [ $(date +%s) -lt $end ]; do
  i=$((i+1)); n=$G$(printf %03d $i); cp runs/$R/live.png $F/$n.png
  px=$(ffmpeg -loglevel error -i $F/$n.png -vf "crop=1:1:455:250" -f rawvideo -pix_fmt rgb24 - | od -An -tu1 | tr -s ' ')
  set -- $px
  q=$(ffmpeg -loglevel error -i $F/$n.png -vf "crop=1:1:400:250" -f rawvideo -pix_fmt rgb24 - | od -An -tu1 | tr -s " "); set -- $q $px
  if [ "${3:-0}" -gt 200 ] && [ "${1:-255}" -lt 140 ] && [ "${6:-0}" -gt 200 ] && [ "${4:-255}" -lt 140 ]; then
    restarts=$((restarts+1)); echo "$(date +%T) $n title (px $px) -> restart $restarts"
    python3 c.py $R '{"op":"joy","b":"left","hold":3}' '{"op":"joy","b":"up","hold":3}' '{"op":"joy","b":"right","hold":0.8}' '{"op":"joy","b":"fire","hold":0.3}' '{"op":"sleep","s":8}' > /dev/null
  else
    play=$((play+1)); echo "$(date +%T) $n play (px $px)"
    python3 c.py $R '{"op":"joy","b":"right","hold":1.2}' '{"op":"sleep","s":0.5}' '{"op":"joy","b":"up","hold":0.3}' '{"op":"joy","b":"right","hold":1.5}' '{"op":"joy","b":"fire","hold":0.2}' '{"op":"sleep","s":1}' '{"op":"joy","b":"left","hold":0.8}' '{"op":"joy","b":"right","hold":2.0}' '{"op":"sleep","s":2}' '{"op":"joy","b":"down","hold":0.3}' '{"op":"joy","b":"right","hold":1.5}' '{"op":"sleep","s":2}' > /dev/null
  fi
done; echo "bursts play=$play restarts=$restarts"
