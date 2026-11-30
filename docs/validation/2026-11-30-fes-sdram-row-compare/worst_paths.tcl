project_open top
create_timing_netlist -model slow -temperature 100 -voltage 1100
read_sdc
update_timing_netlist
report_timing -setup -npaths 40 -detail summary -panel_name worst -file paths.txt
delete_timing_netlist
project_close
