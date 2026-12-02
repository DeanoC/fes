// Test bench for the physical PC/AT CPU boundary and original keyboard
// controller; other mapped I/O devices and guest DDR are driven by the host.
module pcp5_boot_probe (
    input wire clk,reset,pair_enable,
    output wire [31:0] fetch_addr, eflags, cr0,
    output wire [15:0] cs,
    output wire flat_active,stopped,mmio_valid,
    output wire [1:0] retire_count,stop_reason,
    input wire [2:0] debug_reg,
    output wire [31:0] debug_data,
    output wire av_read,av_write,
    output wire [27:0] av_address,
    output wire [15:0] av_be,
    output wire [127:0] av_wdata,
    input wire av_wait,av_rvalid,
    input wire [127:0] av_rdata,
    output wire io_valid,io_write,
    output wire [15:0] io_port,
    output wire [7:0] io_wdata,device_data,
    input wire io_ready,
    input wire [7:0] io_rdata
);
    wire kbc=io_port==16'h60 || io_port==16'h64;
    wire a20, cpu_reset, fast_a20, fast_reset;
    wire [7:0] kbc_data, sys_data;
    wire port_a=io_port==16'h92, post=io_port==16'h80;
    wire sys=port_a || post;
    assign device_data=kbc ? kbc_data : sys_data;
    pc386_sysctl sysctl (
        .clk,.reset,.access(io_valid && io_ready),.write(io_write),.select_b(1'b0),
        .select_a(port_a),.select_post(post),.wdata(io_wdata),.rdata(sys_data),
        .pit_out1(1'b0),.pit_out2(1'b0),.pit_gate2(),.speaker_enable(),.port_a_a20(fast_a20),
        .fast_reset,.post_valid(),.post_code()
    );
    pc386_kbc keyboard (
        .clk,.reset,.access(kbc && io_valid && io_ready),.write(io_write),.a2(io_port[2]),
        .wdata(io_wdata),.rdata(kbc_data),.irq1(),.irq12(),.a20,.cpu_reset,
        .keyboard_rows(144'd0),.mouse_valid(1'b0),.mouse_dx(8'd0),.mouse_dy(8'd0),
        .mouse_buttons(2'd0),.mouse_ready()
    );
    pcp5_at_cpu cpu (
        .clk,.reset,.cpu_reset(cpu_reset || fast_reset),.intr(1'b0),.hold(1'b0),.pair_enable,.a20m(!a20 && !fast_a20),.idle(),
        .io_valid,.io_write,.io_port,.io_wdata,.io_ready,.io_rdata((kbc || sys) ? device_data : io_rdata),
        .dma_valid(1'b0),.dma_write(1'b0),.dma_addr(24'd0),.dma_wdata(8'd0),.dma_done(),.dma_rdata(),
        .mmio_valid,.mmio_write(),.mmio_addr(),.mmio_wdata(),.mmio_be(),
        .mmio_ready(1'b0),.mmio_rvalid(1'b0),.mmio_rdata(32'd0),
        .av_address,.av_read,.av_write,.av_be,.av_wdata,.av_wait,.av_rvalid,.av_rdata,
        .pc(fetch_addr),.eip(),.cr0,.eflags,.cs,.debug_reg,.debug_data,.stopped,.flat_active,.stop_reason,.retire_count
    );
endmodule
