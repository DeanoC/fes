// SPDX-License-Identifier: MIT
// Same-privilege protected-mode interrupt/trap entry and IRET.
// The processor holds the architectural inputs stable until done and
// commits the returned CS, EIP, ESP and flags together.
module pcp5_gate32 (
    input logic clk, reset, start, iret, iret_wide,
    output logic ready, done, fault, unsupported,
    input logic [7:0] vector,
    input logic software, external_event, fault_event, push_error,
    input logic [31:0] error_code,
    input logic [1:0] cpl,
    input logic [31:0] eip, esp, eflags,
    input logic [15:0] cs,
    input logic [31:0] ss_base, ss_limit,
    input logic ss_big, ss_expand_down,
    input logic [31:0] idtr_base, gdtr_base, ldtr_base, ldtr_limit,
    input logic [15:0] idtr_limit, gdtr_limit,
    input logic ldtr_valid,
    output logic [31:0] next_eip, next_esp, next_flags, next_cs_base, next_cs_limit,
    output logic [15:0] next_cs, next_cs_ar,
    output logic [4:0] fault_vector,
    output logic [31:0] fault_error,
    output logic mem_valid, mem_write, mem_user, mem_lock,
    output logic [31:0] mem_addr, mem_wdata,
    output logic [3:0] mem_be,
    input logic mem_ready, mem_fault,
    input logic [31:0] mem_rdata, mem_fault_error
);
    typedef enum logic [3:0] {
        IDLE, IDT_LOW, IDT_HIGH, GATE_CHECK, READ_CS_RAW, CHECK_CS,
        WAIT_CS_RAW, WAIT_CS, PUSH_FRAME, POP_FRAME, RETURN_CHECK
    } phase_t;
    phase_t phase;
    logic returning, wide_frame, trap_gate, extended_error;
    logic [31:0] gate_low, gate_high, target_ip, popped_flags;
    logic [15:0] target_selector;
    logic [1:0] slot;
    wire [15:0] gate_index = {5'd0,vector,3'b000};
    wire [31:0] idt_error = {21'd0,vector,2'b01,external_event};
    wire [7:0] gate_type = gate_high[15:8];
    wire idt_supported = gate_type[4:0] inside {5'h06,5'h07,5'h0e,5'h0f};
    wire gate_system = gate_type[4:0] inside {5'h05,5'h06,5'h07,5'h0e,5'h0f};

    wire [31:0] frame_bytes = wide_frame ? 32'd4 : 32'd2;
    wire [31:0] stack_delta = wide_frame ? {28'd0,slot,2'b00} : {29'd0,slot,1'b0};
    wire [31:0] frame_sp = returning ? esp + stack_delta : esp - frame_bytes - stack_delta;
    wire [31:0] frame_offset = ss_big ? frame_sp : {16'd0,frame_sp[15:0]};
    wire [32:0] frame_last = {1'b0,frame_offset} + (wide_frame ? 33'd3 : 33'd1);
    wire [31:0] stack_max = ss_big ? 32'hffff_ffff : 32'h0000_ffff;
    wire stack_allowed = ss_expand_down ?
                         (frame_offset > ss_limit && frame_last <= {1'b0,stack_max}) :
                         (frame_last <= {1'b0,ss_limit} && frame_last <= {1'b0,stack_max});
    wire stack_transfer = (phase == PUSH_FRAME || phase == POP_FRAME) && stack_allowed;
    wire descriptor_selected = phase == WAIT_CS_RAW || phase == WAIT_CS;
    wire [31:0] popped_sp = esp + (wide_frame ? 32'd12 : 32'd6);
    wire [31:0] iret_flag_mask = 32'h0025_4dd5 |
        (cpl <= eflags[13:12] ? 32'h200 : 32'd0) | (cpl == 0 ? 32'h0018_3000 : 32'd0);
    wire [31:0] return_flag_mask = wide_frame ? iret_flag_mask : {16'd0,iret_flag_mask[15:0]};

    logic desc_ready, desc_done, desc_fault, desc_mem_valid, desc_mem_write, desc_mem_lock;
    logic [4:0] desc_fault_vector;
    logic [31:0] desc_fault_error, desc_mem_addr, desc_mem_wdata, desc_base, desc_limit;
    logic [15:0] desc_selector, desc_ar;
    logic [63:0] raw_descriptor;
    logic [3:0] desc_mem_be;
    pcp5_descriptor descriptor (
        .clk,.reset,.start(desc_ready && (phase == READ_CS_RAW || phase == CHECK_CS)),.ready(desc_ready),
        .operation(phase == READ_CS_RAW ? 3'd5 : 3'd2),
        .selector(returning ? target_selector : {target_selector[15:2],cpl}),.cpl,
        .check_offset(phase == CHECK_CS || phase == WAIT_CS),.target_offset(target_ip),
        .gdtr_base,.gdtr_limit,.ldtr_base,.ldtr_limit,.ldtr_valid,
        .done(desc_done),.fault(desc_fault),.fault_vector(desc_fault_vector),.fault_error(desc_fault_error),
        .cache_valid(),.cache_selector(desc_selector),.cache_ar(desc_ar),.cache_base(desc_base),.cache_limit(desc_limit),
        .raw_descriptor,.mem_valid(desc_mem_valid),.mem_write(desc_mem_write),.mem_lock(desc_mem_lock),
        .mem_addr(desc_mem_addr),.mem_wdata(desc_mem_wdata),.mem_be(desc_mem_be),
        .mem_ready(mem_ready && descriptor_selected),.mem_fault,.mem_rdata,.mem_fault_error
    );

    assign ready = phase == IDLE && !reset;
    assign mem_valid = !reset && (descriptor_selected ? desc_mem_valid :
                       (phase == IDT_LOW || phase == IDT_HIGH || stack_transfer));
    assign mem_write = descriptor_selected ? desc_mem_write : phase == PUSH_FRAME;
    assign mem_user = stack_transfer && cpl == 3;
    assign mem_lock = descriptor_selected && desc_mem_lock;
    assign mem_be = descriptor_selected ? desc_mem_be :
                    (stack_transfer && !wide_frame) ? 4'h3 : 4'hf;
    always_comb begin
        mem_addr = descriptor_selected ? desc_mem_addr :
                   stack_transfer ? ss_base + frame_offset :
                   idtr_base + {16'd0,gate_index} + (phase == IDT_HIGH ? 4 : 0);
        mem_wdata = desc_mem_wdata;
        if (phase == PUSH_FRAME) begin
            case (slot)
                0: mem_wdata = eflags | (fault_event ? 32'h0001_0000 : 32'd0);
                1: mem_wdata = {16'd0,cs};
                2: mem_wdata = eip;
                default: mem_wdata = error_code;
            endcase
        end
    end

    task automatic finish_fault(input logic [4:0] exception, input logic [31:0] code);
        fault <= 1;
        fault_vector <= exception;
        fault_error <= code;
        done <= 1;
        phase <= IDLE;
    endtask
    task automatic finish_unsupported();
        unsupported <= 1;
        done <= 1;
        phase <= IDLE;
    endtask

    always_ff @(posedge clk) begin
        done <= 0;
        if (reset) begin
            phase <= IDLE;
            fault <= 0;
            unsupported <= 0;
        end else if (!descriptor_selected && mem_valid && mem_ready && mem_fault) begin
            finish_fault(14,mem_fault_error);
        end else case (phase)
            IDLE: if (start) begin
                returning <= iret;
                wide_frame <= iret_wide;
                fault <= 0;
                unsupported <= 0;
                slot <= 0;
                if (iret && eflags[14]) finish_unsupported(); // hardware task return
                else if (iret) phase <= POP_FRAME;
                else if ((gate_index | 16'h0007) > idtr_limit) finish_fault(13,idt_error);
                else phase <= IDT_LOW;
            end
            IDT_LOW: if (mem_ready) begin gate_low <= mem_rdata; phase <= IDT_HIGH; end
            IDT_HIGH: if (mem_ready) begin gate_high <= mem_rdata; phase <= GATE_CHECK; end
            GATE_CHECK: begin
                if (!gate_system || (software && cpl > gate_type[6:5])) finish_fault(13,idt_error);
                else if (!gate_type[7]) finish_fault(11,idt_error);
                else if (!idt_supported) finish_unsupported(); // task gate
                else begin
                    target_selector <= gate_low[31:16];
                    wide_frame <= gate_type[3];
                    target_ip <= {gate_type[3] ? gate_high[31:16] : 16'd0,gate_low[15:0]};
                    trap_gate <= gate_type[0];
                    extended_error <= push_error;
                    phase <= READ_CS_RAW;
                end
            end
            POP_FRAME: begin
                if (!stack_allowed) finish_fault(12,0);
                else if (mem_ready) begin
                    case (slot)
                        0: target_ip <= wide_frame ? mem_rdata : {16'd0,mem_rdata[15:0]};
                        1: target_selector <= mem_rdata[15:0];
                        default: begin popped_flags <= wide_frame ? mem_rdata : {16'd0,mem_rdata[15:0]}; phase <= RETURN_CHECK; end
                    endcase
                    slot <= slot + 1'b1;
                end
            end
            RETURN_CHECK: begin
                if (cpl == 0 && popped_flags[17]) finish_unsupported(); // virtual-8086 return
                else if (target_selector[1:0] > cpl) finish_unsupported(); // outer privilege
                else if (target_selector[1:0] < cpl)
                    finish_fault(13,{16'd0,target_selector[15:2],2'd0});
                else phase <= CHECK_CS;
            end
            READ_CS_RAW: if (desc_ready) phase <= WAIT_CS_RAW;
            CHECK_CS: if (desc_ready) phase <= WAIT_CS;
            WAIT_CS_RAW, WAIT_CS: if (desc_done) begin
                if (desc_fault) begin
                    finish_fault(desc_fault_vector,
                                 desc_fault_vector == 14 ? desc_fault_error :
                                 desc_fault_error | {31'd0,external_event && !returning});
                end else if (phase == WAIT_CS_RAW) begin
                    if (raw_descriptor[47] && raw_descriptor[44:42] == 3'b110 &&
                        raw_descriptor[46:45] < cpl) finish_unsupported(); // inner privilege
                    else phase <= CHECK_CS;
                end else begin
                    next_cs <= desc_selector;
                    next_cs_base <= desc_base;
                    next_cs_limit <= desc_limit;
                    next_cs_ar <= desc_ar;
                    next_eip <= target_ip;
                    if (returning) begin
                        next_esp <= ss_big ? popped_sp : {esp[31:16],popped_sp[15:0]};
                        next_flags <= (eflags & ~return_flag_mask) | (popped_flags & return_flag_mask) | 2;
                        done <= 1;
                        phase <= IDLE;
                    end else begin
                        slot <= 0;
                        phase <= PUSH_FRAME;
                    end
                end
            end
            PUSH_FRAME: begin
                if (!stack_allowed) finish_fault(12,{31'd0,external_event});
                else if (mem_ready) begin
                    if (slot == (extended_error ? 3 : 2)) begin
                        next_esp <= ss_big ? frame_sp : {esp[31:16],frame_sp[15:0]};
                        next_flags <= eflags & ~(trap_gate ? 32'h0003_4100 : 32'h0003_4300);
                        done <= 1;
                        phase <= IDLE;
                    end else slot <= slot + 1'b1;
                end
            end
            default: phase <= IDLE;
        endcase
    end
endmodule
