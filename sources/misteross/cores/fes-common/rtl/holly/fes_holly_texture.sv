// Sample a twiddled ARGB4444 texture through the 64-bit VRAM aperture.
// Texture coordinates are signed Q14. Weight each one by edge * reciprocal W
// before dividing by the sum, so interpolation works on perspective geometry.
module fes_holly_texture (
    input  logic clk, reset,
    input  logic fragment_valid,
    output logic fragment_ready,
    input  logic [2:0][34:0] weights,
    input  logic [2:0][23:0] depth,
    input  logic signed [2:0][17:0] u, v,
    input  logic [62:0] material,
    input  logic half_offset,
    output logic read_valid,
    input  logic read_ready,
    output logic [28:0] read_address,
    input  logic [31:0] read_data,
    output logic color_valid,
    input  logic color_ready,
    output logic [31:0] color
);
    typedef enum logic [4:0] {
        IDLE, NORMALIZE, PRODUCTS, PARTIAL_SUM, SUM, DIVIDE_LOAD, DIVIDE,
        COORDINATES, FOOTPRINT, ADDRESS_UV, TWIDDLE, ADDRESS, FETCH, UNPACK,
        FILTER_PRODUCTS, FILTER_SUM, MODULATE, SHADE, OUTPUT_COLOR
    } state_t;
    state_t state;
    typedef logic signed [38:0] uv_sum_t;
    logic [2:0][58:0] weighted;
    logic [58:0] combined_weights;
    logic [2:0] norm_stage;
    logic [5:0] norm_step;
    logic take_shift;
    (* multstyle = "dsp" *) logic signed [36:0] u_product [3], v_product [3];
    uv_sum_t u_pair, v_pair, u_sum, v_sum;
    logic [19:0] denominator, weight_pair;
    logic divide_v, negative;
    logic [38:0] quotient;
    logic [19:0] remainder;
    logic [20:0] shifted_remainder, difference;
    logic [5:0] divide_bit;
    logic [17:0] quotient_uv;
    logic signed [17:0] fixed_u;
    logic signed [19:0] tex_u, tex_v;
    logic signed [14:0] sample_u, sample_v;
    logic [4:0] fraction_u, fraction_v;
    logic bilinear, flip_u, flip_v, clamp_u, clamp_v;
    logic [3:0] width_log, height_log, minor_log;
    logic [9:0] width_mask, height_mask, minor_mask;
    logic [9:0] wrapped_u, wrapped_v;
    logic [19:0] interleaved, texel_index;
    logic [1:0] tap;
    logic [15:0] texel;
    logic hi_half;
    logic [31:0] taps [4], filtered;
    logic [31:0] row0, row1, filter_a, filter_b, face;
    logic [1:0] filter_pass;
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

    assign {bilinear, flip_u, flip_v, clamp_u, clamp_v} = material[62:58];
    assign width_log = 4'd3 + {1'b0, material[57:55]};
    assign height_log = 4'd3 + {1'b0, material[54:52]};
    assign minor_log = width_log < height_log ? width_log : height_log;
    assign width_mask = (10'b1 << width_log) - 1'b1;
    assign height_mask = (10'b1 << height_log) - 1'b1;
    assign minor_mask = (10'b1 << minor_log) - 1'b1;
    assign face = material[51:20];
    assign fragment_ready = state == IDLE && !reset;
    assign read_valid = state == FETCH && !reset;
    assign color_valid = state == OUTPUT_COLOR && !reset;

    assign combined_weights = weighted[0] | weighted[1] | weighted[2];
    // Normalize all three weights together before narrowing the divider.
    assign norm_step = 6'd32 >> norm_stage;
    assign take_shift = (combined_weights >> (6'd59 - norm_step)) == 0;
    assign shifted_remainder = {remainder, quotient[38]};
    assign difference = shifted_remainder - {1'b0, denominator};
    assign quotient_uv = negative ? -quotient[17:0] : quotient[17:0];

    for (genvar i = 0; i < 10; ++i) begin : morton
        assign interleaved[2*i+:2] = {wrapped_u[i] & minor_mask[i], wrapped_v[i] & minor_mask[i]};
    end

    assign filter_a = filter_pass == 2 ? row0 : taps[{filter_pass[0], 1'b0}];
    assign filter_b = filter_pass == 2 ? row1 : taps[{filter_pass[0], 1'b1}];
    assign inverse_fraction = 6'd32 - fraction;
    assign major_coordinate = width_log > height_log ? wrapped_u : wrapped_v;
    assign fraction = {1'b0, filter_pass == 2 ? fraction_v : fraction_u};
    for (genvar i = 0; i < 4; ++i) begin : channels
        logic [13:0] filter_sum_with_fraction;
        logic [8:0] channel_a, channel_b;
        assign filter_sum_with_fraction = filter_product_a[i] + filter_product_b[i];
        assign filtered_lane[i] = 8'(filter_sum_with_fraction >> 5);
        assign channel_a = {1'b0, filtered[8*i+:8]} + 9'(i == 3 && (&filtered[8*i+:8]));
        assign channel_b = {1'b0, face[8*i+:8]} + 9'(i == 3 && (&face[8*i+:8]));
        always_ff @(posedge clk) begin
            if (state == FILTER_PRODUCTS) begin
                filter_product_a[i] <= filter_a[8*i+:8] * inverse_fraction;
                filter_product_b[i] <= filter_b[8*i+:8] * fraction;
            end
            if (state == MODULATE)
                shade_product[i] <= channel_a * channel_b;
            if (state == SHADE)
                color[8*i+:8] <= shade_product[i][16] ? 8'hff : shade_product[i][15:8];
        end
    end

    for (genvar i = 0; i < 3; ++i) begin : perspective
        (* multstyle = "dsp" *) logic [58:0] initial_weight;
        assign initial_weight = weights[i] * depth[i];
        always_ff @(posedge clk) begin
            if (fragment_valid && fragment_ready)
                weighted[i] <= initial_weight;
            else if (state == NORMALIZE && take_shift)
                weighted[i] <= weighted[i] << norm_step;
            if (state == PRODUCTS) begin
                u_product[i] <= $signed({1'b0, weighted[i][58:41]}) * $signed(u[i]);
                v_product[i] <= $signed({1'b0, weighted[i][58:41]}) * $signed(v[i]);
            end
        end
    end

    always_ff @(posedge clk) begin
        if (reset) begin
            state <= IDLE;
        end else begin
            case (state)
                IDLE: if (fragment_valid) begin
                    norm_stage <= 0;
                    state <= NORMALIZE;
                end
                NORMALIZE: begin
                    norm_stage <= norm_stage + 1'b1;
                    if (norm_stage == 5)
                        state <= PRODUCTS;
                end
                PRODUCTS: state <= PARTIAL_SUM;
                PARTIAL_SUM: begin
                    u_pair <= uv_sum_t'(u_product[0]) + uv_sum_t'(u_product[1]);
                    v_pair <= uv_sum_t'(v_product[0]) + uv_sum_t'(v_product[1]);
                    weight_pair <= {2'b0, weighted[0][58:41]} + {2'b0, weighted[1][58:41]};
                    state <= SUM;
                end
                SUM: begin
                    u_sum <= u_pair + uv_sum_t'(u_product[2]);
                    v_sum <= v_pair + uv_sum_t'(v_product[2]);
                    denominator <= weight_pair + {2'b0, weighted[2][58:41]};
                    divide_v <= 0;
                    state <= DIVIDE_LOAD;
                end
                DIVIDE_LOAD: begin
                    negative <= divide_v ? v_sum[38] : u_sum[38];
                    quotient <= divide_v ? (v_sum[38] ? -v_sum : v_sum) : (u_sum[38] ? -u_sum : u_sum);
                    remainder <= 0;
                    divide_bit <= 38;
                    state <= DIVIDE;
                end
                DIVIDE: begin
                    quotient <= {quotient[37:0], !difference[20]};
                    remainder <= difference[20] ? shifted_remainder[19:0] : difference[19:0];
                    divide_bit <= divide_bit - 1'b1;
                    if (divide_bit == 0)
                        state <= COORDINATES;
                end
                COORDINATES: if (!divide_v) begin
                    fixed_u <= denominator == 0 ? '0 : quotient_uv;
                    divide_v <= 1;
                    state <= DIVIDE_LOAD;
                end else begin
                    // Convert Q14 normalized UV to Q5 texel coordinates.
                    tex_u <= 20'((28'($signed(fixed_u)) <<< width_log) >>> 9);
                    tex_v <= 20'((28'($signed(denominator == 0 ? 18'b0 : quotient_uv)) <<< height_log) >>> 9);
                    state <= FOOTPRINT;
                end
                FOOTPRINT: begin
                    {sample_u, fraction_u} <= tex_u - (bilinear && half_offset ? 20'd16 : 20'd0);
                    {sample_v, fraction_v} <= tex_v - (bilinear && half_offset ? 20'd16 : 20'd0);
                    tap <= 0;
                    state <= ADDRESS_UV;
                end
                ADDRESS_UV: begin
                    wrapped_u <= wrap_coord(sample_u + 15'(tap[0]), width_mask, width_log, clamp_u, flip_u);
                    wrapped_v <= wrap_coord(sample_v + 15'(tap[1]), height_mask, height_log, clamp_v, flip_v);
                    state <= TWIDDLE;
                end
                TWIDDLE: begin
                    // The longer dimension selects a square Morton block.
                    texel_index <= interleaved | (20'(major_coordinate) >> minor_log << {minor_log, 1'b0});
                    state <= ADDRESS;
                end
                ADDRESS: begin
                    read_address <= {6'h08, ({material[19:0], 3'b0} + {2'b0, texel_index[19:1], 2'b0})};
                    hi_half <= texel_index[0];
                    state <= FETCH;
                end
                FETCH: if (read_ready) begin
                    texel <= hi_half ? read_data[31:16] : read_data[15:0];
                    state <= UNPACK;
                end
                UNPACK: begin
                    for (int i = 0; i < 4; ++i) begin
                        taps[tap][8*i+:8] <= {2{texel[4*i+:4]}};
                        if (!bilinear)
                            filtered[8*i+:8] <= {2{texel[4*i+:4]}};
                    end
                    tap <= tap + 1'b1;
                    filter_pass <= 0;
                    state <= !bilinear ? MODULATE : (&tap ? FILTER_PRODUCTS : ADDRESS_UV);
                end
                FILTER_PRODUCTS: state <= FILTER_SUM;
                FILTER_SUM: begin
                    for (int i = 0; i < 4; ++i) begin
                        case (filter_pass)
                            0: row0[8*i+:8] <= filtered_lane[i];
                            1: row1[8*i+:8] <= filtered_lane[i];
                            default: filtered[8*i+:8] <= filtered_lane[i];
                        endcase
                    end
                    filter_pass <= filter_pass + 1'b1;
                    state <= filter_pass == 2 ? MODULATE : FILTER_PRODUCTS;
                end
                MODULATE: state <= SHADE;
                SHADE: state <= OUTPUT_COLOR;
                OUTPUT_COLOR: if (color_ready)
                    state <= IDLE;
                default: state <= IDLE;
            endcase
        end
    end
endmodule
