// One 32x32 tile of opaque RGB565 pixels and unsigned reciprocal depth.
module fes_holly_tile (
    input  logic               clk, reset,
    input  logic               cmd_valid,
    output logic               cmd_ready,
    input  logic [1:0]         cmd_op,
    input  logic [4:0]         cmd_x, cmd_y,
    input  logic [15:0]        cmd_color,
    input  logic [23:0]        cmd_depth,
    input  logic               cmd_depth_equal,
    input  logic signed [23:0] cmd_dx, cmd_dy,
    output logic               pixel_valid,
    input  logic               pixel_ready,
    output logic [15:0]        pixel_color,
    output logic [23:0]        pixel_depth
);
    localparam logic [1:0] CLEAR_TILE = 0, WRITE_FRAGMENT = 1, READ_PIXEL = 2;
    typedef enum logic [2:0] {IDLE, CLEAR, MULTIPLY, INTERPOLATE, DEPTH_TEST, READOUT} state_t;
    state_t state;

    (* ramstyle = "M20K, no_rw_check" *) logic [39:0] tile [0:1023];
    logic [39:0] tile_read;
    logic [9:0] address;
    logic [15:0] color;
    logic [23:0] base_depth;
    logic depth_equal;
    logic signed [23:0] dx, dy;
    (* multstyle = "dsp" *) logic signed [29:0] x_offset, y_offset;
    logic signed [30:0] depth_sum;
    logic [23:0] fragment_depth;
    logic accepted, read_enable, write_enable;
    logic [39:0] write_data;

    assign cmd_ready = state == IDLE && !reset;
    assign accepted = cmd_valid && cmd_ready;
    assign pixel_valid = state == READOUT && !reset;
    assign {pixel_depth, pixel_color} = tile_read;

    assign read_enable = accepted && (cmd_op == WRITE_FRAGMENT || cmd_op == READ_PIXEL);
    assign write_enable = !reset && (state == CLEAR ||
                                    (state == DEPTH_TEST &&
                                     (fragment_depth > pixel_depth ||
                                      (depth_equal && fragment_depth == pixel_depth))));
    assign write_data = {(state == CLEAR ? base_depth : fragment_depth), color};

    always_ff @(posedge clk) begin
        if (read_enable)
            tile_read <= tile[{cmd_y, cmd_x}];
        if (write_enable)
            tile[address] <= write_data;
    end

    // The signed slopes describe a plane relative to the tile origin.
    // Extend before summing so both positive and negative extremes saturate.
    always_ff @(posedge clk) begin
        if (state == MULTIPLY) begin
            x_offset <= $signed({1'b0, address[4:0]}) * dx;
            y_offset <= $signed({1'b0, address[9:5]}) * dy;
        end
        if (state == INTERPOLATE)
            depth_sum <= $signed({7'b0, base_depth}) + 31'(x_offset) + 31'(y_offset);
    end
    assign fragment_depth = depth_sum[30] ? 24'b0 :
                            (|depth_sum[29:24] ? 24'hff_ffff : depth_sum[23:0]);

    always_ff @(posedge clk) begin
        if (reset) begin
            state <= IDLE;
        end else begin
            case (state)
                IDLE: if (accepted) begin
                    address <= cmd_op == CLEAR_TILE ? 10'b0 : {cmd_y, cmd_x};
                    color <= cmd_color;
                    base_depth <= cmd_depth;
                    depth_equal <= cmd_depth_equal;
                    dx <= cmd_dx;
                    dy <= cmd_dy;
                    case (cmd_op)
                        CLEAR_TILE: state <= CLEAR;
                        WRITE_FRAGMENT: state <= MULTIPLY;
                        READ_PIXEL: state <= READOUT;
                        default: state <= IDLE;
                    endcase
                end
                CLEAR: begin
                    address <= address + 10'd1;
                    if (&address)
                        state <= IDLE;
                end
                MULTIPLY: state <= INTERPOLATE;
                INTERPOLATE: state <= DEPTH_TEST;
                DEPTH_TEST: state <= IDLE;
                READOUT: if (pixel_ready)
                    state <= IDLE;
                default: state <= IDLE;
            endcase
        end
    end
endmodule
