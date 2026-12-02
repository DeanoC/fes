// SPDX-License-Identifier: MIT
// Integrated flat-RAM execution path with a 128-bit Avalon memory port.
// The lookahead holds consecutive lines; a store or DMA snoop invalidates
// both the resident instruction line and any pending cache refill.
module pcp5_cached_exec (
    input logic clk, reset, pair_enable,
    input logic snoop,
    input logic [27:0] snoop_line,
    output logic [27:0] av_address,
    output logic av_read, av_write,
    output logic [15:0] av_be,
    output logic [127:0] av_wdata,
    input logic av_wait, av_rvalid,
    input logic [127:0] av_rdata,
    output logic [31:0] pc,
    output logic stopped,
    output logic [1:0] stop_reason, retire_count,
    output logic [31:0] retire_pc0, retire_pc1,
    output logic fp_busy
);
    logic [127:0] line_buf [2];
    logic [27:0] line_tag [2];
    logic [1:0] line_valid;
    wire [27:0] head = pc[31:4], ahead = head + 1'b1;
    wire bank = head[0];
    wire have_head = line_valid[bank] && line_tag[bank] == head && !(snoop && snoop_line == head);
    wire have_ahead = line_valid[!bank] && line_tag[!bank] == ahead && !(snoop && snoop_line == ahead);
    wire [27:0] requested_line = have_head ? ahead : head;
    wire [255:0] stream = {line_buf[!bank],line_buf[bank]};
    wire [127:0] window_bytes = 128'(stream >> {pc[3:0],3'b000});
    wire [4:0] window_count = !have_head ? 5'd0 :
                              have_ahead ? 5'd16 : 5'd16 - {1'b0,pc[3:0]};
    logic if_ready, store_pulse;
    logic [127:0] if_data;
    logic [27:0] store_line;
    logic data_valid, data_write, data_ready;
    logic [31:0] data_addr, data_wdata, data_rdata;
    logic [3:0] data_be;
    logic locked;
    logic [127:0] locked_bytes;
    logic [4:0] locked_count;
    always_ff @(posedge clk) begin
        if (reset) begin
            line_valid <= 0;
            locked <= 0;
        end else begin
            if ((!have_head || !have_ahead) && if_ready) begin
                line_valid[requested_line[0]] <= 1;
                line_tag[requested_line[0]] <= requested_line;
                line_buf[requested_line[0]] <= if_data;
            end
            for (int n=0; n<2; n++) begin
                if ((snoop && (line_tag[n] == snoop_line || requested_line == snoop_line) && snoop_line[0] == 1'(n)) ||
                    (store_pulse && (line_tag[n] == store_line || requested_line == store_line) && store_line[0] == 1'(n)))
                    line_valid[n] <= 0;
            end
            // Freeze the decoded instruction group across waits, even if
            // the lookahead completes or the store modifies its own code.
            if (!locked && data_valid && !data_ready) begin
                locked_bytes <= window_bytes;
                locked_count <= window_count;
                locked <= 1;
            end else if (data_ready) locked <= 0;
        end
    end

    pcp5_exec exec (
        .clk,.reset,.pair_enable,.scalar_gpr_we(1'b0),.scalar_flags_we(1'b0),
        .scalar_gpr_addr(3'd0),.scalar_gpr_data(32'd0),.scalar_flags_data(32'd0),.redirect_valid(1'b0),.redirect_pc(32'd0),
        .insn_bytes(locked ? locked_bytes : window_bytes),.insn_count(locked ? locked_count : window_count),
        .pc,.mem_valid(data_valid),.mem_write(data_write),.mem_addr(data_addr),.mem_wdata(data_wdata),
        .mem_be(data_be),.mem_ready(data_ready),.mem_fault(1'b0),.mem_rdata(data_rdata),
        .stopped,.stop_reason,.retire_count,.retire_pc0,.retire_pc1,.eflags(),.debug_reg(3'd0),.debug_data(),
        .fp_busy,.fp_st0_valid(),.fp_st0(),.fp_status(),.fp_control()
    );

    pcp5_ram ram (
        .clk,.reset,.if_valid(!have_head || !have_ahead),.if_line(requested_line),.if_ready,.if_data,
        .d_valid(data_valid),.d_write(data_write),.d_addr(data_addr),.d_wdata(data_wdata),
        .d_be(data_be),.d_ready(data_ready),.d_rdata(data_rdata),
        .snoop,.snoop_line,.store_pulse,.store_line,
        .av_address,.av_read,.av_write,.av_be,.av_wdata,.av_wait,.av_rvalid,.av_rdata
    );
endmodule
