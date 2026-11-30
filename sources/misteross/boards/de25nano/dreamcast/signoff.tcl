# Query the fitted reset releases and the one Bank B hard-IP timing exception.
load_package sta
cd [lindex $quartus(args) 0]
set output [lindex $quartus(args) 1]
project_open golden_top
create_timing_netlist
read_sdc
update_timing_netlist

set guest dreamcast_guest
set jtag "$guest|memory|loader_jtag|loader_jtag"
set stream "$jtag|jtag_phy_embedded_in_jtag_master|normal.jtag_dc_streaming"
set chains [dict create \
    fabric {dreamcast_guest|fabric_reset|sync_regs[1]} \
    calibration {dreamcast_guest|calibration_reset|sync_regs[1]} \
    hdmi_config {fes_video_inst|config_reset|sync_regs[1]} \
    jtag_controller "$jtag|rst_controller|alt_rst_sync_uq1|altera_reset_synchronizer_int_chain_out" \
    jtag_fifo "$stream|sink_crosser|alt_rst_req_sync_in_rst|altera_reset_synchronizer_int_chain_out" \
    jtag_clock "$stream|jtag_streaming|clock_sense_reset_n_synchronizer|dreg\[6\]"]
set loads [open [file join $output loads.tsv] w]
dict for {name pattern} $chains {
    set reg [get_registers $pattern]
    if {[get_collection_size $reg] != 1} {error "missing or ambiguous reset release: $name"}
    foreach_in_collection load [get_fanouts $reg] {
        puts $loads [join [list $name [get_node_info -name $reg] [get_node_info -name $load]] "\t"]
    }
}
close $loads

# A fitted copy of the last GD-ROM Holly release stage must keep the original
# stage's inputs and serve only the two CDC FIFOs. Record both nodes by name.
set release_pipe {soc_inst|subsys_periph|gdrom_holly_reset_sync|release_pipe}
set stage "$release_pipe\[4\]"
set replica "$stage~DUPLICATE"
set releases [dict create]
foreach_in_collection reg [get_registers -nowarn "$release_pipe*"] {
    set name [get_node_info -name $reg]
    if {$name eq $stage || $name eq $replica} {
        dict set releases $name $reg
    }
}
set topology [open [file join $output gdrom-release-copy.tsv] w]
if {[dict exists $releases $replica]} {
    dict for {name reg} $releases {
        foreach_in_collection node [get_fanins $reg] {
            puts $topology [join [list $name from [get_node_info -name $node]] "\t"]
        }
        foreach_in_collection node [get_fanouts $reg] {
            puts $topology [join [list $name to [get_node_info -name $node]] "\t"]
        }
    }
}
close $topology

set divider {dreamcast_guest|console|machine|renderer.frame|raster|texture_raster.sampler|perspective_state.DIVIDE_LOAD}
set driver [get_registers $divider]
if {[get_collection_size $driver] != 1} {error "unexpected divider stage register"}
set fanout [open [file join $output divider.tsv] w]
foreach_in_collection load [get_fanouts $driver] {
    puts $fanout [join [list [get_node_info -name $driver] [get_node_info -name $load]] "\t"]
}
close $fanout

proc paths_to_tsv {stream model name kind paths limit} {
    set size [get_collection_size $paths]
    if {$size == 0 || $size >= $limit} {error "empty or truncated $kind coverage for $name at $model"}
    foreach_in_collection path $paths {
        puts $stream [join [list $model $name $kind [get_node_info -name [get_path_info -from $path]] \
            [get_node_info -name [get_path_info -to $path]] [get_path_info -slack $path] \
            [get_clock_info -name [get_path_info -from_clock $path]] \
            [get_clock_info -name [get_path_info -to_clock $path]]] "\t"]
    }
}

set timing [open [file join $output paths.tsv] w]
set corners [get_available_operating_conditions]
if {[get_collection_size $corners] != 4} {error "unexpected timing corners"}
set selector {dreamcast_guest|memory|emif_lpddr4b|emif_qsys_emif_ddr4a_0*arch_0*hmc_core_reg}
foreach_in_collection corner $corners {
    set_operating_conditions $corner
    update_timing_netlist
    set model [get_operating_conditions_info -display_name $corner]
    dict for {name pattern} $chains {
        set reg [get_registers $pattern]
        foreach kind {recovery removal} {
            paths_to_tsv $timing $model $name $kind [get_timing_paths -$kind -from $reg -npaths 4096 -nworst 1] 4096
        }
    }
    set sink [get_registers $selector]
    if {[get_collection_size $sink] != 1} {error "unexpected Bank B hard-IP endpoint"}
    foreach kind {setup hold} {
        paths_to_tsv $timing $model bank_b $kind [get_timing_paths -$kind -to $sink -npaths 64 -nworst 1] 64
    }
}
close $timing
delete_timing_netlist
project_close
