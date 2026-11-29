// Collect little-endian 32-byte TA parameters and emit a triangle stream.
module fes_holly_ta (
    input  logic clk, reset,
    input  logic valid, last,
    output logic ready, idle,
    input  logic [31:0] data,
    output logic triangle_valid,
    input  logic triangle_ready,
    output logic [184:0] triangle,
    output logic [67:0] material,
    output logic [2:1][31:0] triangle_argb,
    output logic signed [2:0][17:0] triangle_u, triangle_v,
    output logic [4:0] list_done,
    output logic fault,
    output logic parameter_progress,
    output logic [31:0] parameter_bytes
);
    typedef struct packed {
        logic signed [15:0] x, y;
        logic [23:0] z;
        logic [31:0] argb;
        logic signed [17:0] u, v;
        logic [8:0] intensity;
    } vertex_t;
    typedef enum logic [2:0] {RECEIVE, INTERPRET, CONVERT, VERTEX, PREPARE, EMIT, RETAIN} state_t;
    state_t state;
    logic [31:0] words [8];
    logic [2:0] beat, list;
    logic list_open, header, submit_mode, float_color_mode, depth_equal, strip_end;
    logic [3:0] strip_size, strip_limit, next_strip_limit, emit_index;
    vertex_t vertices [8], decoded;
    logic signed [25:0] scaled_x, scaled_y, scaled_z;
    logic [31:0] decoded_argb;
    logic gouraud;
    logic position_valid, opaque_mode, texture_mode, translucent_mode, textured;
    logic signed [17:0] decoded_u, decoded_v;
    logic [8:0] decoded_intensity;
    logic [24:0] scaled_intensity;
    logic [30:0] texture_mode_bits;
    logic [1:0] texture_format;
    logic linear_texture;
    logic [31:0] face_color;
    logic [2:0] vertex_index [3];
    logic [31:0] flat_color;

    function automatic logic signed [17:0] uv_fixed(input logic [31:0] bits);
        logic signed [25:0] value;
        value = scaled(bits, 14);
        if (value > 26'sd131071)
            return 18'sd131071;
        if (value < -26'sd131072)
            return -18'sd131072;
        return value[17:0];
    endfunction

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

    function automatic logic [15:0] pack_rgb(input logic [23:0] rgb);
        return {5'(rgb[23:16] >> 3), 6'(rgb[15:8] >> 2), 5'(rgb[7:0] >> 3)};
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
    assign opaque_mode = ((words[0] & 32'h0703_00ff) inside {32'h0, 32'h10, 32'h2}) && list == 0 &&
                        (words[1][31:29] inside {3'd4, 3'd6}) &&
                        words[1][28:27] <= 1 && !words[1][26] &&
                        (words[2] & 32'hfff0_0000) == 32'h2080_0000;
    // Packed untextured ARGB with source-alpha/inverse-source-alpha blending.
    assign translucent_mode = list == 2 && ((words[0] & 32'h0003_00ff) inside {32'h00, 32'h02}) &&
                              (words[1][31:29] inside {3'd4, 3'd6}) &&
                              words[1][28:27] <= 1 && !words[1][26] &&
                              (words[2] & 32'hfff0_0000) == 32'h9490_0000;
    // 32-bit UV intensity or packed Gouraud polygons, direct 16-bit texels, modulate alpha,
    // source-alpha / inverse-source-alpha into the primary tile buffer.
    assign texture_mode = list == 2 && ((words[0] & 32'h0003_00ff) inside {32'h28, 32'h0a}) &&
                          (words[1][31:29] inside {3'd4, 3'd6}) &&
                          words[1][28:27] <= 1 && !words[1][26] &&
                          (words[2] & 32'hfff8_1000) == 32'h9490_0000 &&
                          words[2][14:13] <= 1 && words[2][7:6] == 3 &&
                          words[3][31:30] == 0 && words[3][29:27] <= 3'd2 &&
                          words[3][25:21] == 0;
    assign vertex_index[0] = 3'(emit_index-2);
    assign vertex_index[1] = 3'(emit_index-1);
    assign vertex_index[2] = emit_index[2:0];
    assign scaled_intensity = magnitude(words[6][30:0], 8);
    assign flat_color[31:24] = face_color[31:24];
    for (genvar lane = 0; lane < 3; ++lane) begin : intensity
        (* multstyle = "dsp" *) logic [16:0] intensity_product;
        assign intensity_product = face_color[lane*8+:8] * vertices[vertex_index[2]].intensity;
        assign flat_color[lane*8+:8] = 8'(intensity_product >> 8);
    end
    assign position_valid = scaled_x == 26'($signed(scaled_x[15:0])) &&
                            scaled_y == 26'($signed(scaled_y[15:0])) &&
                            scaled_z[25:24] == 0;
    assign decoded = {scaled_x[15:0], scaled_y[15:0], scaled_z[23:0], decoded_argb, decoded_u, decoded_v, decoded_intensity};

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
                    submit_mode <= opaque_mode || texture_mode || translucent_mode;
                    textured <= texture_mode;
                    gouraud <= words[0][1];
                    texture_format <= words[3][28:27];
                    linear_texture <= words[3][26];
                    texture_mode_bits <= {words[2][13], words[2][18:15], words[2][5:0], words[3][19:0]};
                    face_color <= {channel(words[4]), channel(words[5]), channel(words[6]), channel(words[7])};
                    depth_equal <= words[1][31:29] == 6;
                    float_color_mode <= words[0][4];
                    state <= RECEIVE;
                end else begin
                    scaled_x <= scaled(words[1], 4);
                    scaled_y <= scaled(words[2], 4);
                    scaled_z <= scaled(words[3], 16);
                    decoded_u <= uv_fixed(words[4]);
                    decoded_v <= uv_fixed(words[5]);
                    decoded_intensity <= words[6][31] ? 9'd0 :
                                         (|scaled_intensity[24:8] ? 9'd256 : {1'b0, scaled_intensity[7:0]});
                    decoded_argb <= float_color_mode ?
                        {channel(words[4]), channel(words[5]), channel(words[6]), channel(words[7])} :
                        words[6];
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
                        parameter_bytes <= parameter_bytes + (textured ? 32'd36 + (32'(strip_size) * 32'd24) : 32'd28 + (32'(strip_size) << 4));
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
                    triangle <= {depth_equal, pack_rgb(vertices[emit_index[2:0]].argb[23:0]),
                                 vertices[emit_index[2:0]].z, vertices[3'(emit_index-1)].z,
                                 vertices[3'(emit_index-2)].z,
                                 vertices[emit_index[2:0]].y, vertices[3'(emit_index-1)].y,
                                 vertices[3'(emit_index-2)].y,
                                 vertices[emit_index[2:0]].x, vertices[3'(emit_index-1)].x,
                                 vertices[3'(emit_index-2)].x};
                    material <= {texture_format, linear_texture, list == 2 && (!textured || gouraud), textured, textured ? texture_mode_bits[30] : gouraud, texture_mode_bits[29:20],
                                 gouraud ? vertices[vertex_index[0]].argb :
                                 textured ? flat_color : vertices[vertex_index[2]].argb, texture_mode_bits[19:0]};
                    for (int i = 1; i < 3; ++i)
                        triangle_argb[i] <= vertices[vertex_index[i]].argb;
                    for (int i = 0; i < 3; ++i) begin
                        triangle_u[i] <= vertices[vertex_index[i]].u;
                        triangle_v[i] <= vertices[vertex_index[i]].v;
                    end
                    // Opaque flat polygons currently require constant RGB565.
                    if (list == 0 && !gouraud && (pack_rgb(vertices[vertex_index[2]].argb[23:0]) != pack_rgb(vertices[vertex_index[1]].argb[23:0]) ||
                                      pack_rgb(vertices[vertex_index[2]].argb[23:0]) != pack_rgb(vertices[vertex_index[0]].argb[23:0])))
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
