// Holly channel-2 DMA registers and the SH7091-to-PVR data path.
module fes_dreamcast_c2dma (
    input  logic        clk, reset,
    input  logic        sort_complete, sort_parameter_error,
    input  logic        reg_valid,
    input  logic [28:2] reg_address,
    input  logic [3:0]  reg_wstrb,
    input  logic [31:0] reg_wdata,
    output logic        reg_selected, reg_rvalid,
    output logic [31:0] reg_rdata,
    output logic        ddt_valid,
    input  logic        ddt_ready,
    input  logic        device_valid, device_last,
    output logic        device_ready,
    input  logic [31:0] device_wdata,
    output logic        busy,
    output logic        pvr_valid, pvr_last, pvr_lmmode,
    input  logic        pvr_ready,
    output logic [28:0] pvr_address,
    output logic [31:0] pvr_data,
    output logic [3:0]  irq_level,
    output logic [11:0] irq_event
);
    localparam logic [28:2] DESTINATION = 27'h017da00, LENGTH = 27'h017da01, START = 27'h017da02,
                            LMMODE0 = 27'h017da21, LMMODE1 = 27'h017da22, ISTNRM = 27'h017da40,
                            IML2NRM = 27'h017da44, IML4NRM = 27'h017da48, IML6NRM = 27'h017da4c,
                            ISTERR = 27'h017da42, IML2ERR = 27'h017da46, IML4ERR = 27'h017da4a,
                            IML6ERR = 27'h017da4e;
    typedef enum logic [1:0] {IDLE, REQUEST, TRANSFER} state_t;
    state_t state;
    logic [25:5] destination;
    logic [24:5] remaining;
    logic [2:0] beat;
    logic [1:0] lmmode;
    logic [2:0] irq_mask, sort_mask, error_mask, irq_active;
    logic sort_done, sort_fault;
    logic stop_pending, complete, write_reg, stop_request, unit_finished;
    logic [8:0] unused_reg_bits;

    assign unused_reg_bits = {reg_wdata[31:29], reg_wdata[27:26], reg_wdata[4:1]};

    assign reg_selected = reg_address inside {DESTINATION, LENGTH, START, LMMODE0, LMMODE1,
                                              ISTNRM, IML2NRM, IML4NRM, IML6NRM, ISTERR, IML2ERR, IML4ERR, IML6ERR};
    assign write_reg = reg_valid && reg_wstrb == 4'hf;
    assign stop_request = write_reg && reg_address == START && !reg_wdata[0];
    assign busy = state != IDLE;
    assign ddt_valid = state == REQUEST;
    assign pvr_valid = state == TRANSFER && device_valid;
    assign pvr_last = device_last;
    assign pvr_data = device_wdata;
    assign pvr_address = {3'b100, destination, beat, 2'b00};
    assign pvr_lmmode = lmmode[destination[25]];
    assign device_ready = state == TRANSFER && pvr_ready;
    assign unit_finished = pvr_valid && pvr_ready && device_last;
    assign irq_active = ({3{complete}} & irq_mask) | ({3{sort_done}} & sort_mask) |
                        ({3{sort_fault}} & error_mask);
    assign irq_level = irq_active[2] ? 4'd9 : irq_active[1] ? 4'd11 : irq_active[0] ? 4'd13 : 4'd0;
    assign irq_event = irq_level == 9 ? 12'h2c0 : irq_level == 11 ? 12'h280 :
                       irq_level == 13 ? 12'h240 : 12'b0;

    always_ff @(posedge clk) begin
        reg_rvalid <= !reset && reg_valid && reg_selected && reg_wstrb == 0;
        case (reg_address)
            DESTINATION: reg_rdata <= {3'b0, 3'b100, destination, 5'b0};
            LENGTH: reg_rdata <= {7'b0, remaining, 5'b0};
            START: reg_rdata <= {31'b0, busy};
            LMMODE0: reg_rdata <= {31'b0, lmmode[0]};
            LMMODE1: reg_rdata <= {31'b0, lmmode[1]};
            ISTNRM: reg_rdata <= {sort_fault, 10'b0, sort_done, complete, 19'b0};
            IML2NRM: reg_rdata <= {11'b0, sort_mask[0], irq_mask[0], 19'b0};
            IML4NRM: reg_rdata <= {11'b0, sort_mask[1], irq_mask[1], 19'b0};
            IML6NRM: reg_rdata <= {11'b0, sort_mask[2], irq_mask[2], 19'b0};
            ISTERR: reg_rdata <= {3'b0, sort_fault, 28'b0};
            IML2ERR: reg_rdata <= {3'b0, error_mask[0], 28'b0};
            IML4ERR: reg_rdata <= {3'b0, error_mask[1], 28'b0};
            IML6ERR: reg_rdata <= {3'b0, error_mask[2], 28'b0};
            default: reg_rdata <= 0;
        endcase

        if (reset) begin
            state <= IDLE;
            destination <= 0;
            remaining <= 0;
            beat <= 0;
            lmmode <= 0;
            irq_mask <= 0;
            sort_mask <= 0;
            error_mask <= 0;
            sort_done <= 0;
            sort_fault <= 0;
            stop_pending <= 0;
            complete <= 0;
        end else begin
            if (write_reg) case (reg_address)
                DESTINATION: if (!busy) destination <= reg_wdata[25:5];
                LENGTH: if (!busy) remaining <= reg_wdata[24:5];
                LMMODE0: if (!busy) lmmode[0] <= reg_wdata[0];
                LMMODE1: if (!busy) lmmode[1] <= reg_wdata[0];
                ISTNRM: begin
                    if (reg_wdata[19]) complete <= 0;
                    if (reg_wdata[20]) sort_done <= 0;
                end
                IML2NRM: {sort_mask[0], irq_mask[0]} <= reg_wdata[20:19];
                IML4NRM: {sort_mask[1], irq_mask[1]} <= reg_wdata[20:19];
                IML6NRM: {sort_mask[2], irq_mask[2]} <= reg_wdata[20:19];
                ISTERR: if (reg_wdata[28]) sort_fault <= 0;
                IML2ERR: error_mask[0] <= reg_wdata[28];
                IML4ERR: error_mask[1] <= reg_wdata[28];
                IML6ERR: error_mask[2] <= reg_wdata[28];
                default: ;
            endcase

            if (sort_complete)
                sort_done <= 1;
            if (sort_parameter_error)
                sort_fault <= 1;

            case (state)
                IDLE: begin
                    stop_pending <= 0;
                    if (write_reg && reg_address == START && reg_wdata[0] && remaining != 0)
                        state <= REQUEST;
                end
                REQUEST: if (ddt_ready) begin
                    // The SH7091 owns an accepted unit even if a stop arrives
                    // in the same cycle. Drain that unit before releasing BUSY.
                    beat <= 0;
                    stop_pending <= stop_request;
                    state <= TRANSFER;
                end else if (stop_request)
                    state <= IDLE;
                TRANSFER: begin
                    if (stop_request)
                        stop_pending <= 1;
                    if (pvr_valid && pvr_ready)
                        beat <= beat + 3'd1;
                    if (unit_finished) begin
                        remaining <= remaining - 20'd1;
                        if (destination[24])
                            destination <= destination + 21'd1;
                        if (stop_pending || stop_request || remaining == 1)
                            state <= IDLE;
                        else
                            state <= REQUEST;
                        if (remaining == 1 && !stop_pending && !stop_request)
                            complete <= 1;
                    end
                end
                default: state <= IDLE;
            endcase
        end
    end
endmodule
