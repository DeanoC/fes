#!/bin/bash
# lh-sweep3.sh HHHH...: lh-sweep.sh typing lh-script-paged.txt, which pages the [MORE] before the third click on more as lhrun.py did on the kit. for each 4-hex-digit _hz_200 value, run Hatari 2.4.1 (520ST, TOS 1.04, as the DE10 corpus
# reference) on a fresh copy of the Lurking Horror disk with a breakpoint on TOS 1.04 XBIOS Random (fc1c76) that
# sets _hz_200 to that value at the game's single call, so the game's seed is the one TOS derives at that tick.
# Types lh-script.txt as the DE10 record's lh-seed.sh does, then copies FES1528.SAV out. Work in /data/de25-st-t1/sweep/H.
W=/data/de25-st-t1/sweep3; P=/data/de25-st-t1/private; TOSDIR=/data/de25-st-t1/sweep-tos  # holds tos.img (TOS 1.04 UK)
for H in "$@"; do
  D=$W/$H; [ -e $D ] && { echo "$H: $D exists, skipped"; continue; }; mkdir -p $D; cp $P/lurking.st $D/disk.st
  { echo 'm $4ba-$4be'; echo "w \$4ba \$00 \$00 \$${H:0:2} \$${H:2:2}"; echo 'm $4ba-$4be'; } > $D/hit.ini
  echo 'b pc = $fc1c76 :trace :file /w/hit.ini' > $D/bp.ini
  N=de25sw3-$H
  docker run -d --name $N -u $(id -u):$(id -g) -v $D:/w -v $TOSDIR:/t:ro -w /w -e SDL_VIDEODRIVER=dummy -e SDL_AUDIODRIVER=dummy st1528-conv \
    hatari --machine st --memsize 0 --cpuclock 8 --cpulevel 0 --compatible on --tos /t/tos.img --patch-tos off --fast-boot off \
    --disk-a /w/disk.st --drive-b off --protect-floppy off --fastfdc off --monitor rgb --tos-res low --sound 48000 --confirm-quit off \
    --cmd-fifo /w/fifo --statusbar off --drive-led off --auto 'A:\LURKING.PRG' --parse /w/bp.ini > /dev/null
  for i in $(seq 50); do [ -p $D/fifo ] && break; sleep 0.2; done
  ( F=$D/fifo
    ty(){ t="$1"; for ((i=0;i<${#t};i++)); do c="${t:$i:1}"; [ "$c" = " " ] && c=57; echo "hatari-event keypress $c" > $F; sleep 0.2; done; echo "hatari-event keypress 28" > $F; sleep 0.3; }
    sleep 30; echo "hatari-event keypress 57" > $F; sleep 2
    while IFS= read -r c; do if [ "$c" = "<SPACE>" ]; then echo "hatari-event keypress 57" > $F; else ty "$c"; fi; sleep 5; done < /data/de25-st-t1/kit/lh-script-paged.txt
    sleep 8; echo "hatari-debug screenshot /w/final.png" > $F; sleep 1; echo "hatari-shortcut quit" > $F; sleep 4
    docker logs $N > $D/dbg.log 2>&1; docker container rm --force $N > /dev/null
    MTOOLS_SKIP_CHECK=1 mcopy -n -i $D/disk.st ::FES1528.SAV $D/FES1528.SAV 2>/dev/null; echo "$H done" ) &
done
wait
