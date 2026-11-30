# Diagnostic: run with quartus_sta -t in the retained fit's project directory; reports land there.
package require ::quartus::project
package require ::quartus::sta
project_open top
create_timing_netlist
read_sdc
set memory [get_clocks {ram_clock|*general[0].gpll~PLL_OUTPUT_COUNTER|divclk}]
create_generated_clock -name sdram_clk -source [get_clock_info -targets $memory] -master_clock $memory -divide_by 1 -invert [get_ports SDRAM_CLK]
set_output_delay -clock sdram_clk -max 1.5 [get_ports {SDRAM_nRAS}]
set_output_delay -clock sdram_clk -min -0.8 [get_ports {SDRAM_nRAS}]
derive_clock_uncertainty
update_timing_netlist
set_operating_conditions 7_slow_1100mv_100c
update_timing_netlist
report_timing -setup -to [get_ports SDRAM_nRAS] -npaths 1 -detail full_path -file detail-nras.rpt
project_close
