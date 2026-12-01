set_input_delay -clock {ram_clock.clocks[0]} -clock_fall -max 3.904 [get_ports {SDRAM_DQ[*]}]
set_input_delay -clock {ram_clock.clocks[0]} -clock_fall -min -0.164 [get_ports {SDRAM_DQ[*]}]
