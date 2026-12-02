// Generates covered fragments for one tile. Vertices use signed 12.14
// coordinates relative to the tile, with unsigned 32-bit reciprocal depth.
module fes_holly_triangle (
    input  logic clk, reset,
    input  logic tri_valid, skip_depth,
    input logic [9:0] span_first,
    input logic [4:0] span_last_x,
    output logic tri_ready,
    input  logic signed [2:0][25:0] tri_x, tri_y,
    input  logic [2:0][31:0] tri_depth,
    output logic fragment_valid,
    input  logic fragment_ready,
    output logic [4:0] fragment_x, fragment_y,
    output logic [31:0] fragment_depth,
    output logic [34:0] triangle_area,
    output logic [2:0][34:0] fragment_weights
);
    typedef logic signed [40:0] edge_t;
    typedef logic signed [68:0] numerator_t;
    typedef logic signed [80:0] plane_t;
    typedef enum logic [3:0] {
        IDLE, EDGE_DELTA, EDGE_PRODUCTS, EDGE_COEFFICIENTS, ORIENT,
        DEPTH_PRODUCTS, DEPTH_SUM, DIVIDE_LOAD, DIVIDE, DIVIDE_SAVE, WALK
    } state_t;
    state_t state;

    logic signed [2:0][25:0] vx, vy;
    logic [2:0][31:0] vz;
    logic signed [26:0] dx [3], dy [3], ox [3], oy [3];
    logic signed [26:0] area_x, area_y;
    (* multstyle = "dsp" *) logic signed [53:0] products_x [3], products_y [3];
    (* multstyle = "dsp" *) logic signed [53:0] area_a, area_b;
    typedef logic signed [54:0] setup_edge_t;
    edge_t area, edge_origin [3], edge_dx [3], edge_dy [3];
    logic [2:0] top_left, covered;
    edge_t edge_row [3], edge_value [3];
    logic [1:0] coefficient;
    logic signed [34:0] weight [3];
    (* multstyle = "dsp" *) numerator_t depth_product [3];
    numerator_t depth_numerator;

    logic [80:0] quotient;
    logic [34:0] remainder;
    logic [35:0] shifted_remainder, trial_remainder;
    logic [6:0] divide_bit;
    logic quotient_bit, negative;
    plane_t signed_quotient, depth_row, depth_value, depth_dx, depth_dy, next_row_depth;
    logic advance, new_row;

    // Use all subpixel weight bits for triangles whose area fits the
    // interpolation interface. An inside edge is bounded by the area.
    logic large_area;
    always_ff @(posedge clk)
        if (state == DEPTH_PRODUCTS && coefficient == 0)
            large_area <= |area[40:35];
    assign triangle_area = large_area ? area[40:6] : area[34:0];
    assign tri_ready = state == IDLE && !reset;
    assign fragment_valid = state == WALK && (&covered) && !reset;
    assign advance = state == WALK && (!fragment_valid || fragment_ready);
    logic [9:0] first_pixel;
    logic [4:0] last_x;
    wire signed [26:0] center_x = $signed({8'b0,first_pixel[4:0],1'b1,13'b0});
    wire signed [26:0] center_y = $signed({8'b0,first_pixel[9:5],1'b1,13'b0});
    assign new_row = &fragment_x;
    assign next_row_depth = depth_row + depth_dy;
    // Q12 coefficients each truncate toward zero. Saturate after interpolation.
    assign fragment_depth = depth_value[80] ? 32'b0 :
                            (|depth_value[79:44] ? 32'hffff_ffff : depth_value[43:12]);
    assign shifted_remainder = {remainder, quotient[80]};
    assign trial_remainder = shifted_remainder - {1'b0, area[40:6]};
    assign quotient_bit = !trial_remainder[35];
    assign signed_quotient = negative ? -plane_t'(quotient) : plane_t'(quotient);

    for (genvar i = 0; i < 3; ++i) begin : edges
        localparam int NEXT = (i + 1) % 3;
        localparam int OPPOSITE = (i + 2) % 3;
        assign fragment_weights[OPPOSITE] = large_area ? edge_value[i][40:6] : edge_value[i][34:0];
        assign covered[i] = !edge_value[i][40] && (edge_value[i] != 0 || top_left[i]);
        assign weight[i] = coefficient == 0 ? edge_origin[i][40:6] :
                           coefficient == 1 ? edge_dx[i][40:6] : edge_dy[i][40:6];

        always_ff @(posedge clk) begin
            if (state == EDGE_DELTA) begin
                dx[i] <= 27'($signed(vx[NEXT])) - 27'($signed(vx[i]));
                dy[i] <= 27'($signed(vy[NEXT])) - 27'($signed(vy[i]));
                ox[i] <= center_x - 27'($signed(vx[i]));
                oy[i] <= center_y - 27'($signed(vy[i]));
            end
            if (state == EDGE_PRODUCTS) begin
                products_x[i] <= dx[i] * oy[i];
                products_y[i] <= dy[i] * ox[i];
            end
            if (state == EDGE_COEFFICIENTS) begin
                edge_origin[i] <= edge_t'((setup_edge_t'(products_x[i]) - setup_edge_t'(products_y[i])) >>> 14);
                edge_dx[i] <= -edge_t'(dy[i]);
                edge_dy[i] <= edge_t'(dx[i]);
                // Y grows down; top and left edges include pixels on the edge.
                top_left[i] <= dy[i] < 0 || (dy[i] == 0 && dx[i] > 0);
            end
            if (state == ORIENT) begin
                if (area[40]) begin
                    edge_origin[i] <= -edge_origin[i];
                    edge_dx[i] <= -edge_dx[i];
                    edge_dy[i] <= -edge_dy[i];
                    top_left[i] <= !top_left[i];
                end
                edge_row[i] <= area[40] ? -edge_origin[i] : edge_origin[i];
                edge_value[i] <= area[40] ? -edge_origin[i] : edge_origin[i];
            end
            if (state == DEPTH_PRODUCTS)
                depth_product[i] <= weight[i] * $signed({1'b0, vz[OPPOSITE]});
            if (advance) begin
                if (new_row) begin
                    edge_row[i] <= edge_row[i] + edge_dy[i];
                    edge_value[i] <= edge_row[i] + edge_dy[i];
                end else begin
                    edge_value[i] <= edge_value[i] + edge_dx[i];
                end
            end
        end
    end

    always_ff @(posedge clk) begin
        if (state == EDGE_DELTA) begin
            area_x <= 27'($signed(vx[2])) - 27'($signed(vx[0]));
            area_y <= 27'($signed(vy[2])) - 27'($signed(vy[0]));
        end
        if (state == EDGE_PRODUCTS) begin
            area_a <= dx[0] * area_y;
            area_b <= dy[0] * area_x;
        end
        if (state == EDGE_COEFFICIENTS)
            area <= edge_t'((setup_edge_t'(area_a) - setup_edge_t'(area_b)) >>> 14);
        if (state == ORIENT && area[40])
            area <= -area;
        if (state == DEPTH_SUM)
            depth_numerator <= depth_product[0] + depth_product[1] + depth_product[2];
        if (state == DIVIDE_LOAD) begin
            negative <= depth_numerator[68];
            quotient <= {(depth_numerator[68] ? -depth_numerator : depth_numerator), 12'b0};
            remainder <= 0;
            divide_bit <= 80;
        end
        if (state == DIVIDE) begin
            quotient <= {quotient[79:0], quotient_bit};
            remainder <= quotient_bit ? trial_remainder[34:0] : shifted_remainder[34:0];
            divide_bit <= divide_bit - 1'b1;
        end
        if (state == DIVIDE_SAVE) begin
            case (coefficient)
                0: begin
                    depth_row <= signed_quotient;
                    depth_value <= signed_quotient;
                end
                1: depth_dx <= signed_quotient;
                2: depth_dy <= signed_quotient;
                default: ;
            endcase
        end
        if (advance) begin
            if (new_row) begin
                depth_row <= next_row_depth;
                depth_value <= next_row_depth;
            end else begin
                depth_value <= depth_value + depth_dx;
            end
        end
    end

    always_ff @(posedge clk) begin
        if (reset) begin
            state <= IDLE;
            fragment_x <= 0;
            fragment_y <= 0;
            coefficient <= 0;
        end else begin
            case (state)
                IDLE: if (tri_valid) begin
                    first_pixel <= span_first;
                    last_x <= span_last_x;
                    vx <= tri_x;
                    vy <= tri_y;
                    vz <= tri_depth;
                    state <= EDGE_DELTA;
                end
                EDGE_DELTA: state <= EDGE_PRODUCTS;
                EDGE_PRODUCTS: state <= EDGE_COEFFICIENTS;
                EDGE_COEFFICIENTS: state <= ORIENT;
                ORIENT: begin
                    coefficient <= 0;
                    {fragment_y,fragment_x} <= first_pixel;
                    state <= (area > -64 && area < 64) ? IDLE : DEPTH_PRODUCTS;
                end
                DEPTH_PRODUCTS: state <= skip_depth ? WALK : DEPTH_SUM;
                DEPTH_SUM: state <= DIVIDE_LOAD;
                DIVIDE_LOAD: state <= DIVIDE;
                DIVIDE: if (divide_bit == 0)
                    state <= DIVIDE_SAVE;
                DIVIDE_SAVE: begin
                    coefficient <= coefficient + 1'b1;
                    state <= coefficient == 2 ? WALK : DEPTH_PRODUCTS;
                end
                WALK: if (advance) begin
                    fragment_x <= fragment_x + 1'b1;
                    if (skip_depth && fragment_x == last_x) state <= IDLE;
                    else if (new_row) begin
                        fragment_y <= fragment_y + 1'b1;
                        if (&fragment_y)
                            state <= IDLE;
                    end
                end
                default: state <= IDLE;
            endcase
        end
    end
endmodule
