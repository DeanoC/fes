#!/bin/bash
# blackcount.sh CLAIMDIR [RUN]: #2453 black-frame count (peak luma <= 7) for every captured still (smoke, conformance,
# hold grabs) and every frame of the hold recordings (.mkv). Prints per-file counts and the black stills.
D=$1; H=$(readlink -f /data/de25-st-t1/kit/runs/${2:-n1})
ymax(){ ffmpeg -v error -i "$1" -vf signalstats,metadata=print:key=lavfi.signalstats.YMAX:file=- -f null - 2>/dev/null | awk -F= "/YMAX/{print int(\$2)}"; }
n=0; b=0
while IFS= read -r f; do y=$(ymax "$f" | head -1); n=$((n+1)); if [ -n "$y" ] && [ "$y" -le 7 ]; then b=$((b+1)); echo "BLACK still $f ymax=$y"; fi
done < <(find $D/out $H -name "*.png" -not -name "live.png" | sort)
echo "stills: $b black of $n"
tb=0; tn=0
for v in $(find $H -name "*.mkv" | sort); do
  ys=$(ymax "$v"); c=$(echo "$ys" | grep -c .); k=$(echo "$ys" | awk "\$1<=7" | grep -c .)
  runs=$(echo "$ys" | awk "{if(\$1<=7){r++} else {if(r){print r; r=0}}} END{if(r)print r}" | sort -n | tail -3 | tr "\n" " ")
  echo "video $(basename $v): $k black of $c frames; longest black runs: $runs"; tb=$((tb+k)); tn=$((tn+c))
done
echo "video: $tb black of $tn frames"
