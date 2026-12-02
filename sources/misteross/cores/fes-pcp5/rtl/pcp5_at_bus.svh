// SPDX-License-Identifier: MIT
// Connections to the lean AT motherboard, including the remapped BIOS
// ROM and the three-port DE25 DDR window. Stop at an enabled external
// interrupt until the core can enter and return from a real x86 interrupt.
// These imported motherboard parameters selected the old CPU and governor.
wire unused_legacy_cpu_options = ^{GOV_N,GOV_D,I486,ATTR_UPPER};
wire [1:0] p5_retired, p5_reason;
wire [15:0] p5_cs;
wire [31:0] p5_flags;
wire [7:0] p5_out;
wire p5_stop;
assign cpu_stopped = p5_stop;
assign cpu_retire = |p5_retired;
assign cpu_sel = {64'd0,p5_cs,16'd0};
assign cpu_ddr_burstcount = 8'd1;
assign cpu_mmio_address[fes_i386_pkg::PA-3:18] = '0;
assign cpu_io_size = 2'd0;
assign cpu_io_wdata = {24'd0,p5_out};
assign cpu_halt = 1'b0;
assign gov_hold = 1'b0;
assign cpu_shutdown = 1'b0;
assign cpu_inta_req = 1'b0;
assign cpu_vector = 8'd0;
assign x87_irq13 = 1'b0;
assign flush_done = flush_request && cpu_mem_idle && rom_idle;

pcp5_at_cpu #(.EMS(EMS_PAGES != 0)) cpu (
    .clk,.reset(p0_reset),.cpu_reset,.hold(exec_reset || flush_request),.pair_enable(1'b1),.a20m,.intr,
    .idle(cpu_mem_idle),.pc(),.eip(cpu_eip),.cs(p5_cs),.eflags(p5_flags),.cr0(),.flat_active(),
    .debug_reg(3'd0),.debug_data(),.retire_count(p5_retired),.stopped(p5_stop),.stop_reason(p5_reason),
    .io_valid(cpu_io_req),.io_write(cpu_io_write),.io_port(cpu_io_port),.io_wdata(p5_out),
    .io_ready(io_ack),.io_rdata(io_result[7:0]),
    .dma_valid,.dma_write,.dma_addr(dma_address),.dma_wdata,.dma_done,.dma_rdata,
    .mmio_valid(mem_valid),.mmio_write(mem_write),.mmio_addr(cpu_mmio_address[17:0]),
    .mmio_wdata(mem_wdata),.mmio_be(mem_byteenable),.mmio_ready(mem_ready),
    .mmio_rvalid(mem_rvalid),.mmio_rdata(mem_rdata),
    .av_address(cpu_ddr_address),.av_read(cpu_ddr_read),.av_write(cpu_ddr_write),
    .av_be(cpu_ddr_byteenable),.av_wdata(cpu_ddr_writedata),.av_wait(cpu_ddr_waitrequest),
    .av_rvalid(cpu_ddr_readdatavalid),.av_rdata(cpu_ddr_readdata)
);
