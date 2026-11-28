// Collect little-endian 32-byte TA parameters and emit an opaque triangle stream.
module fes_holly_ta (
    input  logic clk, reset,
    input  logic valid, last,
    output logic ready, idle,
    input  logic [31:0] data,
    output logic triangle_valid,
    input  logic triangle_ready,
    output logic [184:0] triangle,
    output logic [4:0] list_done,
    output logic fault,
    output logic parameter_progress,
    output logic [31:0] parameter_bytes
);
    typedef struct packed {
        logic signed [15:0] x, y;
        logic [23:0] z;
        logic [15:0] color;
    } vertex_t;
    typedef enum logic [2:0] {RECEIVE, INTERPRET, CONVERT, VERTEX, PREPARE, EMIT, RETAIN} state_t;
    state_t state;
    logic [31:0] words [8];
    logic [2:0] beat, list;
    logic list_open, header, submit_mode, float_color_mode, depth_equal, strip_end;
    logic [3:0] strip_size, strip_limit, next_strip_limit, emit_index;
    vertex_t vertices [8], decoded;
    logic signed [25:0] scaled_x, scaled_y, scaled_z;
    logic [15:0] decoded_color;
    logic position_valid, valid_mode;

    // Values above the output range return an overflow sentinel. Truncate
    // finite fractions toward zero. The source significand is at most 24 bits.
    function automatic logic [24:0] magnitude(input logic [30:0] bits, input logic [7:0] bias);
        logic [8:0] exponent;
        logic [4:0] shift;
        exponent = {1'b0, bits[30:23]} + {1'b0, bias};
        shift = 5'(150 - exponent);
        if (exponent < 127)
            return 0;
        if (exponent > 150)
            return 25'h100_0000;
        return {1'b0, (24'h80_0000 | {1'b0, bits[22:0]})} >> shift;
    endfunction

    function automatic logic signed [25:0] scaled(input logic [31:0] bits, input logic [7:0] bias);
        logic signed [25:0] value;
        value = $signed({1'b0, magnitude(bits[30:0], bias)});
        return bits[31] ? -value : value;
    endfunction

    function automatic logic [7:0] channel(input logic [31:0] bits);
        logic [24:0] value;
        value = magnitude(bits[30:0], 8);
        if (bits[31])
            return 0;
        if (|value[24:8])
            return 8'hff;
        return value[7:0] == 0 ? 8'd0 : value[7:0] - 8'd1;
    endfunction

    function automatic logic [15:0] pack_rgb(input logic [7:0] red, green, blue);
        return {5'(red >> 3), 6'(green >> 2), 5'(blue >> 3)};
    endfunction

    function automatic logic [3:0] strip_length(input logic [1:0] mode);
        case (mode)
            0: return 3;
            1: return 4;
            2: return 6;
            default: return 8;
        endcase
    endfunction

    assign ready = state == RECEIVE && !reset;
    assign idle = ready && beat == 0;
    assign triangle_valid = state == EMIT && !reset;
    assign next_strip_limit = strip_length(words[0][19:18]);
    assign valid_mode = (words[0] & 32'h0703_00ef) == 0 && list == 0 &&
                        (words[1][31:29] inside {3'd4, 3'd6}) &&
                        words[1][28:27] <= 1 && !words[1][26] &&
                        (words[2] & 32'hfff0_0000) == 32'h2080_0000;
    assign position_valid = scaled_x == 26'($signed(scaled_x[15:0])) &&
                            scaled_y == 26'($signed(scaled_y[15:0])) &&
                            scaled_z[25:24] == 0;
    assign decoded = {scaled_x[15:0], scaled_y[15:0], scaled_z[23:0], decoded_color};

    always_ff @(posedge clk) begin
        list_done <= 0;
        parameter_progress <= 0;
        if (reset) begin
            state <= RECEIVE;
            beat <= 0;
            list <= 0;
            list_open <= 0;
            header <= 0;
            strip_size <= 0;
            strip_limit <= 3;
            parameter_bytes <= 0;
            fault <= 0;
        end else begin
            case (state)
                RECEIVE: if (valid) begin
                    words[beat] <= data;
                    if (last != (&beat)) begin
                        fault <= 1;
                        beat <= 0;
                    end else begin
                        beat <= beat + 1'b1;
                        if (last)
                            state <= INTERPRET;
                    end
                end
                INTERPRET: begin
                    state <= RECEIVE;
                    case (words[0][31:29])
                        0: if (strip_size == 0) begin
                            if (list <= 4)
                                list_done[list] <= 1;
                            header <= 0;
                            list_open <= 0;
                            list <= 0;
                        end else begin
                            fault <= 1;
                            strip_size <= 0;
                        end
                        4: if (strip_size == 0) begin
                            list <= list_open ? list : words[0][26:24];
                            list_open <= 1;
                            header <= 1;
                            if (words[0][23])
                                strip_limit <= next_strip_limit;
                            state <= CONVERT;
                        end else fault <= 1;
                        7: if (header && submit_mode) begin
                            strip_end <= words[0][28];
                            state <= CONVERT;
                        end else fault <= 1;
                        default: fault <= 1;
                    endcase
                end
                CONVERT: if (words[0][31:29] == 4) begin
                    // Dummy headers in empty lists do not need renderable modes.
                    submit_mode <= valid_mode;
                    depth_equal <= words[1][31:29] == 6;
                    float_color_mode <= words[0][4];
                    state <= RECEIVE;
                end else begin
                    scaled_x <= scaled(words[1], 4);
                    scaled_y <= scaled(words[2], 4);
                    scaled_z <= scaled(words[3], 16);
                    decoded_color <= float_color_mode ?
                        pack_rgb(channel(words[5]), channel(words[6]), channel(words[7])) :
                        pack_rgb(words[6][23:16], words[6][15:8], words[6][7:0]);
                    state <= VERTEX;
                end
                VERTEX: if (!position_valid) begin
                    fault <= 1;
                    strip_size <= 0;
                    state <= RECEIVE;
                end else begin
                    vertices[strip_size[2:0]] <= decoded;
                    strip_size <= strip_size + 1'b1;
                    if ((strip_end || strip_size + 4'd1 == strip_limit) && strip_size >= 2) begin
                        parameter_bytes <= parameter_bytes + 32'd28 + (32'(strip_size) << 4);
                        parameter_progress <= 1;
                        emit_index <= 2;
                        state <= PREPARE;
                    end else if (strip_end) begin
                        fault <= 1;
                        strip_size <= 0;
                        state <= RECEIVE;
                    end else state <= RECEIVE;
                end
                PREPARE: begin
                    triangle <= {depth_equal, vertices[emit_index[2:0]].color,
                                 vertices[emit_index[2:0]].z, vertices[3'(emit_index-1)].z,
                                 vertices[3'(emit_index-2)].z,
                                 vertices[emit_index[2:0]].y, vertices[3'(emit_index-1)].y,
                                 vertices[3'(emit_index-2)].y,
                                 vertices[emit_index[2:0]].x, vertices[3'(emit_index-1)].x,
                                 vertices[3'(emit_index-2)].x};
                    // This first renderer supports a constant color per strip.
                    if (vertices[emit_index[2:0]].color != vertices[3'(emit_index-1)].color ||
                        vertices[emit_index[2:0]].color != vertices[3'(emit_index-2)].color)
                        fault <= 1;
                    state <= EMIT;
                end
                EMIT: if (triangle_ready) begin
                    emit_index <= emit_index + 1'b1;
                    state <= emit_index + 4'd1 == strip_size ? RETAIN : PREPARE;
                end
                RETAIN: begin
                    vertices[0] <= vertices[3'(strip_size-2)];
                    vertices[1] <= vertices[3'(strip_size-1)];
                    strip_size <= strip_end ? 0 : 2;
                    state <= RECEIVE;
                end
                default: state <= RECEIVE;
            endcase
        end
    end
endmodule
