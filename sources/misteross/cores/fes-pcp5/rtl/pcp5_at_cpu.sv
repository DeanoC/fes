// SPDX-License-Identifier: MIT
// DE25 guest CPU boundary. Byte I/O uses the AT board's held-request /
// acknowledge interface. A CPU reset drains accepted memory requests; the
// board I/O bridge discards its own orphaned responses. The separate bus
// reset marks a drained or reset external Avalon response epoch.
module pcp5_at_cpu #(parameter bit EMS = 0) (
    input logic clk, reset, cpu_reset, hold, pair_enable, a20m, intr,
    output logic idle,
    output logic io_valid, io_write,
    output logic [15:0] io_port,
    output logic [7:0] io_wdata,
    input logic io_ready,
    input logic [7:0] io_rdata,
    input logic dma_valid, dma_write,
    input logic [23:0] dma_addr,
    input logic [7:0] dma_wdata,
    output logic dma_done,
    output logic [7:0] dma_rdata,
    output logic mmio_valid, mmio_write,
    output logic [17:0] mmio_addr,
    output logic [31:0] mmio_wdata,
    output logic [3:0] mmio_be,
    input logic mmio_ready, mmio_rvalid,
    input logic [31:0] mmio_rdata,
    output logic [27:0] av_address,
    output logic av_read, av_write,
    output logic [15:0] av_be,
    output logic [127:0] av_wdata,
    input logic av_wait, av_rvalid,
    input logic [127:0] av_rdata,
    input logic [2:0] debug_reg,
    output logic [31:0] pc, eip, cr0, eflags, debug_data,
    output logic [15:0] cs,
    output logic stopped, flat_active,
    output logic [1:0] stop_reason, retire_count
);
    logic [127:0] bytes;
    logic [4:0] count;
    logic fetch_mmio, cpu_valid, cpu_write, cpu_ready, exec_stopped;
    logic [31:0] cpu_addr, cpu_rdata, cpu_wdata;
    logic [3:0] cpu_be;
    logic [1:0] exec_reason;
    logic boundary, cpu_inflight, io_inflight, interrupt_stop;
    wire interrupt_boundary = intr && eflags[9] && boundary && !cpu_inflight && !io_inflight;
    // Until IDT entry is implemented, stop before the next instruction.
    // Complete any accepted memory/I/O or multicycle instruction first.
    always_ff @(posedge clk) begin
        if (reset || cpu_reset) begin
            interrupt_stop <= 0;
            io_inflight <= 0;
        end else begin
            if (interrupt_boundary) interrupt_stop <= 1;
            io_inflight <= io_valid && !io_ready;
        end
    end
    assign stopped = fetch_mmio || interrupt_boundary || interrupt_stop || exec_stopped;
    assign stop_reason = interrupt_boundary || interrupt_stop ? 2'd3 : fetch_mmio ? 2'd1 : exec_reason;
    pcp5_system_exec engine (
        .clk,.reset(reset || cpu_reset),.pair_enable(pair_enable && !a20m),.fetch_addr(pc),.eip,.insn_bytes(bytes),
        .insn_count(interrupt_stop || interrupt_boundary ? 5'd0 : count),.mem_valid(cpu_valid),.mem_write(cpu_write),
        .mem_addr(cpu_addr),.mem_wdata(cpu_wdata),.mem_be(cpu_be),
        .mem_ready(cpu_ready),.mem_fault(1'b0),.mem_rdata(cpu_rdata),
        .io_valid,.io_write,.io_port,.io_wdata,.io_ready,.io_rdata,
        .stopped(exec_stopped),.flat_active,.boundary,.stop_reason(exec_reason),.retire_count,
        .debug_reg,.debug_data,.eflags,.cs,.cr0
    );
    pcp5_at_memory #(.EMS(EMS)) memory (
        .clk,.reset(reset || (cpu_reset && idle)),.hold(hold || cpu_reset),.a20m,.idle,.cpu_inflight,.pc,.insn_bytes(bytes),.insn_count(count),
        .fetch_mmio,.cpu_valid,.cpu_write,.cpu_addr,.cpu_wdata,.cpu_be,.cpu_ready,.cpu_rdata,
        .dma_valid,.dma_write,.dma_addr,.dma_wdata,.dma_done,.dma_rdata,
        .mmio_valid,.mmio_write,.mmio_addr,.mmio_wdata,.mmio_be,.mmio_ready,.mmio_rvalid,.mmio_rdata,
        .av_address,.av_read,.av_write,.av_be,.av_wdata,.av_wait,.av_rvalid,.av_rdata
    );
endmodule
