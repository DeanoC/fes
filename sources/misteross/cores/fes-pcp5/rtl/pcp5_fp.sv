// SPDX-License-Identifier: MIT
// Non-speculative, masked x87 fast path. Stack names change at dispatch;
// arithmetic results use the physical destination captured before FXCH/pop.
// Only the head of the queue applies condition codes and sticky exceptions.
module pcp5_fp (
    input logic clk, reset,
    input logic [7:0] opcode, modrm,
    input logic [31:0] mem_rdata,
    input logic issue,
    output logic supported, ready, busy,
    output logic [3:0] mem_be,
    output logic mem_store,
    output logic [31:0] mem_wdata,
    output logic [15:0] status, control_word,
    output logic [79:0] st0,
    output logic st0_valid
);
    import fes_x87_pkg::*;
    typedef enum logic [3:0] {
        INVALID, LOAD, EXCHANGE, ARITH, STORE_INT, LOAD_CONTROL, STORE_CONTROL,
        INIT, CLEAR_FLAGS, WAIT_FP, STORE_STATUS, SIGN_CHANGE
    } action_t;
    action_t action;
    op_t operation;
    logic [79:0] regs [8];
    logic [2:0] names [8];
    logic [7:0] valid, pending;
    logic [2:0] top, index, src0, srci, destination, push_reg;
    logic memory, pop, reverse_args, compare_op, compare_pop2, to_i;
    logic load_copy, load_one, load_zero, load_integer;

    assign memory = modrm[7:6] != 3;
    assign index = top + modrm[2:0];
    assign src0 = names[top];
    assign srci = names[index];
    assign push_reg = names[top - 3'd1];
    assign destination = to_i ? srci : src0;

    always_comb begin
        action = INVALID;
        operation = OP_ADD;
        pop = 0;
        reverse_args = 0;
        compare_op = 0;
        compare_pop2 = 0;
        to_i = 0;
        load_copy = 0;
        load_one = 0;
        load_zero = 0;
        load_integer = 0;
        case (opcode)
            8'h9b: action = WAIT_FP;
            8'hd8, 8'hdc, 8'hde: begin
                // DC memory uses m64real, DE memory m16int. This path has
                // a single 32-bit operand transfer.
                if (opcode == 8'hd8 || !memory) begin
                    action = ARITH;
                    to_i = !memory && opcode != 8'hd8;
                    pop = opcode == 8'hde;
                    case (modrm[5:3])
                        0: operation = OP_ADD;
                        1: operation = OP_MUL;
                        2, 3: begin
                            compare_op = 1;
                            to_i = 0;
                            operation = OP_CMP;
                            pop = modrm[5:3] == 3;
                            compare_pop2 = opcode == 8'hde && modrm == 8'hd9;
                            if (opcode != 8'hd8 && !compare_pop2) action = INVALID;
                        end
                        4, 5: begin
                            operation = OP_SUB;
                            reverse_args = modrm[3] ^ to_i;
                        end
                        6, 7: begin
                            operation = OP_DIV;
                            reverse_args = modrm[3] ^ to_i;
                        end
                    endcase
                end
            end
            8'hd9: begin
                if (memory) begin
                    case (modrm[5:3])
                        0: action = LOAD;
                        5: action = LOAD_CONTROL;
                        7: action = STORE_CONTROL;
                        default: ;
                    endcase
                end else if (modrm[7:3] == 5'b11000) begin
                    action = LOAD;
                    load_copy = 1;
                end else if (modrm[7:3] == 5'b11001) begin
                    action = EXCHANGE;
                end else begin
                    case (modrm)
                        8'he0, 8'he1: action = SIGN_CHANGE;
                        8'he8: begin action = LOAD; load_one = 1; end
                        8'hee: begin action = LOAD; load_zero = 1; end
                        8'hfa: begin action = ARITH; operation = OP_SQRT; end
                        default: ;
                    endcase
                end
            end
            8'hdb: begin
                if (!memory && modrm == 8'he3) action = INIT;
                if (!memory && modrm == 8'he2) action = CLEAR_FLAGS;
                if (memory && modrm[5:3] == 0) begin action = LOAD; load_integer = 1; end
                if (memory && (modrm[5:3] == 2 || modrm[5:3] == 3)) begin
                    action = STORE_INT;
                    pop = modrm[3];
                end
            end
            8'hdd: if (memory && modrm[5:3] == 7) action = STORE_STATUS;
            default: ;
        endcase
    end

    // Exact conversion of a binary32 memory operand, including signed zero,
    // subnormals and NaN payloads. sNaN is quieted in masked operations.
    logic [63:0] load_magnitude;
    logic [5:0] load_shift;
    logic [79:0] memory_value;
    logic [5:0] operand_flags;
    always_comb begin
        load_magnitude = {1'b0,mem_rdata[22:0],40'b0};
        if (load_integer)
            load_magnitude = {mem_rdata[31] ? -mem_rdata : mem_rdata,32'b0};
        load_shift = normalization_shift(load_magnitude);
        memory_value = '0;
        operand_flags = '0;
        if (load_integer) begin
            if (mem_rdata != 0)
                memory_value = {mem_rdata[31],15'd16414 - 15'(load_shift),load_magnitude << load_shift};
        end else begin
            case (mem_rdata[30:23])
                0: begin
                    memory_value[79] = mem_rdata[31];
                    if (load_magnitude != 0) begin
                        memory_value[78:64] = 15'd16257 - 15'(load_shift);
                        memory_value[63:0] = load_magnitude << load_shift;
                        operand_flags[1] = 1;
                    end
                end
                255: begin
                    memory_value = {mem_rdata[31],15'h7fff,1'b1,mem_rdata[22:0],40'b0};
                    if (mem_rdata[22:0] != 0 && !mem_rdata[22]) begin
                        operand_flags[0] = 1;
                        memory_value[62] = 1;
                    end
                end
                default: memory_value = {mem_rdata[31],15'd16256 + 15'(mem_rdata[30:23]),
                                          1'b1,mem_rdata[22:0],40'b0};
            endcase
        end
    end

    // Eight outstanding operations. Fast completions may pass an older
    // divide; only the associated physical value bypasses retirement order.
    logic [2:0] head, tail, result_dest [8];
    logic [3:0] count;
    logic [7:0] done, writes_value, writes_cc;
    logic [5:0] flags [8], incoming_flags [8], sticky;
    logic [2:0] cc [8], condition_codes;
    logic [7:0] increments, writes_c1;
    logic c1, raw_valid, result_valid, arith_ready, retire;
    raw_t raw;
    result_t result;
    wire [2:0] result_slot = result.slot[2:0];
    wire [2:0] returned = result_dest[result_slot];
    wire forwarding = result_valid && writes_value[result_slot];

    function automatic logic available(input logic [2:0] tag);
        return !pending[tag] || (forwarding && returned == tag);
    endfunction
    function automatic logic [79:0] read_reg(input logic [2:0] tag);
        return forwarding && returned == tag ? result.value : regs[tag];
    endfunction

    logic [79:0] arg0, argi, lhs, rhs;
    assign arg0 = read_reg(src0);
    assign argi = memory ? memory_value : read_reg(srci);
    assign lhs = to_i ? argi : arg0;
    assign rhs = to_i ? arg0 : argi;
    assign busy = count != 0;
    assign retire = busy && done[head];
    assign status = {1'b0,condition_codes[2],top,condition_codes[1],c1,condition_codes[0],2'b00,sticky};
    assign st0 = arg0;
    assign st0_valid = valid[src0] && available(src0);

    // FIST(P) m32. Convert once at the guest precision/rounding boundary.
    logic [32:0] integer_magnitude;
    logic [63:0] discarded;
    logic [5:0] int_flags;
    logic [31:0] int_result;
    logic int_increment, guard_bit, lower_bits;
    logic [6:0] distance;
    always_comb begin
        distance = arg0[78:64] < 15'd16382 ? 7'd65 :
                   arg0[78:64] > 15'd16414 ? 7'd32 : 7'(15'd16446 - arg0[78:64]);
        integer_magnitude = 33'(arg0[63:0] >> distance);
        discarded = distance >= 64 ? arg0[63:0] : arg0[63:0] << (7'd64 - distance);
        guard_bit = distance <= 64 && discarded[63];
        lower_bits = distance > 64 ? |discarded : |discarded[62:0];
        case (control_word[11:10])
            0: int_increment = guard_bit && (lower_bits || integer_magnitude[0]);
            1: int_increment = arg0[79] && (guard_bit || lower_bits);
            2: int_increment = !arg0[79] && (guard_bit || lower_bits);
            default: int_increment = 0;
        endcase
        integer_magnitude = integer_magnitude + 33'(int_increment);
        int_flags = {guard_bit || lower_bits,5'b0};
        int_result = arg0[79] ? -integer_magnitude[31:0] : integer_magnitude[31:0];
        if (arg0[78:64] > 15'd16414 || is_unsupported(arg0) ||
            integer_magnitude > (arg0[79] ? 33'h080000000 : 33'h07fffffff)) begin
            int_result = 32'h80000000;
            int_flags = 6'd1;
            int_increment = 0;
        end
    end

    always_comb begin
        supported = action != INVALID;
        ready = count < 8;
        mem_be = 0;
        mem_store = 0;
        mem_wdata = 0;
        case (action)
            LOAD: begin
                supported = !valid[push_reg] && (!load_copy || valid[srci]) && (&control_word[5:0]);
                ready &= available(push_reg) && (!load_copy || available(srci));
                if (memory) mem_be = 4'hf;
            end
            EXCHANGE: supported = valid[src0] && valid[srci];
            ARITH: begin
                supported = valid[src0] && (memory || operation == OP_SQRT || valid[srci]) && (&control_word[5:0]);
                ready &= arith_ready && available(src0) && (memory || operation == OP_SQRT || available(srci));
                if (memory) mem_be = 4'hf;
            end
            STORE_INT: begin
                supported = valid[src0] && (&control_word[5:0]);
                ready &= available(src0);
                mem_be = 4'hf;
                mem_store = 1;
                mem_wdata = int_result;
            end
            SIGN_CHANGE: begin supported = valid[src0]; ready &= available(src0); end
            LOAD_CONTROL, STORE_CONTROL, STORE_STATUS: begin
                ready &= !busy;
                mem_be = 4'b0011;
                mem_store = action != LOAD_CONTROL;
                mem_wdata = {16'b0, action == STORE_STATUS ? status : control_word};
            end
            WAIT_FP, INIT, CLEAR_FLAGS: ready &= !busy;
            default: ;
        endcase
    end

    fes_x87_core #(.PIPELINED(1)) arithmetic (
        .clk, .reset, .flush(1'b0), .req_valid(issue && action == ARITH), .ext_ready(count < 8), .req_ready(arith_ready),
        .req_op(operation), .req_a(reverse_args ? rhs : lhs), .req_b(reverse_args ? lhs : rhs),
        .req_pc(control_word[9:8]), .req_rc(control_word[11:10]), .req_slot({1'b0,tail}), .raw_valid, .raw
    );
    fes_x87_round rounding(.clk, .reset, .flush(1'b0), .in_valid(raw_valid), .raw,
                           .out_valid(result_valid), .res(result));

    always_ff @(posedge clk) begin
        if (reset || (issue && action == INIT)) begin
            control_word <= 16'h037f;
            top <= 0;
            sticky <= 0;
            condition_codes <= 0;
            c1 <= 0;
            pending <= 0;
            valid <= 0;
            done <= 0;
            head <= 0;
            tail <= 0;
            count <= 0;
            for (int i = 0; i < 8; i++) names[i] <= 3'(i);
        end else begin
            if (retire) begin
                sticky <= sticky | flags[head];
                if (writes_c1[head]) c1 <= increments[head];
                if (writes_cc[head]) condition_codes <= cc[head];
                head <= head + 1'b1;
            end
            case ({issue,retire})
                2'b10: count <= count + 1'b1;
                2'b01: count <= count - 1'b1;
                default: ;
            endcase
            if (result_valid) begin
                if (forwarding) begin
                    regs[returned] <= result.value;
                    pending[returned] <= 0;
                end
                done[result_slot] <= 1;
                flags[result_slot] <= result.flags | incoming_flags[result_slot];
                cc[result_slot] <= result.cc;
                increments[result_slot] <= result.incremented;
            end
            if (issue) begin
                done[tail] <= action != ARITH;
                incoming_flags[tail] <= memory && action == ARITH ? operand_flags : 6'b0;
                flags[tail] <= action == STORE_INT ? int_flags :
                               action == LOAD && memory ? operand_flags : 6'b0;
                writes_cc[tail] <= compare_op;
                writes_c1[tail] <= action inside {ARITH,LOAD,EXCHANGE,SIGN_CHANGE,STORE_INT};
                increments[tail] <= action == STORE_INT && int_increment;
                writes_value[tail] <= action == ARITH && !compare_op;
                result_dest[tail] <= destination;
                tail <= tail + 1'b1;
                case (action)
                    LOAD: begin
                        valid[push_reg] <= 1;
                        regs[push_reg] <= load_one ? 80'h3fff8000000000000000 :
                                          load_zero ? 80'd0 : load_copy ? argi : memory_value;
                        top <= top - 1'b1;
                    end
                    EXCHANGE: begin names[top] <= srci; names[index] <= src0; end
                    SIGN_CHANGE: regs[src0] <= {modrm[0] ? 1'b0 : !arg0[79],arg0[78:0]};
                    ARITH: if (!compare_op) pending[destination] <= 1;
                    LOAD_CONTROL: control_word <= (mem_rdata[15:0] & 16'h1f3f) | 16'h0040;
                    CLEAR_FLAGS: sticky <= 0;
                    default: ;
                endcase
                if (pop) begin
                    valid[src0] <= 0;
                    if (compare_pop2) valid[names[top + 3'd1]] <= 0;
                    top <= top + (compare_pop2 ? 3'd2 : 3'd1);
                end
            end
        end
    end
endmodule
