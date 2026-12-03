// Sample a direct-color 16-bit texture through the 64-bit VRAM aperture.
// Texture coordinates are signed Q14. Weight each one by edge * reciprocal W
// before dividing by the sum, so interpolation works on perspective geometry.
module fes_holly_texture (
    output logic perspective_dividing,
    input  logic clk, reset, invalidate_all, write_valid,
    input  logic [24:2] write_word,
    input  logic fragment_valid,
    output logic fragment_ready,
    input  logic [2:0][34:0] weights,
    input  logic [2:0][23:0] depth,
    input  logic signed [2:0][17:0] u, v,
    input  logic [62:0] material,
    input  logic [1:0] texture_format,
    input  logic linear_texture, packed_gouraud, half_offset,
    input  logic [2:0][31:0] vertex_colors,
    input  logic [2:0][23:0] vertex_offsets,
    output logic read_valid,
    input  logic read_ready,
    output logic [28:0] read_address,
    input  logic [255:0] read_data,
    output logic color_valid,
    input  logic color_ready,
    output logic [31:0] color
);
    typedef enum logic [3:0] {
        IDLE, WEIGHT_GROUPS, GROUP_SHIFT, BIT_SHIFT,
        PRODUCTS, PARTIAL_SUM, SUM, DIVIDE_LOAD
    } perspective_state_t;
    typedef enum logic [3:0] {
        WAIT_UV, FETCH, FILTER_PRODUCTS, FILTER_SUM, MODULATE, SHADE, OUTPUT_COLOR, ROW_SUM, QUAD_ROW1
    } sample_state_t;
    perspective_state_t perspective_state;
    sample_state_t sample_state;
    typedef enum logic [1:0] {DIVIDER_IDLE, DIVIDING, POINT_ROUND, COORDINATES} divider_state_t;
    divider_state_t divider_state;
    assign perspective_dividing = divider_state == DIVIDING;
    typedef logic signed [44:0] uv_sum_t;
    logic [2:0][58:0] weighted;
    logic [58:0] combined_weights;
    logic [63:0] grouped_weights;
    logic [7:0] occupied_groups;
    logic [2:0] group_shift, bit_shift;
    (* multstyle = "dsp" *) logic signed [42:0] u_product [3], v_product [3];
    uv_sum_t u_pair, v_pair, u_sum, v_sum;
    logic [25:0] denominator, weight_pair;
    logic [3:0] divide_digit, tail_digits;
    wire [3:0] max_texture_log = width_log > height_log ? width_log : height_log;
    wire [3:0] point_tail_digits = (4'd14 - max_texture_log) >> 1;
    wire constant_shade = vertex_colors[0] == vertex_colors[1] && vertex_colors[0] == vertex_colors[2] &&
                          vertex_offsets[0] == vertex_offsets[1] && vertex_offsets[0] == vertex_offsets[2];
    wire interpolate_shade = packed_gouraud && !constant_shade;
    logic [25:0] divisor;
    logic [27:0] triple_divisor;
    logic [2:0][23:0] color_weights;
    logic signed [1:0][17:0] fixed_uv;
    logic signed [19:0] tex_u, tex_v;
    logic signed [14:0] sample_u, sample_v;
    logic [4:0] fraction_u, fraction_v;
    logic bilinear, flip_u, flip_v, clamp_u, clamp_v;
    logic [3:0] width_log, height_log, minor_log;
    logic [9:0] width_mask, height_mask, minor_mask;
    logic [9:0] wrapped_u, wrapped_v;
    logic [19:0] interleaved, texel_index;
    logic [2:0] request_count, address_valid;
    logic [1:0] response_tap;
    logic advance_address, cache_ready, texel_valid;
    logic [22:1] word_address;
    logic [15:0] texel;
    logic [3:1][15:0] adjacent_texels;
    logic quad_mode;
    logic [3:1][3:0] quad_offsets;
    logic [1:0][31:0] quad_row1;
    logic [31:0] expanded_texel;
    logic [31:0] left_texel, filtered;
    logic [31:0] row0, row1, filter_a, filter_b, face;
    logic first_row_pending;
    wire point_response = sample_state == FETCH && texel_valid && !bilinear;
    wire quad_response = sample_state == FETCH && texel_valid && quad_mode;
    wire horizontal_pair = sample_state == FETCH && bilinear && texel_valid &&
                           (quad_mode || response_tap[0]);
    logic [5:0] fraction, inverse_fraction;
    logic [9:0] major_coordinate;
    logic [7:0] filtered_lane [4];
    (* multstyle = "dsp" *) logic [13:0] filter_product_a [4], filter_product_b [4];
    (* multstyle = "dsp" *) logic [17:0] shade_product [4];

    function automatic logic [9:0] wrap_coord(
        input logic signed [14:0] coordinate,
        input logic [9:0] mask,
        input logic [3:0] size_log,
        input logic clamp, flip
    );
        logic [9:0] wrapped;
        wrapped = coordinate[9:0] & mask;
        if (clamp && coordinate < 0)
            return 0;
        if (clamp && ($unsigned(coordinate) >> size_log) != 0)
            return mask;
        return flip && coordinate[size_log] ? wrapped ^ mask : wrapped;
    endfunction

    function automatic logic [2:0] leading_empty(input logic [7:0] bits);
        casez (bits)
            8'b1???????: return 0;
            8'b01??????: return 1;
            8'b001?????: return 2;
            8'b0001????: return 3;
            8'b00001???: return 4;
            8'b000001??: return 5;
            8'b0000001?: return 6;
            default: return 7;
        endcase
    endfunction

    assign {bilinear, flip_u, flip_v, clamp_u, clamp_v} = material[62:58];
    assign width_log = 4'd3 + {1'b0, material[57:55]};
    assign height_log = 4'd3 + {1'b0, material[54:52]};
    assign minor_log = width_log < height_log ? width_log : height_log;
    assign width_mask = (10'b1 << width_log) - 1'b1;
    assign height_mask = (10'b1 << height_log) - 1'b1;
    assign minor_mask = (10'b1 << minor_log) - 1'b1;
    logic [55:0] interpolated_color;
    logic [23:0] sample_offset;
    // Use the normalized reciprocal-depth weights from the UV pipeline.
    // During the last eight divider cycles, accumulate one ARGB bit per lane.
    for (genvar c = 0; c < 7; ++c) begin : gouraud_channel
        logic [25:0] remainder;
        logic [27:0] sum, color_divisor;
        logic [7:0] quotient;
        logic [2:0][7:0] vertex_channel;
        for (genvar vertex = 0; vertex < 3; ++vertex) begin : input_channel
            if (c < 4) begin : base_color
                assign vertex_channel[vertex] = vertex_colors[vertex][8*c+:8];
            end else begin : offset_color
                assign vertex_channel[vertex] = vertex_offsets[vertex][8*(c-4)+:8];
            end
        end
        assign color_divisor = {2'b0, divisor};
        always_comb begin
            sum = {1'b0, remainder, 1'b0};
            for (int i = 0; i < 3; ++i)
                if (vertex_channel[i][divide_digit[2:0]])
                    sum += {4'b0, color_weights[i]};
        end
        always_ff @(posedge clk) begin
            if (perspective_state == DIVIDE_LOAD) begin
                remainder <= 0;
                quotient <= 0;
            end else if (perspective_dividing && interpolate_shade && divide_digit < 8) begin
                if (sum >= (color_divisor << 1)) begin
                    remainder <= 26'(sum - (color_divisor << 1));
                    quotient <= (quotient << 1) + 8'd2;
                end else if (sum >= color_divisor) begin
                    remainder <= 26'(sum - color_divisor);
                    quotient <= (quotient << 1) + 8'd1;
                end else begin
                    remainder <= sum[25:0];
                    quotient <= quotient << 1;
                end
            end
        end
        assign interpolated_color[8*c+:8] = quotient;
    end
    assign fragment_ready = perspective_state == IDLE && !reset;
    assign color_valid = sample_state == OUTPUT_COLOR && !reset;

    assign combined_weights = weighted[0] | weighted[1] | weighted[2];
    // Find the coarse and fine shifts with separate registered stages.
    assign grouped_weights = {combined_weights, 5'b0};
    for (genvar group = 0; group < 8; ++group) begin : weight_groups
        assign occupied_groups[group] = |grouped_weights[8*group+:8];
    end
    // The weighted average fits in signed Q14. The high dividend bits
    // are the initial remainder, so only the 18 result bits need iteration.
    for (genvar axis = 0; axis < 2; ++axis) begin : divide_uv
        uv_sum_t numerator, magnitude;
        logic negative;
        logic [17:0] quotient;
        logic [25:0] remainder;
        // Radix four emits two exact quotient bits per clock. The three
        // trial subtractions run in parallel against registered multiples.
        logic [27:0] shifted_remainder;
        logic [28:0] minus_one, minus_two, minus_three;
        wire unused_high = &{1'b0, minus_one[27:26], minus_two[27:26], minus_three[27:26]};
        logic [1:0] digit;
        logic [25:0] next_remainder;
        logic [17:0] point_magnitude;
        wire [3:0] tail_bits = {tail_digits[2:0], 1'b0};
        wire [17:0] unread_dividend = quotient >> (5'd18 - {1'b0, tail_bits});
        wire [35:0] unread_remainder = (36'(remainder) << tail_bits) | 36'(unread_dividend);
        wire [17:0] result_magnitude = tail_digits == 0 ? quotient : point_magnitude;

        assign numerator = axis == 0 ? u_sum : v_sum;
        assign magnitude = numerator[44] ? -numerator : numerator;
        assign shifted_remainder = {remainder, quotient[17:16]};
        assign minus_one = {1'b0, shifted_remainder} - {3'b0, divisor};
        assign minus_two = {1'b0, shifted_remainder} - {2'b0, divisor, 1'b0};
        assign minus_three = {1'b0, shifted_remainder} - {1'b0, triple_divisor};
        always_comb begin
            if (!minus_three[28]) begin
                digit = 3;
                next_remainder = minus_three[25:0];
            end else if (!minus_two[28]) begin
                digit = 2;
                next_remainder = minus_two[25:0];
            end else if (!minus_one[28]) begin
                digit = 1;
                next_remainder = minus_one[25:0];
            end else begin
                digit = 0;
                next_remainder = shifted_remainder[25:0];
            end
        end

        always_ff @(posedge clk) begin
            if (perspective_state == DIVIDE_LOAD) begin
                negative <= numerator[44];
                quotient <= magnitude[17:0];
                remainder <= 26'(magnitude >> 18);
            end
            if (perspective_dividing) begin
                quotient <= {quotient[15:0], digit};
                remainder <= next_remainder;
            end
            // Point filtering cannot observe the low UV bits except when
            // negating a coordinate. Preserve whether any skipped quotient
            // bit was nonzero so signed right shifts still round correctly.
            if (divider_state == POINT_ROUND)
                point_magnitude <= (quotient << tail_bits) | 18'(unread_remainder >= 36'(divisor));
        end
        assign fixed_uv[axis] = divisor == 0 ? '0 : (negative ? -result_magnitude : result_magnitude);
    end

    assign tex_u = 20'((28'($signed(fixed_uv[0])) <<< width_log) >>> 9);
    assign tex_v = 20'((28'($signed(fixed_uv[1])) <<< height_log) >>> 9);
    wire [9:0] next_u = wrap_coord(sample_u + 15'(request_count[0]), width_mask, width_log, clamp_u, flip_u);
    wire [9:0] next_v = wrap_coord(sample_v + 15'(request_count[1]), height_mask, height_log, clamp_v, flip_v);
    wire [9:0] right_u = wrap_coord(sample_u + 15'sd1, width_mask, width_log, clamp_u, flip_u);
    wire [9:0] lower_v = wrap_coord(sample_v + 15'sd1, height_mask, height_log, clamp_v, flip_v);
    wire [2:0] tap_count = bilinear && !quad_mode ? 3'd4 : 3'd1;
    assign advance_address = sample_state == FETCH && (!address_valid[2] || cache_ready);

    fes_holly_texture_cache cache (
        .clk, .reset, .invalidate_all, .write_valid, .write_word,
        .request_valid(address_valid[2] && sample_state == FETCH),
        .request_ready(cache_ready), .request_address(word_address),
        .request_quad(quad_mode), .request_adjacent(quad_offsets),
        .response_valid(texel_valid), .response_data(texel), .response_adjacent(adjacent_texels),
        .read_valid, .read_ready, .read_address, .read_data
    );

    for (genvar i = 0; i < 10; ++i) begin : morton
        assign interleaved[2*i+:2] = {wrapped_u[i] & minor_mask[i], wrapped_v[i] & minor_mask[i]};
    end

    // Expand to ARGB8888 before filtering so alpha follows the same taps as RGB.
    function automatic logic [31:0] expand_texel(input logic [15:0] pixel, input logic [1:0] format);
        case (format)
            0: return {{8{pixel[15]}}, pixel[14:10], pixel[14:12],
                       pixel[9:5], pixel[9:7], pixel[4:0], pixel[4:2]};
            1: return {8'hff, pixel[15:11], pixel[15:13],
                       pixel[10:5], pixel[10:9], pixel[4:0], pixel[4:2]};
            default: return {pixel[15:12], pixel[15:12], pixel[11:8], pixel[11:8],
                             pixel[7:4], pixel[7:4], pixel[3:0], pixel[3:0]};
        endcase
    endfunction
    assign expanded_texel = expand_texel(texel, texture_format);

    // Share the horizontal and vertical filter DSPs. A gathered quad feeds
    // its first row on arrival, then its already captured second row.
    always_comb begin
        case (sample_state)
            FETCH: begin
                filter_a = quad_mode ? expanded_texel : left_texel;
                filter_b = quad_mode ? expand_texel(adjacent_texels[1], texture_format) : expanded_texel;
            end
            QUAD_ROW1: begin
                filter_a = quad_row1[0];
                filter_b = quad_row1[1];
            end
            default: begin
                filter_a = row0;
                filter_b = row1;
            end
        endcase
    end
    assign inverse_fraction = 6'd32 - fraction;
    assign major_coordinate = width_log > height_log ? wrapped_u : wrapped_v;
    assign fraction = {1'b0, (sample_state inside {FETCH, QUAD_ROW1}) ? fraction_u : fraction_v};
    for (genvar i = 0; i < 4; ++i) begin : channels
        logic [13:0] filter_sum_with_fraction;
        logic [8:0] channel_a, channel_b;
        assign filter_sum_with_fraction = filter_product_a[i] + filter_product_b[i];
        assign filtered_lane[i] = 8'(filter_sum_with_fraction >> 5);
        wire [7:0] texture_lane = point_response ? expanded_texel[8*i+:8] : filtered[8*i+:8];
        assign channel_a = {1'b0, texture_lane} + 9'(i == 3 && (&texture_lane));
        assign channel_b = {1'b0, face[8*i+:8]} + 9'(&face[8*i+:8]);
        logic [8:0] shaded;
        if (i < 3) begin : rgb
            assign shaded = {1'b0, shade_product[i][15:8]} + {1'b0, sample_offset[8*i+:8]};
        end else begin : alpha
            assign shaded = shade_product[i][16:8];
        end
        always_ff @(posedge clk) begin
            if (horizontal_pair || sample_state inside {QUAD_ROW1, FILTER_PRODUCTS}) begin
                filter_product_a[i] <= filter_a[8*i+:8] * inverse_fraction;
                filter_product_b[i] <= filter_b[8*i+:8] * fraction;
            end
            if (sample_state == MODULATE || point_response)
                shade_product[i] <= channel_a * channel_b;
            if (sample_state == SHADE)
                color[8*i+:8] <= shaded[8] ? 8'hff : shaded[7:0];
        end
    end

    for (genvar i = 0; i < 3; ++i) begin : perspective
        (* multstyle = "dsp" *) logic [58:0] initial_weight;
        assign initial_weight = weights[i] * depth[i];
        always_ff @(posedge clk) begin
            if (fragment_valid && fragment_ready)
                weighted[i] <= initial_weight;
            else if (perspective_state == GROUP_SHIFT)
                weighted[i] <= weighted[i] << {group_shift, 3'b0};
            else if (perspective_state == BIT_SHIFT)
                weighted[i] <= weighted[i] << bit_shift;
            if (perspective_state == PRODUCTS) begin
                u_product[i] <= $signed({1'b0, weighted[i][58:35]}) * $signed(u[i]);
                v_product[i] <= $signed({1'b0, weighted[i][58:35]}) * $signed(v[i]);
            end
        end
    end

    always_ff @(posedge clk) begin
        if (reset) begin
            perspective_state <= IDLE;
        end else begin
            case (perspective_state)
                IDLE: if (fragment_valid)
                    perspective_state <= WEIGHT_GROUPS;
                WEIGHT_GROUPS: begin
                    group_shift <= leading_empty(occupied_groups);
                    perspective_state <= GROUP_SHIFT;
                end
                GROUP_SHIFT: begin
                    bit_shift <= leading_empty(grouped_weights[{~group_shift, 3'b0}+:8]);
                    perspective_state <= BIT_SHIFT;
                end
                BIT_SHIFT: perspective_state <= PRODUCTS;
                PRODUCTS: perspective_state <= PARTIAL_SUM;
                PARTIAL_SUM: begin
                    u_pair <= uv_sum_t'(u_product[0]) + uv_sum_t'(u_product[1]);
                    v_pair <= uv_sum_t'(v_product[0]) + uv_sum_t'(v_product[1]);
                    weight_pair <= {2'b0, weighted[0][58:35]} + {2'b0, weighted[1][58:35]};
                    perspective_state <= SUM;
                end
                SUM: begin
                    u_sum <= u_pair + uv_sum_t'(u_product[2]);
                    v_sum <= v_pair + uv_sum_t'(v_product[2]);
                    denominator <= weight_pair + {2'b0, weighted[2][58:35]};
                    if (divider_state == DIVIDER_IDLE ||
                        (divider_state == COORDINATES && sample_state == WAIT_UV))
                        perspective_state <= DIVIDE_LOAD;
                end
                DIVIDE_LOAD: perspective_state <= IDLE;
                default: perspective_state <= IDLE;
            endcase
        end
    end

    // Capture a whole fragment at the boundary so normalization and DSP
    // products can run on its successor while this quotient is in flight.
    always_ff @(posedge clk) begin
        if (reset) begin
            divider_state <= DIVIDER_IDLE;
        end else if (perspective_state == DIVIDE_LOAD) begin
            divisor <= denominator;
            triple_divisor <= {2'b0, denominator} + {1'b0, denominator, 1'b0};
            for (int i = 0; i < 3; i++)
                color_weights[i] <= weighted[i][58:35];
            divide_digit <= 8;
            tail_digits <= bilinear || interpolate_shade ? 4'd0 : point_tail_digits;
            divider_state <= DIVIDING;
        end else if (perspective_dividing) begin
            divide_digit <= divide_digit - 1'b1;
            if (divide_digit == tail_digits)
                divider_state <= tail_digits == 0 ? COORDINATES : POINT_ROUND;
        end else if (divider_state == POINT_ROUND) begin
            divider_state <= COORDINATES;
        end else if (divider_state == COORDINATES && sample_state == WAIT_UV) begin
            divider_state <= DIVIDER_IDLE;
        end
    end

    // Run coordinate addressing, cache lookups and filtering while the
    // perspective stage works on the following fragment.
    always_ff @(posedge clk) begin
        if (reset) begin
            address_valid <= '0;
        end else if (advance_address) begin
            address_valid <= {address_valid[1:0], request_count < tap_count};
            if (request_count < tap_count) begin
                wrapped_u <= next_u;
                wrapped_v <= next_v;
                // For an aligned twiddled texture one line is a 4x4
                // Morton block. Compare wrapped coordinates so flips,
                // clamping and edges retain the same address semantics.
                if (request_count == 0) begin
                    quad_mode <= bilinear && !linear_texture && material[1:0] == 0 &&
                                 next_u[9:2] == right_u[9:2] && next_v[9:2] == lower_v[9:2];
                    quad_offsets[1] <= {right_u[1], next_v[1], right_u[0], next_v[0]};
                    quad_offsets[2] <= {next_u[1], lower_v[1], next_u[0], lower_v[0]};
                    quad_offsets[3] <= {right_u[1], lower_v[1], right_u[0], lower_v[0]};
                end
                request_count <= request_count + 1'b1;
            end
            texel_index <= linear_texture ? ((20'(wrapped_v) << width_log) | 20'(wrapped_u)) :
                           interleaved | (20'(major_coordinate) >> minor_log << {minor_log, 1'b0});
            word_address <= {material[19:0], 2'b0} + {2'b0, texel_index};
        end else if (sample_state == WAIT_UV) begin
            address_valid <= '0;
            request_count <= 0;
            quad_mode <= 0;
        end
    end

    always_ff @(posedge clk) begin
        first_row_pending <= !reset && horizontal_pair && !response_tap[1];
        if (first_row_pending)
            for (int i = 0; i < 4; ++i) row0[8*i+:8] <= filtered_lane[i];
        if (reset) begin
            sample_state <= WAIT_UV;
        end else begin
            case (sample_state)
                WAIT_UV: if (divider_state == COORDINATES) begin
                    face <= !packed_gouraud || divisor == 0 ? material[51:20] :
                            interpolate_shade ? interpolated_color[31:0] : vertex_colors[0];
                    sample_offset <= interpolate_shade && divisor != 0 ? interpolated_color[55:32] : vertex_offsets[0];
                    {sample_u, fraction_u} <= tex_u - (bilinear && half_offset ? 20'd16 : 20'd0);
                    {sample_v, fraction_v} <= tex_v - (bilinear && half_offset ? 20'd16 : 20'd0);
                    response_tap <= 0;
                    sample_state <= FETCH;
                end
                FETCH: if (texel_valid) begin
                    if (!response_tap[0]) left_texel <= expanded_texel;
                    response_tap <= response_tap + 1'b1;
                    if (!bilinear) begin
                        sample_state <= SHADE;
                    end else if (quad_response) begin
                        quad_row1[0] <= expand_texel(adjacent_texels[2], texture_format);
                        quad_row1[1] <= expand_texel(adjacent_texels[3], texture_format);
                        sample_state <= QUAD_ROW1;
                    end else if (&response_tap) begin
                        sample_state <= ROW_SUM;
                    end
                end
                QUAD_ROW1: sample_state <= ROW_SUM;
                ROW_SUM: begin
                    for (int i = 0; i < 4; ++i) row1[8*i+:8] <= filtered_lane[i];
                    sample_state <= FILTER_PRODUCTS;
                end
                FILTER_PRODUCTS: sample_state <= FILTER_SUM;
                FILTER_SUM: begin
                    for (int i = 0; i < 4; ++i) filtered[8*i+:8] <= filtered_lane[i];
                    sample_state <= MODULATE;
                end
                MODULATE: sample_state <= SHADE;
                SHADE: sample_state <= OUTPUT_COLOR;
                OUTPUT_COLOR: if (color_ready)
                    sample_state <= WAIT_UV;
                default: sample_state <= WAIT_UV;
            endcase
        end
    end
endmodule
