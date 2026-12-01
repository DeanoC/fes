#!/bin/sh
# Prove fes_sdram's close-page logic unchanged: sequential equivalence of two
# sources in the two close-page area configurations.
#   equiv_close.sh YOSYS GOLD.v GATE.v
set -eu
yosys=$1 gold=$2 gate=$3
de10="-set CLK_PS 7000 -set CAS 3 -set OPEN_ROW 0 -set BANK_LOW 1 -set CS_COUNT 2 -set CS_BROADCAST 0"
de10="$de10 -set DQM_ON_ADDR 1 -set T_RCD_PS 21000 -set T_RP_PS 21000 -set T_RC_PS 63000"
de10="$de10 -set T_RRD_PS 14000 -set T_WR_PS 14000 -set T_RFC_PS 63000 -set T_MRD_PS 14000 -set T_MRD_CK 0"
onechip="-set CLK_PS 10000 -set CAS 2 -set OPEN_ROW 0 -set BANK_LOW 1 -set CS_COUNT 1"
for cfg in de10 onechip; do
    eval params=\$$cfg
    "$yosys" -q -p "read_verilog $gold; chparam $params fes_sdram; hierarchy -top fes_sdram; proc; flatten;
        opt_clean; rename fes_sdram gold; design -stash gold;
        read_verilog $gate; chparam $params fes_sdram; hierarchy -top fes_sdram; proc; flatten;
        opt_clean; rename fes_sdram gate; design -stash gate;
        design -copy-from gold -as gold gold; design -copy-from gate -as gate gate;
        equiv_make gold gate equiv; hierarchy -top equiv; async2sync;
        equiv_simple -seq 5; equiv_induct -seq 5; tee -o equiv-$cfg.txt equiv_status -assert"
    echo "$cfg: $(tail -1 equiv-$cfg.txt)"
done
