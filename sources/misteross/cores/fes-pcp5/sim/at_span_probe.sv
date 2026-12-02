// SPDX-License-Identifier: MIT
// Observe retirement and x87 state in the production CPU/AT memory path.
module at_span_probe(
    input wire clk, reset, pair_enable,
    output wire [31:0] pc, eflags, debug_data, retire_pc0, retire_pc1,
    output wire [1:0] retire_count, stop_reason,
    output wire stopped, flat_active, fp_busy, mmio_valid, io_valid,
    input wire [2:0] debug_reg,
    output wire [15:0] fp_control, fp_status,
    output wire [7:0] fp_valid,
    output wire [79:0] fp_value,
    output wire av_read,av_write,
    output wire [27:0] av_address,
    output wire [15:0] av_be,
    output wire [127:0] av_wdata,
    input wire av_wait,av_rvalid,
    input wire [127:0] av_rdata
);
    pcp5_boot_probe boot (
        .clk,.reset,.pair_enable,.fetch_addr(pc),.eflags,.cr0(),.cs(),.flat_active,
        .stopped,.mmio_valid,.retire_count,.stop_reason,.debug_reg,.debug_data,
        .mmio_write(),.mmio_ready(),.mmio_rvalid(),.mmio_addr(),.mmio_be(),.mmio_wdata(),.mmio_rdata(),
        .p1_address(),.p1_burstcount(),.p1_read(),.p1_write(),.p1_writedata(),.p1_byteenable(),
        .p1_waitrequest(1'b1),.p1_readdatavalid(1'b0),.p1_readdata(64'd0),
        .av_read,.av_write,.av_address,.av_be,.av_wdata,.av_wait,.av_rvalid,.av_rdata,
        .io_valid,.io_write(),.io_accepted(),.io_port(),.io_size(),.io_wdata(),.device_data(),
        .device_access(),.device_write(),.device_word(),.disk_valid(),.device_port(),.device_wdata(),
        .disk_write(),.disk_address(),.disk_ready(1'b0),.disk_rvalid(1'b0),.disk_rdata(64'd0),
        .disk_sectors(32'd11520),.disk_cylinders(16'd40),.disk_heads(5'd16),.disk_spt(6'd18),
        .io_ready(1'b1),.io_rdata(8'hff)
    );
    assign fp_busy=boot.cpu.engine.fast.fp_busy;
    assign retire_pc0=boot.cpu.engine.fast.retire_pc0;
    assign retire_pc1=boot.cpu.engine.fast.retire_pc1;
    assign fp_control=boot.cpu.engine.fast.fp_control;
    assign fp_status=boot.cpu.engine.fast.fp_status;
    assign fp_valid=boot.cpu.engine.fast.floats.valid;
    assign fp_value=boot.cpu.engine.fast.floats.regs[debug_reg];
endmodule
