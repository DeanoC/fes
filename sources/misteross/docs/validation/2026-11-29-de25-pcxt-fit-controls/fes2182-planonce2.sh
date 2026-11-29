#!/bin/bash
# fes2182-planonce2.sh: #2182 — plan 4x and place 4x from one plan snapshot, every run at ONE fixed
# path (WORK), under shim v3 (per-thread virtual clock, zero random, frozen /proc stat), NPP=1, one CPU,
# ASLR off. Then 4 full fits under the same controls at the same path.
set -u
SRC=/data/projects/fes-de25-pc386/d12/A6-pcxt/signoff/combined/hps/project
D=/data/projects/fes-2182/fit-planonce2; L=$D/results.txt; WORK=$D/work
Q=/data/altera_pro/26.3/quartus/bin
SHIM=/data/projects/fes-2182/shim/fes2182_detshim3.so
export LM_LICENSE_FILE=$HOME/.altera.quartus/quartus2_lic.dat QUARTUS_ROOTDIR=/data/altera_pro/26.3/quartus
mkdir -p $D; rm -f $L   # one run per results file
norm(){ grep -v -E '[0-9]{2}:[0-9]{2}:[0-9]{2}|Elapsed|elapsed|CPU|Peak|Memory|took|process ID|Total time' "$1" | sed -E 's/ +/ /g'; }
fresh(){ rm -rf $WORK; cp -a $SRC $WORK
  sed -i -E "s/^set_global_assignment -name NUM_PARALLEL_PROCESSORS .*/set_global_assignment -name NUM_PARALLEL_PROCESSORS 1/" $WORK/golden_top.qsf
  rm -f $WORK/output_files/golden_top.fit.*; touch -r $SRC/golden_top.qsf $WORK/golden_top.qsf; }
run(){ local log=$1; shift
  (cd $WORK && env -i HOME=$HOME PATH=/usr/bin:/bin LANG=C LM_LICENSE_FILE=$LM_LICENSE_FILE QUARTUS_ROOTDIR=$QUARTUS_ROOTDIR \
    LD_PRELOAD=$SHIM taskset -c 3 setarch x86_64 -R $Q/quartus_fit --read_settings_files=on --write_settings_files=off golden_top -c golden_top "$@" > $log 2>&1); }
for i in 1 2 3 4; do
  fresh; run $D/plan-$i.log --plan; rc=$?
  pf=$(norm $WORK/output_files/golden_top.fit.plan.rpt | md5sum | cut -c1-12)
  pfs=$(norm $WORK/output_files/golden_top.fit.plan.rpt | sort | md5sum | cut -c1-12)
  echo "plan rep=$i rc=$rc plan=$pf plan_sorted=$pfs" >> $L
  [ $i = 1 ] && { rm -rf $D/snapshot; cp -a $WORK $D/snapshot; }
done
for i in 1 2 3 4; do
  rm -rf $WORK; cp -a $D/snapshot $WORK; rm -f $WORK/output_files/golden_top.fit.place.rpt
  run $D/place-$i.log --place; rc=$?
  fp=$(norm $WORK/output_files/golden_top.fit.place.rpt | md5sum | cut -c1-12)
  alm=$(grep -m1 'ALMs used in final placement' $WORK/output_files/golden_top.fit.place.rpt | sed -E 's/ +/ /g')
  echo "place-from-snapshot rep=$i rc=$rc place=$fp $alm" >> $L
done
for i in 1 2 3 4; do
  fresh; run $D/fit-$i.log; rc=$?
  fp=$(norm $WORK/output_files/golden_top.fit.place.rpt | md5sum | cut -c1-12)
  rt=$(norm $WORK/output_files/golden_top.fit.route.rpt | md5sum | cut -c1-12)
  alm=$(grep -m1 'ALMs used in final placement' $WORK/output_files/golden_top.fit.place.rpt | sed -E 's/ +/ /g')
  echo "full-fit rep=$i rc=$rc place=$fp route=$rt $alm" >> $L
done
echo DONE >> $L
