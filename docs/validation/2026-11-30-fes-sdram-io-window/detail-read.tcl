# Diagnostic: run with quartus_sta -t in the retained fit's project directory; reports land there.
package require ::quartus::project
package require ::quartus::sta
project_open top
create_timing_netlist
read_sdc
set memory [get_clocks {ram_clock|*general[0].gpll~PLL_OUTPUT_COUNTER|divclk}]
create_generated_clock -name sdram_clk -source [get_clock_info -targets $memory] -master_clock $memory -divide_by 1 -invert [get_ports SDRAM_CLK]
set dq [get_ports {SDRAM_DQ[2]}]
set cap [get_registers {*|dq_capture[2]}]
set_input_delay -clock sdram_clk -max 6.0 $dq
set_input_delay -clock sdram_clk -min 2.5 $dq
set_multicycle_path -setup -end -from $dq -to $cap 2
derive_clock_uncertainty
update_timing_netlist
set_operating_conditions 7_slow_1100mv_100c
update_timing_netlist
report_timing -setup -from $dq -to $cap -npaths 1 -detail full_path -file detail-read-setup.rpt
report_timing -hold -from $dq -to $cap -npaths 1 -detail full_path -file detail-read-hold.rpt
project_close
