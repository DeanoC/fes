#!/bin/bash
# vrec.sh RUN NAME SECONDS [KIT]: record that kit's HDMI (640x360 h264) and keep runs/RUN/live.png (960x540) updated twice a second.
O=/data/de25-st-t1/kit/runs/$1
V=/dev/v4l/by-id/fes-ms2109-hil
exec timeout -k 5 $(( $3 + 30 )) ffmpeg -loglevel error -y -f v4l2 -i $V -t $3 -filter_complex 'split=2[a][b];[a]scale=640:360[v];[b]fps=2,scale=960:540[l]' -map '[v]' -c:v libx264 -preset ultrafast -crf 23 $O/$2.mkv -map '[l]' -update 1 -y $O/live.png
