// ARM-state boot subset for the AICA coprocessor. All instructions and data
// use the same backpressured port. The fabric clock is 100 MHz.
module fes_aica_arm_boot (
    input  logic        clk, reset, fiq,
    output logic        valid, write,
    output logic [23:0] address,
    output logic [1:0]  size, // Byte, halfword, word (log2 of the size).
    output logic [31:0] wdata,
    input  logic        ready,
    input  logic [31:0] rdata,
    output logic [31:0] pc, fault_op,
    output logic        fault
);
    typedef enum logic [2:0] {BOUNDARY, FETCH, EXECUTE, TRANSFER, BLOCK} state_t;
    state_t state;
    logic [31:0] registers [0:30];
    logic [31:0] saved_psr [0:5];
    logic [31:0] cpsr, op;
    logic [31:0] mem_address, mem_data;
    logic [31:0] writeback_value;
    logic [15:0] block_list;
    logic [1:0] mem_size;
    logic mem_write, mem_signed, base_writeback;
    logic [13:0] arm_phase;
    logic [4:0] delay_cycles;
    wire arm_cycle = arm_phase >= 14'd12097; // 22.5792/100 = 3528/15625
    wire [3:0] rn = op[19:16], rd = op[15:12], rm = op[3:0], rs = op[11:8];
    wire [3:0] alu = op[24:21];
    wire [2:0] mode_bank = bank(cpsr[4:0]);
    wire load = op[20], up = op[23], pre = op[24];

    function automatic logic [2:0] bank(input logic [4:0] mode);
        case (mode)
            5'h11: return 1;
            5'h12: return 2;
            5'h13: return 3;
            5'h17: return 4;
            5'h1b: return 5;
            default: return 0;
        endcase
    endfunction

    function automatic logic [4:0] physical(input logic [3:0] regnum, input logic [2:0] b);
        if (regnum < 8 || b == 0) return {1'b0, regnum};
        if (regnum < 13) return b == 1 ? {1'b0, regnum} + 5'd8 : {1'b0, regnum};
        return 5'd19 + {1'b0, b, 1'b0} + 5'(regnum == 14);
    endfunction

    function automatic logic [31:0] regdata(input logic [3:0] regnum);
        return regnum == 15 ? pc + 32'd8 : registers[physical(regnum, mode_bank)];
    endfunction

    function automatic logic [31:0] ror(input logic [31:0] v, input logic [4:0] count);
        return 32'({v, v} >> count);
    endfunction

    function automatic logic passes(input logic [3:0] cond, input logic [3:0] nzcv);
        logic yes;
        case (cond[3:1])
            0: yes = nzcv[2];
            1: yes = nzcv[1];
            2: yes = nzcv[3];
            3: yes = nzcv[0];
            4: yes = nzcv[1] && !nzcv[2];
            5: yes = nzcv[3] == nzcv[0];
            6: yes = !nzcv[2] && nzcv[3] == nzcv[0];
            default: yes = 1;
        endcase
        return yes ^ cond[0];
    endfunction

    // The top bit of the result is the shifter carry.
    function automatic logic [32:0] shifted(
        input logic [31:0] v, input logic [1:0] kind,
        input logic [7:0] raw_count, input logic immediate, carry
    );
        logic [7:0] count;
        logic [31:0] rotated;
        count = raw_count;
        if (count == 0) begin
            if (!immediate || kind == 0) return {carry, v};
            if (kind == 3) return {v[0], carry, v[31:1]};
            count = 32;
        end
        case (kind)
            0: return {count <= 32 && v[5'(8'd32 - count)], count < 32 ? v << count[4:0] : 32'b0};
            1: return {count <= 32 && v[5'(count - 8'd1)], count < 32 ? v >> count[4:0] : 32'b0};
            2: return {count >= 32 ? v[31] : v[5'(count - 8'd1)],
                       count >= 32 ? {32{v[31]}} : 32'($signed(v) >>> count[4:0])};
            default: begin
                rotated = ror(v, count[4:0]);
                return {rotated[31], rotated};
            end
        endcase
    endfunction

    wire is_half = (op & 32'h0e00_0090) == 32'h0000_0090 && |op[6:5];
    wire register_shift = !op[25] && op[4];
    wire [31:0] reg_n = regdata(rn), reg_d = regdata(rd), reg_m = regdata(rm), reg_s = regdata(rs);
    wire [31:0] shifted_m = reg_m + ((register_shift && rm == 15) ? 32'd4 : 32'd0);
    wire [32:0] barrel = shifted(shifted_m, op[6:5],
                                register_shift ? reg_s[7:0] : {3'b0, op[11:7]}, !register_shift, cpsr[29]);
    wire [31:0] imm_rot = ror({24'b0, op[7:0]}, {op[11:8], 1'b0});
    wire [31:0] operand = op[25] ? imm_rot : barrel[31:0];
    wire shifter_carry = op[25] ? ((|op[11:8]) ? imm_rot[31] : cpsr[29]) : barrel[32];
    wire [31:0] mem_offset = is_half ? (op[22] ? {24'b0, op[11:8], rm} : reg_m) :
                             op[25] ? 32'(shifted(reg_m, op[6:5], {3'b0, op[11:7]}, 1'b1, cpsr[29])) :
                                      {20'b0, op[11:0]};
    wire [31:0] adjusted = up ? reg_n + mem_offset : reg_n - mem_offset;
    wire [4:0] block_count = 5'($countones(op[15:0]));
    wire [31:0] block_span = {25'b0, block_count, 2'b0};
    logic [3:0] block_reg;
    always_comb begin
        block_reg = 0;
        for (int i = 15; i >= 0; i--)
            if (block_list[i]) block_reg = 4'(i);
    end
    wire block_last = (block_list & (block_list - 16'd1)) == 0;
    wire [31:0] block_wdata = block_reg == 15 ? pc + 32'd12 : regdata(block_reg);
    wire [31:0] load_data = mem_signed && mem_size == 0 ? {{24{rdata[7]}}, rdata[7:0]} :
                            mem_signed && mem_size == 1 ? {{16{rdata[15]}}, rdata[15:0]} : rdata;

    logic [31:0] alu_result, x, y;
    logic [32:0] sum;
    logic carry_in, alu_carry, alu_overflow;
    always_comb begin
        x = (alu == 3 || alu == 7) ? operand : reg_n;
        y = (alu == 3 || alu == 7) ? ~reg_n : (alu == 2 || alu == 6 || alu == 10) ? ~operand : operand;
        carry_in = (alu == 2 || alu == 3 || alu == 10) ||
                   ((alu >= 5 && alu <= 7) && cpsr[29]);
        sum = {1'b0, x} + {1'b0, y} + {32'b0, carry_in};
        alu_carry = shifter_carry;
        alu_overflow = cpsr[28];
        case (alu)
            0, 8: alu_result = reg_n & operand;
            1, 9: alu_result = reg_n ^ operand;
            12: alu_result = reg_n | operand;
            13: alu_result = operand;
            14: alu_result = reg_n & ~operand;
            15: alu_result = ~operand;
            default: begin
                alu_result = sum[31:0];
                alu_carry = sum[32];
                alu_overflow = !(x[31] ^ y[31]) && (x[31] ^ sum[31]);
            end
        endcase
    end
    wire [31:0] multiplier_result = reg_m * reg_s + (op[21] ? reg_d : 32'b0);
    wire [31:0] psr_byte_mask = {{8{op[19]}}, {8{op[18]}}, {8{op[17]}}, {8{op[16]}}};
    wire [31:0] cpsr_write_mask = psr_byte_mask & (cpsr[4:0] == 5'h10 ? 32'hf0000000 : 32'hf00000df);
    wire alu_test = alu >= 8 && alu <= 11;

    assign valid = !fault && !reset && (state == FETCH || state == TRANSFER || state == BLOCK);
    assign write = state == BLOCK ? !load : state == TRANSFER && mem_write;
    assign address = state == FETCH ? pc[23:0] : mem_address[23:0];
    assign size = state == TRANSFER ? mem_size : 2;
    assign wdata = state == BLOCK ? block_wdata : mem_data;

    task automatic putreg(input logic [3:0] regnum, input logic [31:0] value);
        logic [4:0] index;
        index = physical(regnum, mode_bank);
        if (regnum == 15) pc <= value & 32'hffff_fffc;
        else registers[index] <= value;
    endtask

    task automatic bad_instruction;
        fault <= 1;
        fault_op <= op;
        pc <= pc;
    endtask

    always_ff @(posedge clk) begin
        if (reset) begin
            state <= BOUNDARY;
            for (int i = 0; i < 31; i++) registers[i] <= 0;
            for (int i = 0; i < 6; i++) saved_psr[i] <= 0;
            cpsr <= 32'h000000d3;
            pc <= 0;
            fault <= 0;
            fault_op <= 0;
            arm_phase <= 0;
            delay_cycles <= 0;
        end else if (!fault) begin
            arm_phase <= arm_cycle ? arm_phase - 14'd12097 : arm_phase + 14'd3528;
            if (arm_cycle && delay_cycles != 0) delay_cycles <= delay_cycles - 5'd1;
            case (state)
                BOUNDARY: if (arm_cycle && delay_cycles == 0) begin
                    if (fiq && !cpsr[6]) begin
                        saved_psr[1] <= cpsr;
                        registers[22] <= pc + 32'd4;
                        cpsr <= (cpsr & 32'hffffff00) | 32'hd1;
                        pc <= 32'h1c;
                        delay_cycles <= 2;
                    end else state <= FETCH;
                end
                FETCH: if (ready) begin
                    op <= rdata;
                    state <= EXECUTE;
                end
                EXECUTE: begin
                    state <= BOUNDARY;
                    pc <= pc + 32'd4;
                    if (!passes(op[31:28], cpsr[31:28])) begin
                        // Failed condition consumes only its instruction slot.
                    end else if ((op & 32'h0fff_fff0) == 32'h012f_ff10) begin
                        if (reg_m[0]) bad_instruction(); // Thumb outside this slice.
                        else putreg(15, reg_m);
                        delay_cycles <= 2;
                    end else if (op[27:25] == 3'b101) begin
                        if (op[24]) putreg(14, pc + 32'd4);
                        pc <= pc + 32'd8 + {{6{op[23]}}, op[23:0], 2'b0};
                        delay_cycles <= 2;
                    end else if ((op & 32'h0fbf_0fff) == 32'h010f_0000) begin
                        putreg(rd, op[22] ? saved_psr[mode_bank] : cpsr);
                    end else if ((op & 32'h0db0_f000) == 32'h0120_f000 && (op[25] || op[11:4] == 0)) begin
                        if (op[22]) begin
                            if (mode_bank != 0)
                                saved_psr[mode_bank] <= (saved_psr[mode_bank] & ~psr_byte_mask) | (operand & psr_byte_mask);
                        end else cpsr <= (cpsr & ~cpsr_write_mask) | (operand & cpsr_write_mask);
                    end else if ((op & 32'h0fc0_00f0) == 32'h0000_0090) begin
                        putreg(rn, multiplier_result);
                        if (op[20]) cpsr[31:30] <= {multiplier_result[31], multiplier_result == 0};
                        delay_cycles <= 2;
                    end else if (op[27:25] == 3'b100) begin
                        if (block_count == 0 || (op[22] && !(load && op[15]))) bad_instruction();
                        else begin
                            block_list <= op[15:0];
                            mem_address <= up ? reg_n + (pre ? 32'd4 : 32'd0) :
                                                reg_n - block_span + (pre ? 32'd0 : 32'd4);
                            writeback_value <= up ? reg_n + block_span : reg_n - block_span;
                            base_writeback <= op[21] && !(load && op[{1'b0, rn}]);
                            delay_cycles <= block_count + 5'd1;
                            pc <= pc;
                            state <= BLOCK;
                        end
                    end else if (is_half || op[27:26] == 2'b01) begin
                        if ((is_half && !load && op[6:5] != 1) || (!is_half && op[25] && op[4]))
                            bad_instruction();
                        else begin
                            mem_address <= pre ? adjusted : reg_n;
                            mem_size <= is_half ? (op[6:5] == 2 ? 2'd0 : 2'd1) : (op[22] ? 2'd0 : 2'd2);
                            mem_signed <= is_half && op[6];
                            mem_data <= rd == 15 ? pc + 32'd12 : reg_d;
                            mem_write <= !load;
                            writeback_value <= adjusted;
                            base_writeback <= (!pre || op[21]) && !(load && rd == rn);
                            delay_cycles <= load ? (rd == 15 ? 5'd4 : 5'd2) : 5'd1;
                            pc <= pc;
                            state <= TRANSFER;
                        end
                    end else if (op[27:26] == 0 && (op[25] || {op[7], op[4]} != 2'b11)) begin
                        if (alu_test && !op[20]) bad_instruction();
                        else begin
                            if (op[20] && (rd != 15 || alu_test))
                                cpsr[31:28] <= {alu_result[31], alu_result == 0, alu_carry, alu_overflow};
                            if (!alu_test) begin
                                putreg(rd, alu_result);
                                if (rd == 15 && op[20] && mode_bank != 0)
                                    cpsr <= saved_psr[mode_bank];
                            end
                            delay_cycles <= {4'b0, register_shift} + (rd == 15 && !alu_test ? 5'd2 : 5'd0);
                        end
                    end else if (op[27:24] == 4'hf) begin
                        saved_psr[3] <= cpsr;
                        registers[26] <= pc + 32'd4;
                        cpsr <= (cpsr & 32'hffffff40) | 32'h93;
                        pc <= 8;
                        delay_cycles <= 2;
                    end else bad_instruction();
                end
                TRANSFER: if (ready) begin
                    pc <= pc + 32'd4;
                    if (load) putreg(rd, load_data);
                    if (base_writeback) putreg(rn, writeback_value);
                    state <= BOUNDARY;
                end
                BLOCK: if (ready) begin
                    if (load) putreg(block_reg, rdata);
                    block_list[block_reg] <= 0;
                    mem_address <= mem_address + 32'd4;
                    if (block_last) begin
                        if (!(load && block_reg == 15)) pc <= pc + 32'd4;
                        if (base_writeback) putreg(rn, writeback_value);
                        if (load && block_reg == 15 && op[22] && mode_bank != 0) cpsr <= saved_psr[mode_bank];
                        state <= BOUNDARY;
                    end
                end
                default: state <= BOUNDARY;
            endcase
        end
    end
endmodule
