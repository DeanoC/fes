// Convert the opaque renderer's RGB565 pixel stream to masked writes on
// Holly's 32-bit VRAM aperture. A frame completes after the last write.
module fes_holly_framebuffer (
    input  logic clk, reset,
    input  logic reg_valid,
    input  logic [6:0] reg_word,
    input  logic [25:0] reg_data,
    input  logic frame_begin, frame_end,
    output logic frame_done,
    input  logic pixel_valid,
    output logic pixel_ready,
    input  logic [9:0] pixel_x,
    input  logic [8:0] pixel_y,
    input  logic [15:0] pixel_color,
    output logic write_valid, write_row_end,
    input  logic write_ready,
    output logic [28:0] write_address,
    output logic [3:0] write_mask,
    output logic [31:0] write_data
);
    localparam logic [6:0] START_RENDER = 7'h05, LINESTRIDE = 7'h13,
                           FRAME_BASE = 7'h18, CLIP_X = 7'h1a, CLIP_Y = 7'h1b;
    typedef struct packed {
        logic [22:2] base;
        logic [8:0] stride;
        logic [9:0] x_min, x_max, y_min, y_max;
    } config_t;
    config_t programmed, pending, active;
    typedef enum logic [1:0] {EMPTY, OFFSET, ADDRESS, WRITE} state_t;
    state_t state;
    logic end_pending, inside_clip;
    logic [9:0] x;
    logic [15:0] color;
    (* multstyle = "dsp" *) logic [17:0] row_words;
    logic [19:0] halfword_offset;
    logic [22:1] address;

    assign inside_clip = active.stride != 0 &&
                         pixel_x >= active.x_min && pixel_x <= active.x_max &&
                         {1'b0, pixel_y} >= active.y_min && {1'b0, pixel_y} <= active.y_max;
    assign pixel_ready = !reset && state == EMPTY;
    assign write_valid = !reset && state == WRITE;
    assign write_address = {6'h0a, address[22:2], 2'b00};
    assign write_mask = address[1] ? 4'b1100 : 4'b0011;
    assign write_data = {color, color};

    always_ff @(posedge clk) begin
        frame_done <= 0;
        if (reset) begin
            programmed <= '{base:0, stride:0, x_min:0, x_max:639, y_min:0, y_max:479};
            pending <= '0;
            active <= '0;
            state <= EMPTY;
            end_pending <= 0;
        end else begin
            if (reg_valid) begin
                case (reg_word)
                    LINESTRIDE: programmed.stride <= reg_data[8:0];
                    FRAME_BASE: programmed.base <= reg_data[22:2];
                    CLIP_X: {programmed.x_max, programmed.x_min} <= {reg_data[25:16], reg_data[9:0]};
                    CLIP_Y: {programmed.y_max, programmed.y_min} <= {reg_data[25:16], reg_data[9:0]};
                    START_RENDER: pending <= programmed;
                    default: ;
                endcase
            end
            if (frame_begin)
                active <= pending;
            if (frame_end)
                end_pending <= 1;
            if ((frame_end || end_pending) && state == EMPTY) begin
                frame_done <= 1;
                end_pending <= 0;
            end

            case (state)
                EMPTY: if (pixel_valid && inside_clip) begin
                    row_words <= pixel_y * active.stride;
                    write_row_end <= (&pixel_x[4:0]) || pixel_x == active.x_max;
                    x <= pixel_x;
                    color <= pixel_color;
                    state <= OFFSET;
                end
                OFFSET: begin
                    halfword_offset <= {row_words, 2'b0} + {10'b0, x};
                    state <= ADDRESS;
                end
                ADDRESS: begin
                    address <= {active.base, 1'b0} + {2'b00, halfword_offset};
                    state <= WRITE;
                end
                WRITE: if (write_ready)
                    state <= EMPTY;
                default: state <= EMPTY;
            endcase
        end
    end
endmodule
