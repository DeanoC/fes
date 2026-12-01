set_input_delay -clock {ram_clock.clocks[0]} -clock_fall -max 7.143 [get_ports {SDRAM_DQ[*]}]
set_input_delay -clock {ram_clock.clocks[0]} -clock_fall -min -5.706 [get_ports {SDRAM_DQ[*]}]
