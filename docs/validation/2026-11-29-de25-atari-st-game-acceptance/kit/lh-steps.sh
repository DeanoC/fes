#!/bin/bash
# lh-steps.sh HHHH: lh-sweep.sh for one _hz_200 value, with a Hatari screenshot 4 s after each script line
# (step-NN.png), to compare the status line (score/moves) command by command with the kit recording.
W=/data/de25-st-t1/steps; P=/data/de25-st-t1/private; TOSDIR=/data/de25-st-t1/sweep-tos
H=$1; D=$W/$H; [ -e $D ] && { echo "$D exists"; exit 1; }; mkdir -p $D; cp $P/lurking.st $D/disk.st
{ echo 'm $4ba-$4be'; echo "w \$4ba \$00 \$00 \$${H:0:2} \$${H:2:2}"; echo 'm $4ba-$4be'; } > $D/hit.ini
echo 'b pc = $fc1c76 :trace :file /w/hit.ini' > $D/bp.ini
N=de25st-$H
docker run -d --name $N -u $(id -u):$(id -g) -v $D:/w -v $TOSDIR:/t:ro -w /w -e SDL_VIDEODRIVER=dummy -e SDL_AUDIODRIVER=dummy st1528-conv \
  hatari --machine st --memsize 0 --cpuclock 8 --cpulevel 0 --compatible on --tos /t/tos.img --patch-tos off --fast-boot off \
  --disk-a /w/disk.st --drive-b off --protect-floppy off --fastfdc off --monitor rgb --tos-res low --sound 48000 --confirm-quit off \
  --cmd-fifo /w/fifo --statusbar off --drive-led off --auto 'A:\LURKING.PRG' --parse /w/bp.ini > /dev/null
for i in $(seq 50); do [ -p $D/fifo ] && break; sleep 0.2; done
F=$D/fifo
ty(){ t="$1"; for ((i=0;i<${#t};i++)); do c="${t:$i:1}"; [ "$c" = " " ] && c=57; echo "hatari-event keypress $c" > $F; sleep 0.2; done; echo "hatari-event keypress 28" > $F; sleep 0.3; }
sleep 30; echo "hatari-event keypress 57" > $F; sleep 2; k=0
while IFS= read -r c; do k=$((k+1)); if [ "$c" = "<SPACE>" ]; then echo "hatari-event keypress 57" > $F; else ty "$c"; fi; sleep 4
  echo "hatari-debug screenshot /w/step-$(printf %02d $k).png" > $F; sleep 1; done < /data/de25-st-t1/kit/lh-script.txt
sleep 4; echo "hatari-shortcut quit" > $F; sleep 4
docker logs $N > $D/dbg.log 2>&1; docker container rm --force $N > /dev/null; echo done
