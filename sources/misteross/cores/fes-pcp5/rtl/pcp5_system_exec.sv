// SPDX-License-Identifier: MIT
// Start at the PC reset vector. The scalar sequencer and the 32-bit fast path
// use a single architectural integer register file and EFLAGS. A transfer of
// ownership occurs after the code/data/stack descriptors have been checked.
module pcp5_system_exec (
    input logic clk, reset, pair_enable,
    input logic irq_enter,
    input logic [7:0] irq_vector,
    output logic irq_shadow, protected_irq_enable,
    output logic [7:0] last_vector,
    output logic [31:0] fetch_addr, eip,
    input logic [127:0] insn_bytes,
    input logic [4:0] insn_count,
    output logic [4:0] fetch_required,
    output logic mem_valid, mem_write, mem_lock,
    output logic [31:0] mem_addr, mem_wdata,
    output logic [3:0] mem_be, mem_span,
    input logic mem_ready, mem_fault,
    input logic [31:0] mem_rdata,
    output logic io_valid, io_write,
    output logic [15:0] io_port,
    output logic [1:0] io_size,
    output logic [31:0] io_wdata,
    input logic io_ready,
    input logic [31:0] io_rdata,
    output logic stopped, flat_active, boundary,
    output logic [1:0] stop_reason, retire_count,
    input logic [2:0] debug_reg,
    output logic [31:0] debug_data, eflags,
    output logic [15:0] cs,
    output logic [31:0] cr0
);
    logic [31:0] boot_fetch, boot_ip, handoff_pc, flat_fetch;
    logic handoff, boot_stop, boot_retire, flat_stop, boot_boundary, fast_fp_busy, wide_operand_active;
    logic [1:0] boot_reason, flat_reason, flat_retire;
    logic gpr_we, flags_we;
    logic [2:0] write_reg, read_a, read_b;
    logic [31:0] write_data, write_flags, operand_a, operand_b;
    logic flat_mem, flat_store, boot_mem, boot_store;
    logic [31:0] flat_addr, boot_addr, flat_wdata, boot_wdata;
    logic [3:0] flat_be, flat_span, boot_be;
    assign mem_span = flat_active ? flat_span : 4'd0;
    logic boot_shadow, flat_shadow, flat_stopped;
    // Keep decode and address generation in U/V. A system instruction the
    // scalar sequencer implements may reclaim the shared register file after
    // U stops at that instruction. Drain older x87 status before reclaim.
    wire [7:0] first_opcode = insn_bytes[7:0];
    wire [7:0] port_opcode = first_opcode==8'h66 ? insn_bytes[15:8] : first_opcode;
    wire port_head = (insn_count >= (first_opcode==8'h66 ? 5'd2 : 5'd1)) &&
                     (port_opcode[7:2] inside {6'h39,6'h3b});
    wire system_head = port_head || (insn_count != 0 && (insn_bytes[7:0] inside {8'hfa,8'hfb,8'hcd,8'hcf})) ||
                       (insn_count >= 2 && insn_bytes[7:0] == 8'h0f &&
                        (insn_bytes[15:8] inside {8'h01,8'h20,8'h22}));
    logic stopped_system_head;
    always_ff @(posedge clk) begin
        if (reset || !flat_active) stopped_system_head <= 0;
        else if (!flat_stop) stopped_system_head <= system_head;
    end
    wire awaiting_scalar = flat_active && flat_stop && flat_reason == 1 && stopped_system_head;
    wire reclaim = (awaiting_scalar && !fast_fp_busy) || (flat_active && irq_enter);
    always_ff @(posedge clk) begin
        if (reset || reclaim) flat_active <= 0;
        else if (handoff) flat_active <= 1;
    end
    always_ff @(posedge clk) begin
        if (reset) begin flat_shadow<=0; flat_stopped<=0; end
        else if (flat_active) begin
            if (flat_retire!=0) flat_shadow<=0;
            if (flat_stop) flat_stopped<=1;
        end else begin
            flat_stopped<=0;
            if (handoff) flat_shadow<=boot_shadow;
        end
    end
    assign irq_shadow = flat_active ? flat_shadow && flat_retire==0 : boot_shadow;
    assign boundary = flat_active ? !flat_stopped && !stopped_system_head && !wide_operand_active && !fast_fp_busy : boot_boundary;
    logic [4:0] flat_need, boot_need;
    assign fetch_required = flat_active ? flat_need : boot_need;
    assign fetch_addr = flat_active ? flat_fetch : boot_fetch;
    assign eip = flat_active ? flat_fetch : boot_ip;
    assign mem_valid = flat_active ? flat_mem : boot_mem;
    assign mem_write = flat_active ? flat_store : boot_store;
    assign mem_addr = flat_active ? flat_addr : boot_addr;
    assign mem_wdata = flat_active ? flat_wdata : boot_wdata;
    assign mem_be = flat_active ? flat_be : boot_be;
    assign stopped = flat_active ? flat_stop && !awaiting_scalar : boot_stop;
    assign stop_reason = flat_active ? flat_reason : boot_reason;
    assign retire_count = flat_active ? flat_retire : {1'b0,boot_retire};

    // Firmware runs on the slow sequencer. Latch its aligned instruction
    // before decode: the first executable P5 fit put fetch alignment,
    // scalar execution and the next architectural IP on one critical path.
    // A change of the live byte count marks a fill, invalidation or address
    // remap at this PC. A growing window preserves the registered prefix.
    // The fetch window already locks a pending memory access. I/O has its
    // own ready handshake, so retain the decoded packet across an I/O wait.
    logic [127:0] boot_bytes;
    logic [4:0] boot_count;
    logic [31:0] packet_pc;
    logic packet_valid, io_held;
    wire matching_packet = packet_valid && packet_pc == boot_fetch;
    always_ff @(posedge clk) begin
        if (reset || flat_active) begin
            packet_valid <= 0;
            io_held <= 0;
        end else begin
            io_held <= io_valid && !io_ready;
            if (!matching_packet || boot_retire || (boot_boundary && !io_held && insn_count != boot_count)) begin
                packet_valid <= insn_count != 0;
                packet_pc <= boot_fetch;
                boot_count <= insn_count;
                boot_bytes <= insn_bytes;
            end
        end
    end
    wire [4:0] scalar_count = matching_packet && !boot_retire && (io_held || insn_count >= boot_count) ? boot_count : 5'd0;
    pcp5_boot16 scalar (
        .clk,.reset,.irq_enter,.irq_vector,.protected_irq_enable,.reclaim,.reclaim_ip(flat_fetch),.reclaim_shadow(flat_shadow),.irq_shadow(boot_shadow),.last_vector,.fetch_addr(boot_fetch),.insn_bytes(boot_bytes),.insn_count(scalar_count),.fetch_required(boot_need),.reg_a(read_a),.reg_b(read_b),
        .data_a(operand_a),.data_b(operand_b),.eflags,.scalar_gpr_we(gpr_we),.scalar_flags_we(flags_we),
        .scalar_gpr_addr(write_reg),.scalar_gpr_data(write_data),.scalar_flags_data(write_flags),
        .mem_valid(boot_mem),.mem_write(boot_store),.mem_lock,.mem_be(boot_be),.mem_addr(boot_addr),.mem_wdata(boot_wdata),
        .mem_ready,.mem_fault,.mem_rdata,.io_valid,.io_write,.io_port,.io_size,.io_wdata,.io_ready,.io_rdata,
        .stopped(boot_stop),.boundary(boot_boundary),.stop_reason(boot_reason),.retired(boot_retire),.handoff,.flat_pc(handoff_pc),
        .cs,.ip(boot_ip),.cr0
    );
    pcp5_exec fast (
        .clk,.reset,.pair_enable(pair_enable && !flat_shadow),.scalar_active(!flat_active),.scalar_read_a(read_a),.scalar_read_b(read_b),
        .scalar_a(operand_a),.scalar_b(operand_b),.scalar_gpr_we(gpr_we),.scalar_flags_we(flags_we),
        .scalar_gpr_addr(write_reg),.scalar_gpr_data(write_data),.scalar_flags_data(write_flags),
        .redirect_valid(handoff && !flat_active),.redirect_pc(handoff_pc),.insn_bytes,.insn_count,.fetch_required(flat_need),.pc(flat_fetch),
        .mem_valid(flat_mem),.mem_write(flat_store),.mem_addr(flat_addr),.mem_wdata(flat_wdata),.mem_be(flat_be),.mem_span(flat_span),
        .mem_ready,.mem_fault,.mem_rdata,.stopped(flat_stop),.stop_reason(flat_reason),.retire_count(flat_retire),
        .retire_pc0(),.retire_pc1(),.eflags,.debug_reg,.debug_data,.fp_busy(fast_fp_busy),.wide_operand_active,.fp_st0_valid(),.fp_st0(),
        .fp_status(),.fp_control()
    );
endmodule
