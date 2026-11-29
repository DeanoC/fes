#!/bin/bash
# fes2182-planonce.sh: #2182 — is the variation in plan alone? Plan 4x (fingerprint the
# plan report), then place 4x from one fixed plan snapshot (fingerprint place).
# Shim v2, NPP=1, one CPU, ASLR off: the same controls as fit-detshim2-cpu1.
# Known limits (superseded by fes2182-planonce3.sh): each place copy runs at a
# different path (place-1..4), and shim v2's clock is process-wide. The record
# reports this run as a first try only.
set -u
SRC=/data/projects/fes-de25-pc386/d12/A6-pcxt/signoff/combined/hps/project
D=/data/projects/fes-2182/fit-planonce; L=$D/results.txt
Q=/data/altera_pro/26.3/quartus/bin
SHIM=/data/projects/fes-2182/shim/fes2182_detshim2.so
export LM_LICENSE_FILE=$HOME/.altera.quartus/quartus2_lic.dat QUARTUS_ROOTDIR=/data/altera_pro/26.3/quartus
mkdir -p $D; rm -f $L   # one run per results file
norm(){ grep -v -E '[0-9]{2}:[0-9]{2}:[0-9]{2}|Elapsed|elapsed|CPU|Peak|Memory|took|process ID|Total time' "$1" | sed -E 's/ +/ /g'; }
fresh(){ rm -rf $1; cp -a $SRC $1
  sed -i -E "s/^set_global_assignment -name NUM_PARALLEL_PROCESSORS .*/set_global_assignment -name NUM_PARALLEL_PROCESSORS 1/" $1/golden_top.qsf
  rm -f $1/output_files/golden_top.fit.*; touch -r $SRC/golden_top.qsf $1/golden_top.qsf; }
run(){ local dir=$1 log=$2; shift 2
  (cd $dir && env -i HOME=$HOME PATH=/usr/bin:/bin LANG=C LM_LICENSE_FILE=$LM_LICENSE_FILE QUARTUS_ROOTDIR=$QUARTUS_ROOTDIR \
    LD_PRELOAD=$SHIM taskset -c 3 setarch x86_64 -R $Q/quartus_fit --read_settings_files=on --write_settings_files=off golden_top -c golden_top "$@" > $log 2>&1); }
for i in 1 2 3 4; do
  W=$D/plan-$i; fresh $W; run $W $D/plan-$i.log --plan; rc=$?
  pf=$(norm $W/output_files/golden_top.fit.plan.rpt | md5sum | cut -c1-12)
  echo "plan rep=$i rc=$rc plan=$pf" >> $L
done
for i in 1 2 3 4; do
  W=$D/place-$i; rm -rf $W; cp -a $D/plan-1 $W; rm -f $W/output_files/golden_top.fit.place.rpt
  run $W $D/place-$i.log --place; rc=$?
  fp=$(norm $W/output_files/golden_top.fit.place.rpt | md5sum | cut -c1-12)
  alm=$(grep -m1 'ALMs used in final placement' $W/output_files/golden_top.fit.place.rpt | sed -E 's/ +/ /g')
  echo "place-from-plan-1 rep=$i rc=$rc place=$fp $alm" >> $L
  rm -rf $W/qdb/_compiler 2>/dev/null; true
done
for i in 2 3 4; do rm -rf $D/plan-$i/qdb; done
echo DONE >> $L
