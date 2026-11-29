#!/bin/bash
# runall.sh RUN HOLD OUT: every case in one hold: entries, the timing disk (timing-run.py, the cycle record's
# sttiming.st), Xenon, Gomoku (8 games), Lurking Horror (sessions 1-3), Terramex (two launches), the disk-record
# check, then quit the hold. Quit is the hold's only closing command: stop this script before it gets there if a
# case has to be redone inside the same hold (C2 did that, see c2-finish.sh).
R=$1; H=$2; OUT=$3; cd /data/de25-st-t1/kit; ln -sfn $H runs/$R
note(){ echo "$(date +%T) $*" | tee -a runs/$R/notes.txt; }
python3 setup-entries.py $H $OUT $R > runs/$R/setup.log 2>&1 || { note setup failed; ./cmd.py $H "{\"op\":\"quit\"}"; exit 1; }
python3 timing-run.py $H $OUT de25-$R > runs/$R/timing.log 2>&1 && note timing done || note timing FAILED
./case-xenon.sh $R > runs/$R/case-xenon.log 2>&1
./case-gomoku.sh $R 8 > runs/$R/case-gomoku.log 2>&1
./case-lh.sh $R 1 3 > runs/$R/case-lh.log 2>&1
./case-tm.sh $R 660 > runs/$R/case-tm.log 2>&1
./records.sh $R 240 > runs/$R/records.txt 2>&1
note all cases done
./cmd.py $H "{\"op\":\"quit\"}" > /dev/null
