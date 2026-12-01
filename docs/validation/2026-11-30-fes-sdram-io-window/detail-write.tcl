# Diagnostic: run with quartus_sta -t in the retained fit's project directory; reports land there.
package require ::quartus::project
package require ::quartus::sta
project_open top
create_timing_netlist
read_sdc
set memory [get_clocks {ram_clock|*general[0].gpll~PLL_OUTPUT_COUNTER|divclk}]
create_generated_clock -name sdram_clk -source [get_clock_info -targets $memory] -master_clock $memory -divide_by 1 -invert [get_ports SDRAM_CLK]
set dq [get_ports {SDRAM_DQ[11]}]
set_output_delay -clock sdram_clk -max 1.5 $dq
set_output_delay -clock sdram_clk -min -0.8 $dq
derive_clock_uncertainty
update_timing_netlist
set_operating_conditions 7_slow_1100mv_100c
update_timing_netlist
report_timing -setup -from [get_registers {*|dq_out_p[11]}] -to $dq -npaths 1 -detail full_path -file detail-write-setup.rpt
report_timing -hold -from [get_registers {*|dq_out_p[11]}] -to $dq -npaths 1 -detail full_path -file detail-write-hold.rpt
project_close
