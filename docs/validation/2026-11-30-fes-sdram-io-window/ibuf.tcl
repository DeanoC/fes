# Diagnostic: DQ input-buffer cell delays at every corner, run in the retained fit's project directory.
package require ::quartus::project
package require ::quartus::sta
project_open top
create_timing_netlist
read_sdc
set memory [get_clocks {ram_clock|*general[0].gpll~PLL_OUTPUT_COUNTER|divclk}]
create_generated_clock -name sdram_clk -source [get_clock_info -targets $memory] -master_clock $memory -divide_by 1 -invert [get_ports SDRAM_CLK]
set dq [get_ports {SDRAM_DQ[*]}]
set_input_delay -clock sdram_clk -max 6.0 $dq
set_input_delay -clock sdram_clk -min 2.5 $dq
update_timing_netlist
foreach corner [get_available_operating_conditions] {
    set_operating_conditions $corner
    update_timing_netlist
    foreach kind {setup hold} {
        report_timing -$kind -from $dq -to [get_registers {*|dq_capture[*]}] -npaths 16 -pairs_only -detail full_path -file "ibuf-$corner-$kind.rpt"
    }
}
project_close
