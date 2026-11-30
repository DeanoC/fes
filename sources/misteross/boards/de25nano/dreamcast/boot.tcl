# Source inside System Console, after linking the programmed diagnostic design.
namespace eval de25dreamcast {}

proc de25dreamcast::words {path} {
    set channel [open $path rb]
    try {set data [read $channel]} finally {close $channel}
    if {[string length $data] % 4} {error "image is not word-aligned: $path"}
    binary scan $data iu* result
    return $result
}

proc de25dreamcast::read_word {master address} {
    set result [master_read_32 $master $address 1]
    if {[llength $result] != 1} {error "short JTAG read at [format 0x%08x $address]"}
    return [expr {[lindex $result 0] & 0xffffffff}]
}

proc de25dreamcast::stage {master base words} {
    set count [llength $words]
    for {set offset 0} {$offset < $count} {incr offset 256} {
        set address [expr {$base + 4 * $offset}]
        set chunk [lrange $words $offset [expr {$offset + 255}]]
        master_write_32 $master $address $chunk
        set readback [master_read_32 $master $address [llength $chunk]]
        if {[lmap value $readback {expr {$value & 0xffffffff}}] ne $chunk} {
            error "firmware readback mismatch at [format 0x%08x $address]"
        }
    }
}

proc de25dreamcast::await_word {master address expected timeout_ms} {
    set deadline [expr {[clock milliseconds] + $timeout_ms}]
    while {1} {
        set status [read_word $master 4]
        if {$status & 4} {error "LPDDR4 transaction fault"}
        set actual [read_word $master $address]
        if {$actual == $expected} {return}
        if {[clock milliseconds] >= $deadline} {
            error [format "timeout at 0x%08x: got 0x%08x, expected 0x%08x" $address $actual $expected]
        }
        after 25
    }
}

proc de25dreamcast::readback {service rom_path flash_path} {
    set rom [words $rom_path]
    set flash [words $flash_path]
    if {[llength $rom] == 0 || [llength $rom] > 524288 || [llength $flash] != 32768} {
        error "expected a ROM of up to 2 MiB and exactly 128 KiB of flash"
    }
    set master [claim_service master $service de25dreamcast]
    try {
        if {[read_word $master 0] != 0x44434c31} {error "Dreamcast loader ID mismatch"}
        await_word $master 4 1 5000
        stage $master 0x00800000 $rom
        stage $master 0x00a00000 $flash
        stage $master 0x01040000 {0}
        if {[read_word $master 4] != 1} {error "unexpected loader status before launch"}
        master_write_32 $master 8 {0x52554e21}
        await_word $master 4 3 5000
        await_word $master 0x01040000 0x44435244 5000
        return "PASS Dreamcast LPDDR4 readback, guest signature 0x44435244"
    } finally {
        close_service master $master
    }
}
