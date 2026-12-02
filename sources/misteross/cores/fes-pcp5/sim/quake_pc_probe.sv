// Simulation observer for the two locked CL_GetDemoMessage instructions.
// Both U/V slots qualify. A data-store wait may outlast its fetch window.
module quake_pc_probe (
    input logic clk, reset, paged_game, stopped,
    input logic [15:0] cs,
    input logic [31:0] linear_pc, cr0, cr3, cr4,
    input logic [31:0] eip, retired_u, retired_v, host_frame,
    input logic [1:0] retired,
    input logic [127:0] bytes,
    input logic [4:0] count
);
    localparam logic [31:0] Gate = 32'h3aad, Message = 32'h3ba2;
    logic [63:0] cycle = 0;
    logic gate_fetched, message_fetched, prior_stop, context_logged;

    function automatic logic signature(input logic [31:0] address,
                                       input logic [47:0] opcode, input int length);
        logic [31:0] distance;
        distance = address - eip;
        return address >= eip && distance < 16 &&
               distance + length <= 32'(count) &&
               ((48'(bytes >> (8 * distance)) ^ opcode) &
                (length == 6 ? 48'hffffffffffff : 48'h00ffffffffff)) == 0;
    endfunction

    function automatic logic committed(input logic [31:0] address);
        return (retired != 0 && retired_u == address) ||
               (retired == 2 && retired_v == address);
    endfunction

    always_ff @(posedge clk) begin
        cycle <= cycle + 1'b1;
        prior_stop <= stopped && !reset;
        if (!reset && stopped && !prior_stop)
            $display("QUAKE-CPU-STOP cs=%04x eip=%08x linear=%08x cr0=%08x cr3=%08x cr4=%08x count=%0d bytes=%032x",
                     cs,eip,linear_pc,cr0,cr3,cr4,count,bytes);
        if (reset) context_logged <= 0;
        else if (paged_game && !context_logged &&
                 ((gate_fetched && committed(Gate)) || (message_fetched && committed(Message)))) begin
            $display("QUAKE-CONTEXT cs=%04x cr0=%08x cr3=%08x cr4=%08x",cs,cr0,cr3,cr4);
            context_logged <= 1;
        end
        if (reset || !paged_game) begin
            gate_fetched <= 0;
            message_fetched <= 0;
        end else begin
            if (gate_fetched && committed(Gate))
                $display("QUAKE-ANCHOR gate %0d %0d", cycle, host_frame);
            if (message_fetched && committed(Message))
                $display("QUAKE-ANCHOR message %0d %0d", cycle, host_frame);
            gate_fetched <= signature(Gate, 48'h0006c98c1589, 6) ||
                            (gate_fetched && eip == Gate && !committed(Gate));
            message_fetched <= signature(Message, 48'h0000000001b8, 5) ||
                               (message_fetched && eip == Message && !committed(Message));
        end
    end
endmodule

bind pcp5_at_cpu quake_pc_probe original_quake (
    .clk, .reset(reset || cpu_reset), .stopped, .cs, .linear_pc(pc), .cr0, .cr3, .cr4,
    .paged_game(flat_active && cr0[31] && pc == 32'h10000000 + eip),
    .eip, .retired_u(engine.fast.retire_pc0), .retired_v(engine.fast.retire_pc1),
    .retired(retire_count), .host_frame(engine.fast.integer_pipes.gpr[2]), .bytes, .count
);
